// Adapter-private bounded pose cache. Only native End queues records;
// the existing diagnostics/settings worker writes them outside draw callbacks.
ReloadCylinderCacheKL2::Entry storedCylinders[16]{};
unsigned storedCylinderCount=0;bool storedCylindersDirty=false;
wchar_t cylinderCachePath[MAX_PATH]{};
struct CylinderCacheFile {std::uint32_t magic=0x324c5943,version=1,count=0,checksum=0;ReloadCylinderCacheKL2::Entry entries[16]{};};
void StoreCylinderEntry(const ReloadCylinderCacheKL2::Entry& e){
    unsigned at=UINT32_MAX;
    for(unsigned i=0;i<storedCylinderCount;++i)if(ReloadCylinderCacheKL2::Matches(storedCylinders[i],e.frame,e.cylinder,e.units)){at=i;break;}
    if(at==UINT32_MAX)at=storedCylinderCount<16?storedCylinderCount++:0;
    storedCylinders[at]=e;
}
void InitCylinderCache(){
    storedCylinderCount=0;ReloadCylinderMotionKL2::State motion;
    for(const auto& preset:{ReloadCylinderPresetsKL2::RecordedSixRound100(),ReloadCylinderPresetsKL2::RecordedSecondSixRound100(),ReloadCylinderPresetsKL2::FiveRoundHinge100()})
        if(ReloadCylinderCacheKL2::Restore(preset,motion))StoreCylinderEntry(preset);
    HMODULE module=nullptr;if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&InitCylinderCache),&module)||!GetModuleFileNameW(module,cylinderCachePath,MAX_PATH))return;
    auto* last=std::wcsrchr(cylinderCachePath,L'\\');if(!last){cylinderCachePath[0]=0;return;}
    if(std::size_t(last-cylinderCachePath)+32>=MAX_PATH){cylinderCachePath[0]=0;return;}std::wcscpy(last+1,L"reload-cylinder-cache.bin");
    const auto file=CreateFileW(cylinderCachePath,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)return;
    CylinderCacheFile data;DWORD read=0;const bool valid=GetFileSize(file,nullptr)==sizeof(data)&&ReadFile(file,&data,sizeof(data),&read,nullptr)&&read==sizeof(data);CloseHandle(file);
    if(!valid||data.magic!=0x324c5943||data.version!=1||data.count>16||data.checksum!=ReloadCylinderCacheKL2::Checksum(data.entries,sizeof(data.entries)))return;
    for(unsigned i=0;i<data.count;++i){ReloadCylinderMotionKL2::State state;if(ReloadCylinderCacheKL2::Restore(data.entries[i],state))StoreCylinderEntry(data.entries[i]);}
}
void QueueCylinderCache(const CylinderProfile& profile){
    if(!profile.signature)return;ReloadCylinderCacheKL2::Entry e;
    if(!ReloadCylinderCacheKL2::Capture(profile.motion,profile.frame,profile.cylinder,profile.units,e))return;
    StoreCylinderEntry(e);storedCylindersDirty=true;
}
void SaveCylinderCache(){
    if(!cylinderCachePath[0])return;static DWORD last=0;const auto now=GetTickCount();if(last&&now-last<1000)return;last=now;
    CylinderCacheFile data;AcquireSRWLockExclusive(&lock);
    if(!storedCylindersDirty){ReleaseSRWLockExclusive(&lock);return;}
    data.count=storedCylinderCount;std::memcpy(data.entries,storedCylinders,sizeof(storedCylinders));storedCylindersDirty=false;ReleaseSRWLockExclusive(&lock);
    data.checksum=ReloadCylinderCacheKL2::Checksum(data.entries,sizeof(data.entries));wchar_t temporary[MAX_PATH];
    if(std::wcslen(cylinderCachePath)+5>=MAX_PATH)return;std::wcscpy(temporary,cylinderCachePath);std::wcscat(temporary,L".tmp");
    const auto file=CreateFileW(temporary,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);DWORD written=0;bool success=false;
    if(file!=INVALID_HANDLE_VALUE){success=WriteFile(file,&data,sizeof(data),&written,nullptr)&&written==sizeof(data);CloseHandle(file);}
    if(success)success=MoveFileExW(temporary,cylinderCachePath,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
    if(!success){AcquireSRWLockExclusive(&lock);storedCylindersDirty=true;ReleaseSRWLockExclusive(&lock);}
}
