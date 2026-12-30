#pragma once
// Native selection owns incoming unstow and controller activation. Retire
// the outgoing pistol only inside a proved local inventory switch, then
// register it as reserve AFTER the incoming stored pistol has been drawn.
namespace SwitchOwnership=::NativeDualKL2Ownership;
using DropSwitch=void(__cdecl*)(void*,void*);
using ChangeSwitch=std::uintptr_t(__thiscall*)(void*,std::uint32_t,std::uint32_t);
using RetireSwitch=void(__thiscall*)(void*,void*);
using StoreSwitch=void(__thiscall*)(void*,void*);
DropSwitch originalSwitchDrop=nullptr;ChangeSwitch originalSwitchChange=nullptr;
RetireSwitch retireSwitch=nullptr;StoreSwitch storeSwitch=nullptr;
struct PistolSwitchTransaction {
    SwitchOwnership::Inventory inventory{};SwitchOwnership::Item outgoing{},incoming{};
    std::uint32_t scene=0;bool active=false,retired=false;
};
thread_local PistolSwitchTransaction pistolSwitch;
bool KeepPistolForSwitch(std::uintptr_t player,std::uintptr_t hand,std::uintptr_t caller){
    Context c;std::uintptr_t local=0;
    return caller==image+0x287845&&Permission()&&O::CurrentPlayer(image,Read,local)&&local==player&&hand==player+O::kHandOffset[1]&&Candidate(player,c)&&c.category==0;
}
bool CapturePistolSwitch(std::uintptr_t player,std::uint32_t selection,PistolSwitchTransaction& out){
    namespace S=SwitchOwnership;S::Pair pair;
    if(!Permission()||!S::Capture(image,player,Read,pair)||!pair.rightHeld||pair.leftHeld||pair.right.category!=0)return false;
    const auto item=S::Find(pair.inventory,selection);if(!item||item==pair.right.item)return false;
    S::Item incoming;
    if(!S::CaptureItem(image,pair.inventory,item,Read,incoming)||incoming.category!=0)return false;
    out={pair.inventory,pair.right,incoming,NativeWeaponKL2::RecoilSceneGeneration(),true,false};return true;
}
bool RetireOutgoingPistol(std::uintptr_t player,std::uintptr_t hand,std::uintptr_t caller){
    namespace S=SwitchOwnership;
    if(!pistolSwitch.active||pistolSwitch.retired||pistolSwitch.inventory.player!=player||
       !KeepPistolForSwitch(player,hand,caller)||pistolSwitch.scene!=NativeWeaponKL2::RecoilSceneGeneration()||
       !S::Current(image,pistolSwitch.inventory,pistolSwitch.outgoing,Read)||!S::Current(image,pistolSwitch.inventory,pistolSwitch.incoming,Read)||
       !O::HeldBy(image,player,pistolSwitch.outgoing.item,1,Read))return false;
    // Native put-away41BD0 clears the hand and changes the item to stored
    // state. HandDetach alone omits the native item state transition.
    retireSwitch(reinterpret_cast<void*>(player),reinterpret_cast<void*>(hand));
    pistolSwitch.retired=true;NativeHandsKL2::NativeOwnershipChanged();requestedItem=0;return true;
}
void FinishPistolSwitch(const PistolSwitchTransaction& transaction){
    namespace S=SwitchOwnership;if(!transaction.active||!transaction.retired||!Permission()||
       transaction.scene!=NativeWeaponKL2::RecoilSceneGeneration())return;
    S::Pair pair;std::uint32_t stored=0;
    if(!S::Capture(image,transaction.inventory.player,Read,pair)||!pair.rightHeld||pair.leftHeld||
       !S::Same(pair.right,transaction.incoming)||!S::SameIdentity(pair.inventory,transaction.inventory)||
       !S::Current(image,transaction.inventory,transaction.outgoing,Read)||
       !Value(transaction.inventory.player+NativeStowedWeaponKL2Ownership::StowedOffset,stored))return;
    // Preserve a distinct reserve registered by the game. The old pistol
    // remains an inactive selectable inventory entry in that case.
    if(!stored){storeSwitch(reinterpret_cast<void*>(transaction.inventory.player),reinterpret_cast<void*>(transaction.outgoing.item));
        NativeHandsKL2::NativeOwnershipChanged();}
    Context incoming;
    if(Candidate(transaction.inventory.player,incoming)&&incoming.item==transaction.incoming.item&&incoming.category==0)
        EnsureNativePrepared(incoming,JournalChamberReady(incoming));
}
std::uintptr_t __fastcall SwitchChange(void* player,void*,std::uint32_t selection,std::uint32_t mode){
    //30D5C0 emits an initial equip(NULL) before equipping the selected item.
    // Keep this proof on the native call stack across BOTH synchronous events.
    const auto previous=pistolSwitch;pistolSwitch={};CapturePistolSwitch(reinterpret_cast<std::uintptr_t>(player),selection,pistolSwitch);
    const auto result=originalSwitchChange(player,selection,mode);const auto completed=pistolSwitch;pistolSwitch=previous;FinishPistolSwitch(completed);return result;
}
void __cdecl SwitchDrop(void* player,void* hand){
    const auto at=reinterpret_cast<std::uintptr_t>(player),slot=reinterpret_cast<std::uintptr_t>(hand),caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(!RetireOutgoingPistol(at,slot,caller))originalSwitchDrop(player,hand);
}
bool InstallPistolSwitch(){
    const unsigned char drop[]={0x53,0x55,0x56,0x57,0x8B,0x7C,0x24,0x18,0x8B,7,0x8B,0x50,8};
    const unsigned char change[]={0x83,0xEC,0x30,0x53,0x55,0x56,0x8B,0xF1,0x80,0xBE,0x50,0x27,0,0,0,0x57};
    const unsigned char retire[]={0x53,0x8B,0x5C,0x24,8,0x8B,3,0x8B,0x50,8,0x55,0x56,0x8B,0xF1};
    unsigned char store[]={0xA1,0,0,0,0,0x83,0xEC,0x30,0x53,0x56,0x8B,0x74,0x24,0x3C,0x57,0x8B,0xD9};
    const auto world=std::uint32_t(image+0x9D265C);std::memcpy(store+1,&world,4);
    const unsigned char call[]={0xE8,0x5B,0xE7,0x0E,0};
    if(!Match(0x375FA0,drop,sizeof(drop))||!Match(0x30D5C0,change,sizeof(change))||!Match(0x41BD0,retire,sizeof(retire))||
       !Match(0x46C050,store,sizeof(store))||!Match(0x287840,call,sizeof(call)))return false;
    retireSwitch=reinterpret_cast<RetireSwitch>(image+0x41BD0);storeSwitch=reinterpret_cast<StoreSwitch>(image+0x46C050);
    auto* dropTarget=reinterpret_cast<void*>(image+0x375FA0);auto* changeTarget=reinterpret_cast<void*>(image+0x30D5C0);
    if(MH_CreateHook(dropTarget,reinterpret_cast<void*>(&SwitchDrop),reinterpret_cast<void**>(&originalSwitchDrop))!=MH_OK)return false;
    if(MH_CreateHook(changeTarget,reinterpret_cast<void*>(&SwitchChange),reinterpret_cast<void**>(&originalSwitchChange))!=MH_OK){MH_RemoveHook(dropTarget);return false;}
    if(MH_EnableHook(dropTarget)==MH_OK&&MH_EnableHook(changeTarget)==MH_OK)return true;
    MH_DisableHook(changeTarget);MH_DisableHook(dropTarget);MH_RemoveHook(changeTarget);MH_RemoveHook(dropTarget);return false;
}
