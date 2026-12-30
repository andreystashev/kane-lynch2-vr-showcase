// Project adapter: keep game entry instructions original outside gameplay.
// Upstream MinHook itself is included unchanged and retains its license.
#define MH_EnableHook MH_RawEnableHook
#define MH_DisableHook MH_RawDisableHook
#define MH_QueueEnableHook MH_RawQueueEnableHook
#define MH_QueueDisableHook MH_RawQueueDisableHook
#define MH_Initialize MH_RawInitialize
#define MH_Uninitialize MH_RawUninitialize
#define MH_CreateHook MH_RawCreateHook
#define MH_RemoveHook MH_RawRemoveHook
#include "../../vendor/minhook/src/hook.c"
#undef MH_EnableHook
#undef MH_DisableHook
#undef MH_QueueEnableHook
#undef MH_QueueDisableHook
#undef MH_Initialize
#undef MH_Uninitialize
#undef MH_CreateHook
#undef MH_RemoveHook

typedef struct {LPVOID target;BOOL wanted;} KL2_PHASE_TARGET;
static KL2_PHASE_TARGET kl2_targets[512];
static unsigned kl2_count=0;
static ULONG_PTR kl2_begin=0,kl2_end=0;
static volatile LONG kl2_allowed=TRUE,kl2_epoch=1;
static volatile LONG kl2_known=TRUE;
static MH_STATUS kl2_fault=MH_OK;
static SRWLOCK kl2_lock=SRWLOCK_INIT;
static BOOL KL2Native(LPVOID target){return (ULONG_PTR)target>=kl2_begin&&(ULONG_PTR)target<kl2_end;}
static MH_STATUS KL2RequestOne(LPVOID target,BOOL enable,BOOL queued){
    unsigned i;
    if(KL2Native(target)){
        for(i=0;i<kl2_count&&kl2_targets[i].target!=target;++i){}
        if(i==kl2_count){if(kl2_count==512)return MH_ERROR_MEMORY_ALLOC;kl2_targets[kl2_count++].target=target;}
        kl2_targets[i].wanted=enable;
        if(!kl2_allowed)enable=FALSE;
    }
    if(queued)return enable?MH_RawQueueEnableHook(target):MH_RawQueueDisableHook(target);
    {
        MH_STATUS s=enable?MH_RawEnableHook(target):MH_RawDisableHook(target);
        // A logically enabled native hook is deliberately physically disabled
        // during a transition. Installers should still complete normally.
        if(!kl2_allowed&&KL2Native(target)&&s==MH_ERROR_DISABLED)return MH_OK;
        return s;
    }
}
static MH_STATUS KL2Request(LPVOID target,BOOL enable,BOOL queued){
    MH_STATUS status=MH_OK;
    AcquireSRWLockExclusive(&kl2_lock);
    if(!g_hHeap){ReleaseSRWLockExclusive(&kl2_lock);return MH_ERROR_NOT_INITIALIZED;}
    if(!kl2_begin&&!kl2_end){
        status=queued?(enable?MH_RawQueueEnableHook(target):MH_RawQueueDisableHook(target)):
            (enable?MH_RawEnableHook(target):MH_RawDisableHook(target));
        ReleaseSRWLockExclusive(&kl2_lock);return status;
    }
    if(target==MH_ALL_HOOKS){
        LPVOID entries[512];unsigned count=0,i;
        EnterSpinLock();
        if(g_hooks.size>512){LeaveSpinLock();ReleaseSRWLockExclusive(&kl2_lock);return MH_ERROR_MEMORY_ALLOC;}
        for(i=0;i<g_hooks.size&&count<512;++i)entries[count++]=g_hooks.pItems[i].pTarget;
        LeaveSpinLock();
        for(i=0;i<count;++i){MH_STATUS s=KL2RequestOne(entries[i],enable,queued);
            if(s!=MH_OK&&s!=MH_ERROR_ENABLED&&s!=MH_ERROR_DISABLED){status=s;break;}}
    }else status=KL2RequestOne(target,enable,queued);
    ReleaseSRWLockExclusive(&kl2_lock);return status;
}
MH_STATUS WINAPI MH_EnableHook(LPVOID t){return KL2Request(t,TRUE,FALSE);}
MH_STATUS WINAPI MH_DisableHook(LPVOID t){return KL2Request(t,FALSE,FALSE);}
MH_STATUS WINAPI MH_QueueEnableHook(LPVOID t){return KL2Request(t,TRUE,TRUE);}
MH_STATUS WINAPI MH_QueueDisableHook(LPVOID t){return KL2Request(t,FALSE,TRUE);}
void WINAPI KL2NativePhaseConfigure(LPVOID begin,LPVOID end){
    AcquireSRWLockExclusive(&kl2_lock);kl2_begin=(ULONG_PTR)begin;kl2_end=(ULONG_PTR)end;
    InterlockedExchange(&kl2_allowed,FALSE);InterlockedIncrement(&kl2_epoch);ReleaseSRWLockExclusive(&kl2_lock);
}
static MH_STATUS KL2AllowLocked(BOOL allow){
    MH_STATUS status=MH_OK;unsigned i;
    if(kl2_fault!=MH_OK)return kl2_fault;
    if(kl2_allowed!=allow){
        InterlockedExchange(&kl2_known,FALSE);
        for(i=0;i<kl2_count;++i)if(kl2_targets[i].wanted){
            MH_STATUS s=allow?MH_RawQueueEnableHook(kl2_targets[i].target):MH_RawQueueDisableHook(kl2_targets[i].target);
            if(s!=MH_OK&&s!=MH_ERROR_NOT_CREATED){status=s;break;}
        }
        if(status==MH_OK)status=MH_ApplyQueued();
        if(status==MH_OK){InterlockedExchange(&kl2_allowed,allow);InterlockedExchange(&kl2_known,TRUE);}
        else {
            MH_STATUS rollback=MH_OK;
            // Discard queued enables and restore every surviving native hook
            // to original instructions. Never resume after a switching error.
            kl2_fault=status;
            for(i=0;i<kl2_count;++i){MH_STATUS s=MH_RawQueueDisableHook(kl2_targets[i].target);
                if(s!=MH_OK&&s!=MH_ERROR_NOT_CREATED)rollback=s;}
            {MH_STATUS s=MH_ApplyQueued();if(s!=MH_OK)rollback=s;}
            InterlockedExchange(&kl2_allowed,FALSE);
            InterlockedExchange(&kl2_known,rollback==MH_OK);
        }
    }
    return status;
}
MH_STATUS WINAPI KL2NativePhaseAllow(BOOL allow){
    MH_STATUS status;
    AcquireSRWLockExclusive(&kl2_lock);
    if(!allow)InterlockedIncrement(&kl2_epoch);
    status=KL2AllowLocked(allow);
    ReleaseSRWLockExclusive(&kl2_lock);return status;
}
BOOL WINAPI KL2NativePhaseAllowed(void){return InterlockedCompareExchange(&kl2_allowed,0,0)!=0&&InterlockedCompareExchange(&kl2_known,0,0)!=0;}
BOOL WINAPI KL2NativePhaseKnown(void){return InterlockedCompareExchange(&kl2_known,0,0)!=0;}
DWORD WINAPI KL2NativePhaseEpoch(void){return (DWORD)InterlockedCompareExchange(&kl2_epoch,0,0);}
MH_STATUS WINAPI KL2NativePhaseResume(DWORD epoch){
    MH_STATUS status;
    AcquireSRWLockExclusive(&kl2_lock);
    status=(DWORD)kl2_epoch==epoch?KL2AllowLocked(TRUE):MH_ERROR_DISABLED;
    ReleaseSRWLockExclusive(&kl2_lock);return status;
}
MH_STATUS WINAPI KL2NativePhaseFault(void){MH_STATUS status;AcquireSRWLockShared(&kl2_lock);
    status=kl2_fault;ReleaseSRWLockShared(&kl2_lock);return status;}
static void KL2Forget(LPVOID target){unsigned i;
    for(i=0;i<kl2_count;++i)if(kl2_targets[i].target==target){kl2_targets[i]=kl2_targets[--kl2_count];break;}}
MH_STATUS WINAPI MH_CreateHook(LPVOID target,LPVOID detour,LPVOID* original){
    MH_STATUS status;AcquireSRWLockExclusive(&kl2_lock);
    status=MH_RawCreateHook(target,detour,original);if(status==MH_OK)KL2Forget(target);
    ReleaseSRWLockExclusive(&kl2_lock);return status;
}
MH_STATUS WINAPI MH_RemoveHook(LPVOID target){
    MH_STATUS status;AcquireSRWLockExclusive(&kl2_lock);
    status=MH_RawRemoveHook(target);if(status==MH_OK)KL2Forget(target);
    ReleaseSRWLockExclusive(&kl2_lock);return status;
}
static void KL2Reset(void){kl2_count=0;kl2_begin=kl2_end=0;kl2_fault=MH_OK;
    InterlockedExchange(&kl2_allowed,TRUE);InterlockedExchange(&kl2_known,TRUE);InterlockedIncrement(&kl2_epoch);}
MH_STATUS WINAPI MH_Initialize(void){MH_STATUS status;AcquireSRWLockExclusive(&kl2_lock);
    status=MH_RawInitialize();if(status==MH_OK)KL2Reset();ReleaseSRWLockExclusive(&kl2_lock);return status;}
MH_STATUS WINAPI MH_Uninitialize(void){MH_STATUS status;AcquireSRWLockExclusive(&kl2_lock);
    status=MH_RawUninitialize();if(status==MH_OK)KL2Reset();ReleaseSRWLockExclusive(&kl2_lock);return status;}

// Return a caller-owned copy to the pre-hook byte representation, limited to
// bytes which exactly match a JMP installed by this MinHook instance. This
// never writes target instructions and never substitutes unknown mutations.
static BOOL KL2ByteSpan(const void* pointer,SIZE_T bytes,ULONG_PTR* begin,ULONG_PTR* end){
    *begin=(ULONG_PTR)pointer;
    if(!bytes||bytes>(SIZE_T)(~(ULONG_PTR)0-*begin))return FALSE;
    *end=*begin+bytes;return TRUE;
}
static BOOL KL2PatchSpan(PHOOK_ENTRY hook,ULONG_PTR* begin,SIZE_T* bytes){
    const ULONG_PTR target=(ULONG_PTR)hook->pTarget;
    if(hook->patchAbove&&target<sizeof(JMP_REL))return FALSE;
    *begin=hook->patchAbove?target-sizeof(JMP_REL):target;
    *bytes=hook->patchAbove?sizeof(JMP_REL)+sizeof(JMP_REL_SHORT):sizeof(JMP_REL);
    return *bytes<=(SIZE_T)(~(ULONG_PTR)0-*begin);
}
BOOL WINAPI KL2HookBytesOverlap(const void* source,SIZE_T bytes){
    ULONG_PTR sourceBegin,sourceEnd;BOOL found=FALSE;UINT i;
    if(!KL2ByteSpan(source,bytes,&sourceBegin,&sourceEnd))return FALSE;
    EnterSpinLock();
    if(g_hHeap)for(i=0;i<g_hooks.size;++i){ULONG_PTR patch;SIZE_T length;
        if(KL2PatchSpan(&g_hooks.pItems[i],&patch,&length)&&sourceBegin<patch+length&&patch<sourceEnd){found=TRUE;break;}}
    LeaveSpinLock();return found;
}
static unsigned KL2NormalizeHookBytesLocked(ULONG_PTR sourceBegin,ULONG_PTR sourceEnd,void* copied){
    unsigned changed=0;UINT i;
    if(g_hHeap)for(i=0;i<g_hooks.size;++i){
        PHOOK_ENTRY hook=&g_hooks.pItems[i];ULONG_PTR patch,first,last;SIZE_T length,j,offset,count;
        UINT8 expected[sizeof(JMP_REL)+sizeof(JMP_REL_SHORT)];INT32 relative;
        if(!KL2PatchSpan(hook,&patch,&length)||sourceBegin>=patch+length||patch>=sourceEnd)continue;
        expected[0]=0xE9;relative=(INT32)((ULONG_PTR)hook->pDetour-(patch+sizeof(JMP_REL)));
        memcpy(expected+1,&relative,sizeof(relative));
        if(hook->patchAbove){expected[sizeof(JMP_REL)]=0xEB;expected[sizeof(JMP_REL)+1]=(UINT8)(0-sizeof(JMP_REL)-sizeof(JMP_REL_SHORT));}
        first=sourceBegin>patch?sourceBegin:patch;last=sourceEnd<patch+length?sourceEnd:patch+length;
        offset=(SIZE_T)(first-patch);count=(SIZE_T)(last-first);
        if(memcmp((UINT8*)copied+(first-sourceBegin),expected+offset,count)!=0)continue;
        if(count<length){
            UINT8 live[sizeof(expected)];SIZE_T read=0;DWORD error=GetLastError();
            const BOOL readable=ReadProcessMemory(GetCurrentProcess(),(const void*)patch,live,length,&read);
            SetLastError(error);
            // A matching prefix alone cannot prove a partial JMP is ours.
            // Permit old snapshots after disable, but never hide a stable
            // foreign combination of original and replacement bytes.
            if(!readable||read!=length||
               (memcmp(live,expected,length)!=0&&memcmp(live,hook->backup,length)!=0))continue;
        }
        // A copy may have been taken immediately before the hook was disabled.
        // Its bytes, rather than the later isEnabled bit, prove ownership.
        for(j=0;j<count;++j){UINT8* output=(UINT8*)copied+(first-sourceBegin)+j;
            if(*output!=hook->backup[offset+j]){*output=hook->backup[offset+j];++changed;}}
    }
    return changed;
}
static unsigned KL2CopyOrNormalizeHookBytes(const void* source,void* copied,SIZE_T bytes,BOOL makeCopy){
    ULONG_PTR sourceBegin,sourceEnd,copyBegin,copyEnd;unsigned changed=0;UINT i;
    if(!source||!copied||!KL2ByteSpan(source,bytes,&sourceBegin,&sourceEnd)||
       !KL2ByteSpan(copied,bytes,&copyBegin,&copyEnd)||
       (sourceBegin<copyEnd&&copyBegin<sourceEnd))return 0;
    EnterSpinLock();
    if(g_hHeap)for(i=0;i<g_hooks.size;++i){ULONG_PTR patch;SIZE_T length;
        if(KL2PatchSpan(&g_hooks.pItems[i],&patch,&length)&&copyBegin<patch+length&&patch<copyEnd){LeaveSpinLock();return 0;}}
    // Own code writers use this same MinHook lock. No updater/hash function
    // runs while it is held: the caller receives a stable scratch snapshot.
    if(makeCopy)memcpy(copied,source,bytes);
    changed=KL2NormalizeHookBytesLocked(sourceBegin,sourceEnd,copied);
    LeaveSpinLock();return changed;
}
unsigned WINAPI KL2NormalizeHookBytes(const void* source,void* copied,SIZE_T bytes){
    return KL2CopyOrNormalizeHookBytes(source,copied,bytes,FALSE);
}
unsigned WINAPI KL2CopyNormalizedHookBytes(const void* source,void* copied,SIZE_T bytes){
    return KL2CopyOrNormalizeHookBytes(source,copied,bytes,TRUE);
}
