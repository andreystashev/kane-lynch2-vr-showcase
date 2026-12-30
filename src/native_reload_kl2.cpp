#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include "MinHook.h"
#include "native_original_view.hpp"
#include "profile.hpp"
#include "native_reload_kl2.hpp"
#include "vr_inventory_kl2.hpp"
#include "native_reload_kl2_profile.hpp"
#include "native_virtual_slots.hpp"
#include "physical_reload_runtime_kl2.hpp"
#include "reload_parts_kl2.hpp"
#include "smg_bolt_kl2.hpp"
#include "bullpup_bolt_kl2.hpp"
#include "type88_bolt_kl2.hpp"
#include "reload_contact_geometry_kl2.hpp"
#include "reload_slide_capture_kl2.hpp"
#include "reload_cylinder_motion_kl2.hpp"
#include "reload_cylinder_cache_kl2.hpp"
#include "reload_cylinder_presets_kl2.hpp"
#include "reload_magwell_profiles_kl2.hpp"
#include "native_reload_kl2_math.hpp"
#include "native_reload_cartridge_kl2.hpp"
#include "reload_body_pocket_kl2.hpp"
#include "reload_blocked_count_kl2.hpp"
#include "reload_native_ready_kl2.hpp"
#include "reload_native_cleanup_kl2.hpp"
#include "reload_native_request_kl2.hpp"
#include "reload_weapon_label_kl2.hpp"
#include "reload_audio_kl2.hpp"
#include "native_weapon_kl2.hpp"
#include "native_hands_kl2.hpp"
#include "native_dual_kl2.hpp"
#include "native_dual_kl2_ownership.hpp"
#include "native_aim_kl2.hpp"
#include "native_camera_kl2.hpp"
#include "native_authored_interaction_kl2.hpp"
#include "native_hud_kl2.hpp"
#include "vr_bridge.hpp"
#include "native_helicopter_kl2.hpp"
#include "weapon_hands/grip_fingers_kl2.hpp"

namespace NativeReloadKL2 {namespace {
namespace O=NativeWeaponKL2Ownership;namespace M=PhysicalReloadRuntimeKL2;
using namespace NativeCameraMath;
using Action=std::uintptr_t(__thiscall*)(void*);
using GetInt=int(__thiscall*)(void*);using SetInt=void(__thiscall*)(void*,int);
using ReloadRequest=void(__thiscall*)(void*,void*);ReloadRequest originalRequest=nullptr;
Action originalStart=nullptr,originalUpdate=nullptr,originalEnd=nullptr;
GetInt nativeCapacity=nullptr;SetInt nativeCount=nullptr,nativeReserve=nullptr;
std::uintptr_t image=0;SRWLOCK lock=SRWLOCK_INIT;
const Kl2NativeStartLayout::Layout* nativeLayout=&Kl2NativeStartLayout::Standard;
std::atomic<bool> installed{false},ammoProfile{false},manualProfile{false},physicalConfigured{false},physicalEnabled{false},physicalAvailable{false};
std::atomic<M::DiscardPolicy> discardPolicy{M::DiscardPolicy::Recover};
std::atomic<bool> nativeReadyProfile{false};
std::atomic<bool> nativeCleanupProfile{false};ReloadNativeCleanupKL2::Ticket cleanupTicket;
std::atomic<DWORD> permissionTick{0};std::atomic<std::uintptr_t> requestedItem{0};
std::atomic<std::uint64_t> started{0},updated{0},finished{0},armApplied{0},suppressed{0},rejected{0},ejected{0},inserted{0},racked{0},hidden{0},moved{0},contacts{0},sounds{0},waiting{0};
std::atomic<unsigned> rejectReason{0},lastCategory{UINT32_MAX};
std::atomic<std::uint64_t> actionPicked{0};
enum Reason : unsigned {None,Inactive,Dual,Template,Unsupported,Ammo,Hands,Socket,Changed,Transaction,Loader};
struct NativeAction {std::uintptr_t action=0,player=0,item=0;DWORD tick=0;std::uint32_t itemReference=0;std::uintptr_t model=0;int beginCount=-1,beginReserve=-1;};NativeAction observation;
std::uintptr_t blockedActions[16]{};unsigned blockedCursor=0;
NativeAction blockedActionSources[16]{};std::uint32_t blockedActionScenes[16]{};
struct Context {std::uintptr_t player=0,item=0,root=0,model=0;std::uint32_t reference=0;unsigned category=0;M::Ammo ammo{};
    // +54 belongs to the native request ABI. The VR inventory also knows
    // which lifetime of this pool slot owns the physical magazine.
    std::uint32_t inventoryRef=0;
    std::uint64_t JournalId()const{return (std::uint64_t(inventoryRef?inventoryRef:reference)<<32)|item;}
};
// Publish only confirmed detachable magazines. Each key includes the pool
// generation, so two otherwise identical guns remain independent after drop.
struct EmptyWell {std::uintptr_t item=0,root=0,model=0;std::uint32_t generation=0;};
EmptyWell emptyWells[64]{};
unsigned emptyCursor=0;
std::atomic<unsigned> emptyVersion{0};
std::atomic<bool> hasEmpty{false};
void EmptyState(const Context& c,bool missing){
    if(!c.inventoryRef||!c.root||c.category==1||(!missing&&!hasEmpty))return;
    AcquireSRWLockExclusive(&lock);
    EmptyWell* slot=nullptr;
    for(auto& w:emptyWells)if(w.item==c.item){slot=&w;break;}
    if(!slot&&missing)for(auto& w:emptyWells)if(!w.item){slot=&w;break;}
    if(!slot&&missing)slot=&emptyWells[emptyCursor++%std::size(emptyWells)];
    if(slot){
        *slot=missing?EmptyWell{c.item,c.root,c.model,c.inventoryRef}:EmptyWell{};
        bool any=false;for(const auto& w:emptyWells)any|=w.item!=0;
        emptyVersion.fetch_add(1,std::memory_order_release);hasEmpty.store(any);
    }
    ReleaseSRWLockExclusive(&lock);
}
void ForgetEmptyWells(){
    AcquireSRWLockExclusive(&lock);
    for(auto& w:emptyWells)w={};
    hasEmpty=false;emptyCursor=0;emptyVersion.fetch_add(1,std::memory_order_release);
    ReleaseSRWLockExclusive(&lock);
}
struct Binding {bool valid=false,canonical=false;std::uintptr_t item=0,root=0,model=0,rig=0,rest=0;std::uint32_t reference=0,ack=UINT32_MAX;unsigned hand=1;CameraPose socket{},gunLocal{},receiverLocal{},slideLocal{};};Binding binding;
struct NativePartContacts {std::uintptr_t item=0;std::uint32_t itemReference=0;CameraPose receiverLocal{},seatedLocal{},slideLocal{},slideBoxLocal{},frameLocal{};Vec3 frameHalf{},magHalf{},slideHalf{},slideA{},slideB{};bool receiver=false,slide=false,frame=false,policeSlide=false;float feedLength=.065f,slideRadius=.045f;
    std::uint32_t anchorResource=0;bool anchorValid=false;ChargingHandleKL2::Part* handle=nullptr;CameraPose anchorBind{},anchorLocal{},portLocal{};
    ReloadMagwellProfilesKL2::Signature frameSignature{};CameraPose meshMouthLocal{},cylinderTipLocal{};unsigned meshFeedAxis=3;bool meshMouth=false,cylinder=false,cartridges=false,magazineOnly=false;};NativePartContacts partContacts;
ReloadCylinderMotionKL2::Travel cylinderTravel[2]{};
struct CylinderProfile {std::uintptr_t player=0,model=0;std::uint32_t scene=0;ReloadCylinderMotionKL2::State motion{};
    ReloadMagwellProfilesKL2::Signature frame{},cylinder{};float units=0;bool signature=false;};
CylinderProfile cylinderProfiles[16]{};unsigned cylinderProfileCursor=0;
#include "reload_cylinder_store_kl2.inl"
// Caller holds the adapter lock; fixed records contain no native pointers to call.
CylinderProfile* CylinderMotion(std::uintptr_t player,std::uintptr_t model,bool create=false){
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    for(auto& profile:cylinderProfiles)if(profile.player==player&&profile.model==model&&profile.scene==scene)return &profile;
    if(!create)return nullptr;auto& next=cylinderProfiles[cylinderProfileCursor++%16];next={};next.player=player;next.model=model;next.scene=scene;return &next;
}

// On the Type88 the open-chamber assist would overlap the box grip.
// Apply the same reach to foregrip arbitration and the actual gesture.
float SlideClearance(const NativePartContacts& parts){
    return parts.handle==&Type88BoltKL2::handle?.062f:.085f;
}
struct KnownLoader {std::uintptr_t player=0,item=0,root=0,model=0,room=0;std::uint32_t reference=0;PhysicalReloadKL2::Loader loader=PhysicalReloadKL2::Loader::Native;};
KnownLoader knownLoaders[32]{};unsigned knownLoaderCursor=0;
struct PalmAnchors {std::uintptr_t player=0,rig=0,rest=0;CameraPose metres[2]{};bool valid[2]{};};PalmAnchors palmAnchors;
PalmAnchors fingerAnchors;
struct ReloadHandCapture {std::uintptr_t player=0,item=0;unsigned hand=0;std::uint32_t reference=0,tick=0,releaseTick=0;PhysicalReloadKL2::Phase phase=PhysicalReloadKL2::Phase::Inactive;CameraPose wristLocal{},feedToWrist{},seatStartLocal{},releaseStartLocal{};Vec3 gripInWrist{};float feedLength=0;bool released=false;};ReloadHandCapture handCapture;
PickupFeedback pickupFeedback;std::uint32_t pickupFeedbackScene=0,viewItemReference=0;std::uintptr_t viewRig=0,viewRest=0;bool viewManualOwnership=false;
std::atomic<std::uint64_t> fingerMeasured{0};
M::Engine engine;M::DryTrigger dryTrigger;PhysicalReloadKL2::Visual view;
std::atomic<std::uint64_t> mechanismExtracted{0},mechanismDryClicks{0};std::atomic<int> extractionBefore{0},extractionAfter{0};
NativeReloadCartridgeKL2::State cartridge;
ReloadBodyPocketKL2::State bodyPocket;
bool spareAvailable=false;
std::uint32_t supplyGeneration=0;
thread_local ReloadBlockedCountKL2::State blockedCount;
std::atomic<std::uint64_t> blockedCountWrites{0};
std::atomic<std::uint64_t> cartridgeEmitted{0},cartridgeDeclined{0};
std::uintptr_t room=0;DWORD lastPhysics=0;bool keyWasDown=false,keyArmed=false;unsigned floorCursor=0;
bool floorKnown[24]{};float floorHeights[24]{};std::uint32_t floorSerial[24]{};
bool Read(std::uintptr_t at,void* out,std::size_t bytes){SIZE_T got=0;return O::Address(at,bytes)&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),out,bytes,&got)&&got==bytes;}
template<class T>bool Value(std::uintptr_t at,T& out){return Read(at,&out,sizeof(out));}
CameraPose PalmLocal(const NativeHandsKL2::VisualFrame& hands,unsigned side){
    CameraPose local{{{0,0,1},{0,1,0},{1,0,0}},{.10f,side?-.0024f:.0024f,-.001f}};
    const float units=hands.unitsPerMetre;
    AcquireSRWLockExclusive(&lock);
    if(palmAnchors.player!=hands.player||palmAnchors.rig!=hands.model||palmAnchors.rest!=hands.rest){palmAnchors={};palmAnchors.player=hands.player;palmAnchors.rig=hands.model;palmAnchors.rest=hands.rest;}
    if(side<2&&std::isfinite(units)&&units>=1&&units<=1000){
        const auto candidate=hands.palmValid[side]?hands.palmLocal[side]:hands.rawPalmLocal[side];
        if((hands.palmValid[side]||hands.rawPalmValid[side])&&ValidatePose(candidate,.05f)){
            const auto position=Scale(candidate.position,1.f/units);const float length=Dot(position,position);
            if(length>=.02f*.02f&&length<=.18f*.18f){palmAnchors.metres[side]=candidate;palmAnchors.metres[side].position=position;palmAnchors.valid[side]=true;}}
        if(palmAnchors.valid[side])local=palmAnchors.metres[side];
    }
    ReleaseSRWLockExclusive(&lock);local.position=Scale(local.position,units);return local;
}
float Smooth(float t){t=std::clamp(t,0.f,1.f);return t*t*(3-2*t);}
CameraPose BlendPose(const CameraPose& from,const CameraPose& to,float amount){
    if(amount<=0)return from;if(amount>=1)return to;CameraPose out=from;
    NativeReloadKL2Math::Target(CameraPose{},CameraPose{},to,from,amount,out);return out;
}
bool Match(std::uintptr_t rva,const unsigned char* expected,std::size_t count){
    unsigned char bytes[64]{};if(count>sizeof(bytes)||!Read(image+rva,bytes,count))return false;
    // NativeWeapon installs the rigid hook before this adapter. Compare its
    // registered original instructions, keeping unrelated/foreign changes visible.
    NativeOriginalView::Normalize(reinterpret_cast<const void*>(image+rva),bytes,count);
    return !std::memcmp(bytes,expected,count);
}
bool Permission(){return physicalEnabled&&physicalAvailable&&GetTickCount()-permissionTick.load()<=1000&&
    NativeDualKL2::SimulationAvailable()&&NativeWeaponKL2::RecoilSceneActive();}
bool Owned(void* self,NativeAction& out){
    const auto action=reinterpret_cast<std::uintptr_t>(self);std::uint32_t vt=0,owner=0,item=0;std::uintptr_t player=0;
    if(!Value(action,vt)||vt!=image+nativeLayout->reload.actionType||!Value(action+8,owner)||!O::CurrentPlayer(image,Read,player,nativeLayout->player)||owner!=player||!Value(player+O::kHandOffset[1]+0x60,item)||!O::HeldBy(image,player,item,1,Read,*nativeLayout))return false;
    std::uint32_t reference=0;if(!Value(item+0x54,reference)||!reference)return false;
    out={action,player,item,GetTickCount(),reference};return true;
}
bool Candidate(std::uintptr_t player,Context& c,unsigned side=1){
    std::uint32_t left=0,item=0,model=0,vt=0,after=0;
    if(!Value(player+O::kHandOffset[0]+0x60,left))return false;
    std::uint32_t leftReference=0;
    if(left){
        if(!VrInventoryKL2::Enabled()){rejectReason=Dual;return false;}
        const auto v=VrInventoryKL2::Snapshot();
        std::uint32_t root=0,handle=0;
        if(v.player!=player||v.held!=3||v.primary>1||!v.tick||GetTickCount()-v.tick>150||
           !O::HeldBy(image,player,left,0,Read,*nativeLayout)||!Value(left+4,root)||
           !NativeDualKL2Ownership::Reference(image,left,root,Read,handle)||
           v.slots.hand[1-v.primary]!=VrInventoryKL2::Item{left,handle}){
            rejectReason=Dual;return false;
        }
        leftReference=handle;
    }
    if(!Value(player+O::kHandOffset[1]+0x60,item)||!O::HeldBy(image,player,item,1,Read,*nativeLayout))return false;
    c.inventoryRef=0;
    if(VrInventoryKL2::Enabled()){
        const auto v=VrInventoryKL2::Snapshot();
        if(v.primary>1||!v.Visible(player,item)||v.slots.hand[v.primary].address!=item)return false;
        c.inventoryRef=v.slots.hand[v.primary].reference;
        if(!c.inventoryRef)return false;
    }
    if(!side){
        if(!left||!leftReference)return false;
        item=left;c.inventoryRef=leftReference;
    }
    if(!Value(item+0xC4,model)||!Value(model,vt)||(vt!=image+nativeLayout->weapon.baseTemplate&&vt!=image+nativeLayout->weapon.friendlyTemplate)||!Value(model+0xAC,c.category)||!Value(item+0xC4,after)||after!=model){rejectReason=Template;return false;}
    std::uint32_t root=0;Value(item+4,root);c.player=player;c.item=item;c.model=model;c.root=root;
    const bool reference=Value(item+0x54,c.reference)&&c.reference;if(side)lastCategory=c.category;
    if(!PhysicalReloadKL2::Supported(c.category)){rejectReason=Unsupported;return false;}return reference;
}
// These two exact rifle selectors have detachable magazines and a
// charging handle. An offhand gun may never have been the primary, so
// it has no contact history yet. Never borrow the primary's mechanism.
bool KnownAK(const Context& c){
    if(c.category!=4||!c.inventoryRef||!VrInventoryKL2::Enabled())return false;
    const auto held=VrInventoryKL2::Snapshot();
    for(unsigned hand=0;hand<2;++hand){
        const auto* ammo=held.AmmoFor(hand,c.player,GetTickCount());
        if(ammo&&ammo->item==VrInventoryKL2::Item{c.item,c.inventoryRef}&&ammo->category==4&&
           (ammo->selection==29||ammo->selection==32))return true;
    }
    return false;
}
PhysicalReloadKL2::Loader Mechanism(const Context& c){
    // Keep the accepted pistol path. Other loaders must first expose their
    // actual native magazine and charging handle; e.g. category6 also contains
    // tube/break shotguns which must never receive an invented detachable mag.
    using L=PhysicalReloadKL2::Loader;if(c.category==0)return L::MagazineAndSlide;
    const auto sourceRoom=NativeAimKL2::SceneToken(c.player);L remembered=c.category==2?L::MagazineAndSlide:L::Native;
    AcquireSRWLockShared(&lock);const auto parts=partContacts;const auto native=observation;
    for(const auto& record:knownLoaders)if(record.player==c.player&&record.item==c.item&&record.root==c.root&&record.model==c.model&&record.reference==c.reference&&record.room==sourceRoom){remembered=record.loader;break;}
    const auto* cylinderProfile=c.category==1?CylinderMotion(c.player,c.model):nullptr;
    const bool cylinderReady=cylinderProfile&&cylinderProfile->motion.ready;
    ReleaseSRWLockShared(&lock);
    if(remembered==L::Native&&KnownAK(c))remembered=L::MagazineAndSlide;
    if(c.category==1&&!cylinderReady)return L::Native;
    if(cylinderReady)remembered=L::Cylinder;
    // A vanilla reload begun during contact discovery retains its complete
    // lifecycle. Only its End hands the loaded state over to the journal.
    if(native.action&&native.player==c.player&&native.item==c.item&&native.itemReference==c.reference)return L::Native;
    if(!binding.valid||binding.item!=c.item||binding.root!=c.root||binding.model!=c.model||binding.reference!=c.reference||
        parts.item!=c.item||parts.itemReference!=c.reference)return remembered;
    const auto measured=PhysicalReloadKL2::LoaderForContacts(c.category,parts.frame,parts.receiver,parts.slide,parts.cylinder&&parts.cartridges,parts.magazineOnly);
    if(measured==L::Native)return remembered;
    if(remembered==L::MagazineAndSlide&&measured==L::MagazineOnly)return remembered;
    if(measured!=remembered){AcquireSRWLockExclusive(&lock);KnownLoader* slot=nullptr;
        for(auto& record:knownLoaders)if(record.player==c.player&&record.item==c.item&&record.root==c.root&&record.model==c.model&&record.reference==c.reference&&record.room==sourceRoom){slot=&record;break;}
        if(!slot)slot=&knownLoaders[knownLoaderCursor++%std::size(knownLoaders)];*slot={c.player,c.item,c.root,c.model,sourceRoom,c.reference,measured};ReleaseSRWLockExclusive(&lock);}
    return measured;
}
bool MechanismReady(const Context& c){return Mechanism(c)!=PhysicalReloadKL2::Loader::Native;}
bool KnownManualSource(const Context& c){
    const auto token=NativeAimKL2::SceneToken(c.player);bool known=false;AcquireSRWLockShared(&lock);
    for(const auto& record:knownLoaders)if(record.player==c.player&&record.item==c.item&&record.root==c.root&&record.model==c.model&&record.reference==c.reference&&record.room==token){known=true;break;}
    ReleaseSRWLockShared(&lock);return known;
}
bool ReadAmmo(Context& c,bool capacity,unsigned side=1){
    std::uint32_t vt=0,raw[2]{},after[2]{};
    if(!ammoProfile||!O::HeldBy(image,c.player,c.item,side,Read,*nativeLayout)||!Value(c.item,vt)||
       !NativeReloadKL2Profile::AmmoSlots(image,vt,Read,*nativeLayout)||
       !Read(c.item+0xDC,raw,sizeof(raw))||!Read(c.item+0xDC,after,sizeof(after))||
       std::memcmp(raw,after,sizeof(raw)))return false;
    c.ammo.count=int(raw[0]^0xBEEBBEEBu);c.ammo.reserve=int(raw[1]^0xBEEBBEEBu);c.ammo.ready=false;
    if(capacity)c.ammo.capacity=nativeCapacity(reinterpret_cast<void*>(c.item));
    if(c.category==1&&capacity&&c.ammo.count>c.ammo.capacity)return false;
    return c.ammo.count>=0&&c.ammo.count<=10000&&c.ammo.reserve>=0&&c.ammo.reserve<=1000000&&(!capacity||M::Valid(c.ammo));
}
bool Apply(const Context& source,const M::Ammo& target,unsigned side=1){
    // Native +E4 is a shared preparation/fire gate. Ammo Apply must never
    // echo the manual journal into it and unlock a pending native burst.
    if(source.ammo.count==target.count&&source.ammo.reserve==target.reserve)return true;
    Context check;check.ammo.capacity=source.ammo.capacity;
    if(!Candidate(source.player,check,side)||check.item!=source.item||check.reference!=source.reference||check.inventoryRef!=source.inventoryRef||check.model!=source.model||!ReadAmmo(check,false,side)||check.ammo.count!=source.ammo.count||check.ammo.reserve!=source.ammo.reserve)return false;
    nativeCount(reinterpret_cast<void*>(source.item),target.count);nativeReserve(reinterpret_cast<void*>(source.item),target.reserve);
    if(ReadAmmo(check,false,side)&&check.ammo.count==target.count&&check.ammo.reserve==target.reserve)return true;
    if(O::HeldBy(image,source.player,source.item,side,Read,*nativeLayout)){nativeCount(reinterpret_cast<void*>(source.item),source.ammo.count);nativeReserve(reinterpret_cast<void*>(source.item),source.ammo.reserve);}return false;
}

bool Bind(const Context& c,const NativeHandsKL2::VisualFrame& hands){
    const auto hand=hands.weaponHand;const auto gun=NativeWeaponKL2::SnapshotVisualDiagnostics().latest[1];
    if(hand>1||!hands.controllerValid[0]||!hands.controllerValid[1]||!hands.tracked[hand]){rejectReason=Hands;return false;}
    if(!gun.valid||gun.player!=c.player||gun.weapon!=c.item||gun.physicalHand!=hand||gun.recenterAck!=hands.recenterAck||gun.rigModel!=hands.model||gun.rigRest!=hands.rest||GetTickCount()-gun.tick>150){rejectReason=Socket;return false;}
    CameraPose socket;socket.position={gun.gripPositionMetres[0],gun.gripPositionMetres[1],gun.gripPositionMetres[2]};auto axis=[&](unsigned i){return Vec3{gun.gripBasisFUR[i],gun.gripBasisFUR[i+1],gun.gripBasisFUR[i+2]};};socket.basis={axis(0),axis(3),axis(6)};CameraPose receiver;
    if(!PhysicalReloadKL2::ReceiverLocal(socket,NativeWeaponKL2Math::Inverse(hands.finalWrist[hand].basis,{gun.aim[0],gun.aim[1],gun.aim[2]}),c.category,hands.unitsPerMetre,receiver))return false;
    binding={};binding.valid=true;binding.canonical=gun.canonical;binding.socket=socket;binding.item=c.item;binding.root=c.root;binding.model=c.model;binding.reference=c.reference;binding.rig=hands.model;binding.rest=hands.rest;binding.hand=hand;binding.ack=hands.recenterAck;binding.receiverLocal=receiver;
    binding.gunLocal.position=Scale(socket.position,hands.unitsPerMetre);binding.gunLocal.basis={receiver.basis.up,receiver.basis.forward,Scale(receiver.basis.right,-1)};
    binding.slideLocal=binding.gunLocal;binding.slideLocal.position=Add(binding.gunLocal.position,Scale(Add(Scale(binding.gunLocal.basis.forward,.07f),Scale(binding.gunLocal.basis.up,.035f)),hands.unitsPerMetre));
    if((c.category==0||c.category==2||KnownAK(c))&&!KnownManualSource(c)){AcquireSRWLockExclusive(&lock);knownLoaders[knownLoaderCursor++%std::size(knownLoaders)]={c.player,c.item,c.root,c.model,NativeAimKL2::SceneToken(c.player),c.reference,PhysicalReloadKL2::Loader::MagazineAndSlide};ReleaseSRWLockExclusive(&lock);}return true;
}
void CaptureWeaponLabel(std::uintptr_t player,std::uintptr_t item,std::uintptr_t model,std::uint32_t reference,std::uintptr_t instance);
#include "native_reload_render_kl2.hpp"
#include "native_reload_probe_kl2.hpp"
// L09's passenger weapon has an unlimited supply in the original episode.
// Refill one magazine of reserve, retaining the manual journal's loader and
// chamber. The proof is the live native passenger/seat/Heli ownership chain.
bool RefillHelicopterSupply(Context& c){
    if(!M::Valid(c.ammo)||c.ammo.reserve>=c.ammo.capacity)return false;
    NativeHelicopterKL2::Cabin cabin;
    if(!NativeHelicopterKL2::Capture(image,c.player,Read,cabin))return false;
    auto next=c.ammo;next.reserve=c.ammo.capacity;
    if(!Apply(c,next))return false;
    if(reloadLog){char message[256];std::snprintf(message,sizeof(message),
        "KL2 helicopter magazine supply: player=%08lx item=%08lx category=%u heli=%08lx count=%d reserve=%d->%d; chamber/loader unchanged.",
        static_cast<unsigned long>(c.player),static_cast<unsigned long>(c.item),c.category,static_cast<unsigned long>(cabin.carrier),c.ammo.count,c.ammo.reserve,next.reserve);reloadLog(message);}
    c.ammo=next;return true;
}

bool JournalChamberReady(const Context& c){
    const auto id=c.JournalId();
    if(engine.player==c.player&&engine.item==id&&engine.model==c.model)return engine.chamber&&engine.ammo.count>0&&engine.phase!=PhysicalReloadKL2::Phase::Slide;
    for(const auto& journal:engine.journals)if(journal.player==c.player&&journal.item==id&&journal.model==c.model)return journal.chamber;
    // A newly seen native loaded gun uses the same seed as Engine::Select;
    // Capture independently rejects empty, busy and stale native objects.
    return true;
}
bool EnsureNativePrepared(const Context& c,bool journalReady){
    if(!Permission()||!nativeReadyProfile)return false;ReloadNativeReadyKL2::Candidate native;
    if(!ReloadNativeReadyKL2::Capture(image,c.player,c.item,c.reference,journalReady,Read,native,*nativeLayout))return false;
    using Complete=void(__thiscall*)(void*,int);reinterpret_cast<Complete>(native.complete)(reinterpret_cast<void*>(native.item),1);
    auto row=WeaponTraceBase(WeaponTraceEvent::Prepared,c);row.flags=1;PushWeaponTrace(row);return true;
}
void CompleteNativeReloadCleanup(const Context& c,const NativeHandsKL2::VisualFrame& hands,bool tracked,DWORD now){
    if(!nativeCleanupProfile||!cleanupTicket.active)return;
    if(now-cleanupTicket.endedTick>ReloadNativeCleanupKL2::LifetimeMs||cleanupTicket.scene!=NativeWeaponKL2::RecoilSceneGeneration()){
        cleanupTicket={};return;
    }
    const auto side=hands.weaponHand;
    const bool released=tracked&&side<2&&hands.controllerValid[side]&&hands.trigger[side]<.2f&&!(GetAsyncKeyState(VK_LBUTTON)&0x8000);
    ReloadNativeCleanupKL2::Candidate candidate;
    if(!ReloadNativeCleanupKL2::Capture(image,cleanupTicket,NativeWeaponKL2::RecoilSceneGeneration(),now,released,Read,candidate,*nativeLayout))return;
    std::uint8_t before=0,after=1;SIZE_T written=0;const std::uint8_t zero=0;
    const bool success=Value(candidate.address,before)&&before==candidate.expected&&
        WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(candidate.address),&zero,1,&written)&&written==1&&Value(candidate.address,after)&&after==0;
    auto row=WeaponTraceBase(WeaponTraceEvent::NativeCleanup,c);row.flags=success?1u:0u;PushWeaponTrace(row);
    cleanupTicket={};if(!success)nativeCleanupProfile=false;
}
// The host sends R only for X/A, after promoting the requested hand.
// Bind that pulse to one generation. During equip the native attacher
// can already point to the next gun before the new inventory is published.
struct ReloadPress {
    bool down=false,consumed=false;
    std::uintptr_t player=0;
    VrInventoryKL2::Item gun{};
    DWORD tick=0,ownership=0;
    bool Allows(std::uintptr_t actor,const VrInventoryKL2::View& v,DWORD now){
        if(!(GetAsyncKeyState('R')&0x8000)){*this={};return false;}
        if(!down){
            down=true;tick=now;player=actor;
            // An emulated R pulse lasts 100 ms and may first be sampled
            // after a release. Do not let a new attacher inherit that pulse.
            ownership=v.ownershipTick;
            if(v.player==actor&&v.tick&&now-v.tick<=100&&v.primary<2&&(v.held&(1u<<v.primary))&&
               (!physicalEnabled||(!ownership||now-ownership>150)))
                gun=v.slots.hand[v.primary];
        }
        return !consumed&&gun&&player==actor&&ownership==v.ownershipTick&&now-tick<=150&&v.player==actor&&v.tick&&now-v.tick<=100&&
               v.primary<2&&(v.held&(1u<<v.primary))&&v.slots.hand[v.primary]==gun;
    }
};
thread_local ReloadPress reloadPress;
bool BlockAutomaticReload(std::uintptr_t player,std::uintptr_t item,std::uint32_t reference){
    // Both callers already proved the local player and the native weapon.
    // A missing pose, unknown loader or stale inventory cannot grant the
    // engine a free reload while the user's hands are busy.
    if(!VrInventoryKL2::Enabled())return false;
    std::uint32_t root=0,live=0,handle=0;
    if(!NativeWeaponKL2::RecoilSceneActive()||!item||!reference||!Value(item+0x54,live)||live!=reference)return true;
    const auto inventory=VrInventoryKL2::Snapshot();
    if(physicalEnabled&&inventory.player==player&&
       (inventory.held==3||(inventory.slots.hand[0]&&inventory.slots.hand[1])))return true;
    if(!reloadPress.Allows(player,inventory,GetTickCount()))return true;
    return !Value(item+4,root)||!NativeDualKL2Ownership::Reference(image,item,root,Read,handle)||
           !(reloadPress.gun==VrInventoryKL2::Item{item,handle});
}
bool BlockNativeFallback(std::uintptr_t player,std::uintptr_t item){
    // A physical eject never authorizes a second, native reload during
    // contact discovery, transient pose loss or an attachment switch.
    if(physicalEnabled){
        std::uint32_t model=0,type=0;
        if(!Permission()||!Value(item+0xC4,model)||!model||!Value(model+0xAC,type))return true;
        if(type==0||type==2)return true;
        const auto inv=VrInventoryKL2::Snapshot();
        std::uint32_t live=0;
        if(!Value(item+0x54,live)||!live||inv.player!=player||inv.primary>1||
           !inv.MatchesWrist(player,item,inv.primary))return true;
        AcquireSRWLockShared(&lock);
        const bool stable=view.player==player&&view.item==item&&view.gunValid&&
            viewItemReference==live&&view.scene==NativeWeaponKL2::RecoilSceneGeneration()&&
            supplyGeneration==inv.slots.hand[inv.primary].reference&&GetTickCount()-view.tick<=100&&
            (!inv.ownershipTick||std::int32_t(view.tick-inv.ownershipTick)>=0);
        const bool allow=stable&&!viewManualOwnership;
        ReleaseSRWLockShared(&lock);
        if(!allow)return true;
    }
    return false;
}
void __fastcall RequestReload(void* self,void*,void* item){
    const auto player=reinterpret_cast<std::uintptr_t>(self),weapon=reinterpret_cast<std::uintptr_t>(item);
    ReloadNativeRequestKL2::Source source;Context c;
    const bool local=(Permission()||VrInventoryKL2::Enabled())&&
        ReloadNativeRequestKL2::Capture(image,player,weapon,Read,source,*nativeLayout);
    // The request can precede the native attachment, particularly when
    // switching between two identical guns. Prove the actor separately.
    if(VrInventoryKL2::Enabled()){
        std::uintptr_t actor=0;
        if(local ? (BlockAutomaticReload(player,source.item,source.reference)||BlockNativeFallback(player,source.item)) :
           O::CurrentPlayer(image,Read,actor,nativeLayout->player)&&player==actor)return;
    }
    if(local&&Permission()&&Candidate(player,c)&&
       c.item==source.item&&c.model==source.model&&c.reference==source.reference&&MechanismReady(c)){
        // The native request mutates the input latch AFTER its action returns.
        // Manual eject edges are already consumed by SimulationTick; stop this
        // request before either the animation or that later latch write.
        static std::uintptr_t loggedItem=0;static std::uint32_t loggedReference=0;static DWORD loggedTick=0;
        const auto now=GetTickCount();if(loggedItem!=weapon||loggedReference!=source.reference||now-loggedTick>=1000){
            auto row=WeaponTraceBase(WeaponTraceEvent::ReloadRequest,c);row.flags=1;row.keys=WeaponTraceKeys();PushWeaponTrace(row);loggedItem=weapon;loggedReference=source.reference;loggedTick=now;}
        return;
    }
    originalRequest(self,item);
}
bool InstallReloadRequest(){
    if(!ReloadNativeRequestKL2::Profile(Match,*nativeLayout))return false;
    auto* target=reinterpret_cast<void*>(image+nativeLayout->manualReload.request);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&RequestReload),reinterpret_cast<void**>(&originalRequest))!=MH_OK)return false;
    if(MH_EnableHook(target)==MH_OK)return true;MH_RemoveHook(target);originalRequest=nullptr;return false;
}
#include "native_reload_switch_kl2.hpp"
void NativeCountWrite(void* self,int desired,std::uintptr_t caller){
    const auto item=reinterpret_cast<std::uintptr_t>(self);std::uintptr_t player=0;std::uint32_t reference=0,raw=0;
    // The second controller also runs an independent native weapon
    // update. Neither attacher may top up a clip behind the manual loader.
    // Apply() uses the original trampoline, outside this engine hook.
    if(desired>0&&physicalEnabled&&VrInventoryKL2::Enabled()&&Value(item+0xDC,raw)&&
       unsigned(desired)>(raw^0xBEEBBEEBu)){
        const auto v=VrInventoryKL2::Snapshot();
        if(v.held==3&&v.tick&&GetTickCount()-v.tick<=150&&v.Visible(v.player,item)&&
           O::CurrentPlayer(image,Read,player,nativeLayout->player)&&player==v.player&&
           (O::HeldBy(image,player,item,1,Read,*nativeLayout)||O::HeldBy(image,player,item,0,Read,*nativeLayout))){
            std::uint32_t root=0,handle=0;
            if(Value(item+4,root)&&NativeDualKL2Ownership::Reference(image,item,root,Read,handle)&&
               (v.slots.hand[0]==VrInventoryKL2::Item{item,handle}||v.slots.hand[1]==VrInventoryKL2::Item{item,handle})){
                ++blockedCountWrites;return;
            }
        }
    }
    if(blockedCount.armed&&O::CurrentPlayer(image,Read,player,nativeLayout->player)&&O::HeldBy(image,player,item,1,Read,*nativeLayout)&&
       Value(item+0x54,reference)&&Value(item+0xDC,raw)&&
       blockedCount.Suppress(image,player,item,NativeWeaponKL2::RecoilSceneGeneration(),reference,int(raw^0xBEEBBEEBu),desired,GetTickCount(),caller,
           nativeLayout->reload.fireCall+0x2d)){
        ++blockedCountWrites;Context c;if(Candidate(player,c)){auto row=WeaponTraceBase(WeaponTraceEvent::CountGuard,c);row.desiredCount=desired;row.caller=caller;PushWeaponTrace(row);}return;
    }
    blockedCount={};nativeCount(self,desired);
}
void __fastcall NativeCountHook(void* self,void*,int desired){NativeCountWrite(self,desired,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));}
bool InstallCountGuard(){
    if(!ReloadBlockedCountKL2::Profile(Match,nativeLayout->reload))return false;
    auto* target=reinterpret_cast<void*>(image+nativeLayout->reload.setCount);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&NativeCountHook),reinterpret_cast<void**>(&nativeCount))!=MH_OK)return false;
    if(MH_EnableHook(target)==MH_OK)return true;MH_RemoveHook(target);nativeCount=reinterpret_cast<SetInt>(target);return false;
}
void Sound(unsigned events){
#ifndef KL2_MANUAL_RELOAD_TEST
    using E=ReloadAudioKL2::Effect;const auto play=[](E e){if(ReloadAudioKL2::Play(e,engine.category))++sounds;};
    if(events&M::Eject)play(E::Release);if((events&M::Take)&&!(events&M::Recovered))play(E::Take);if(events&(M::Recovered|M::Stow))play(E::Recover);if(events&M::DryFire)play(E::Empty);if(events&M::Insert)play(E::Insert);if(events&M::Back)play(E::Back);if(events&M::Forward)play(E::Forward);if(events&M::Impact)play(E::Impact);
#else
    (void)events;
#endif
}
std::uintptr_t __fastcall Start(void* self,void*){
    NativeAction owned;Context c;
    const auto action=reinterpret_cast<std::uintptr_t>(self);for(auto& a:blockedActions)if(a==action)a=0;
    if(VrInventoryKL2::Enabled()){
        std::uint32_t type=0,owner=0;
        std::uintptr_t player=0;
        if(Value(action,type)&&type==image+nativeLayout->reload.actionType&&Value(action+8,owner)&&
           O::CurrentPlayer(image,Read,player,nativeLayout->player)&&owner==player){
            // The weapon may only become identifiable inside originalStart.
            // Never let a transient empty attacher bypass the local input gate.
            if(!Owned(self,owned)||BlockAutomaticReload(player,owned.item,owned.itemReference)){
                const auto slot=blockedCursor++%16;
                blockedActions[slot]=action;blockedActionSources[slot]={};blockedActionScenes[slot]=0;
                ++suppressed;return 0;
            }
            reloadPress.consumed=true;
            if(BlockNativeFallback(player,owned.item)){
                const auto slot=blockedCursor++%16;
                blockedActions[slot]=action;blockedActionSources[slot]={};blockedActionScenes[slot]=0;
                ++suppressed;return 0;
            }
        }
    }
    if(Permission()&&Owned(self,owned)&&Candidate(owned.player,c)&&MechanismReady(c)){
        AcquireSRWLockShared(&lock);const bool mayEject=view.item!=c.item||(view.inserted&&view.phase!=PhysicalReloadKL2::Phase::Finishing&&view.phase!=PhysicalReloadKL2::Phase::Seated&&view.phase!=PhysicalReloadKL2::Phase::Slide);ReleaseSRWLockShared(&lock);
        const bool reloadEdge=(GetAsyncKeyState('R')&0x8000)&&!keyWasDown;
        // Native auto-reload also calls Start on an empty weapon. Only a
        // deliberate reload edge may eject the manual magazine; otherwise
        // unloading the chamber would immediately start another reload.
        if(mayEject&&reloadEdge)requestedItem=c.item;
        const auto slot=blockedCursor++%16;owned.model=c.model;blockedActions[slot]=owned.action;blockedActionSources[slot]=owned;blockedActionScenes[slot]=NativeWeaponKL2::RecoilSceneGeneration();
        ++suppressed;TraceNativeAction(WeaponTraceEvent::NativeStart,owned,true);return 0;}
    NativeAction before;Context initial;const bool haveInitial=Owned(self,before)&&Candidate(before.player,initial)&&ReadAmmo(initial,true);
    const auto result=originalStart(self);if((result&255)&&Owned(self,owned)){
        if(haveInitial&&owned.player==before.player&&owned.item==before.item&&owned.itemReference==before.itemReference){owned.model=initial.model;owned.beginCount=initial.ammo.count;owned.beginReserve=initial.ammo.reserve;}
        AcquireSRWLockExclusive(&lock);observation=owned;if(haveInitial&&initial.category==1)CylinderMotion(initial.player,initial.model,true)->motion.Begin();if(partContacts.item==owned.item&&partContacts.itemReference==owned.itemReference)partContacts.meshMouth=false;ReleaseSRWLockExclusive(&lock);++started;TraceNativeAction(WeaponTraceEvent::NativeStart,owned,false);}return result;
}
bool Suppressed(std::uintptr_t action){for(auto a:blockedActions)if(a==action&&a)return true;return false;}
std::uintptr_t __fastcall Update(void* self,void*){if(Suppressed(reinterpret_cast<std::uintptr_t>(self)))return 0;const auto result=originalUpdate(self);NativeAction owned;if(Owned(self,owned)){AcquireSRWLockExclusive(&lock);if(observation.action==owned.action&&observation.item==owned.item&&observation.itemReference==owned.itemReference){observation.tick=owned.tick;++updated;}ReleaseSRWLockExclusive(&lock);}return result;}
std::uintptr_t __fastcall End(void* self,void*){
    NativeAction owned,observed;const bool own=Owned(self,owned);const auto action=reinterpret_cast<std::uintptr_t>(self);
    for(unsigned i=0;i<std::size(blockedActions);++i)if(blockedActions[i]==action){
        blockedActions[i]=0;const auto source=blockedActionSources[i];const auto epoch=blockedActionScenes[i];blockedActionSources[i]={};blockedActionScenes[i]=0;
        std::uint32_t model=0;
        if(own&&Permission()&&nativeCleanupProfile&&source.action==action&&source.player==owned.player&&source.item==owned.item&&source.itemReference==owned.itemReference&&
           Value(owned.item+0xC4,model)&&model==source.model&&epoch==NativeWeaponKL2::RecoilSceneGeneration()&&
           (!cleanupTicket.active||cleanupTicket.item!=source.item||cleanupTicket.reference!=source.itemReference||cleanupTicket.scene!=epoch))
            cleanupTicket={source.player,source.item,source.model,source.itemReference,epoch,GetTickCount(),true};
        if(own)TraceNativeAction(WeaponTraceEvent::NativeEnd,owned,true);return 1;}
    AcquireSRWLockShared(&lock);observed=observation;ReleaseSRWLockShared(&lock);
    const auto result=originalEnd(self);
    const bool completed=own&&observed.action==action&&observed.player==owned.player&&observed.item==owned.item&&observed.itemReference==owned.itemReference;
    if(completed){owned.model=observed.model;owned.beginCount=observed.beginCount;owned.beginReserve=observed.beginReserve;}
    AcquireSRWLockExclusive(&lock);if(observation.action==action){observation={};++finished;}ReleaseSRWLockExclusive(&lock);
    Context c;std::uint32_t state=0;std::uint8_t prepared=0,disabled=1,firing=1;
    const bool loaded=completed&&observed.beginCount>=0&&Candidate(owned.player,c)&&c.item==owned.item&&c.reference==owned.itemReference&&c.model==observed.model&&ReadAmmo(c,true)&&c.ammo.count>observed.beginCount;
    if(loaded&&c.category==1){auto row=WeaponTraceBase(WeaponTraceEvent::CylinderMotion,c);
            AcquireSRWLockExclusive(&lock);if(auto* profile=CylinderMotion(c.player,c.model)){row.flags=profile->motion.Finish(true)?1u:0u;row.count=int(profile->motion.samples);row.travel=std::sqrt(profile->motion.peak);if(profile->motion.ready)QueueCylinderCache(*profile);}ReleaseSRWLockExclusive(&lock);PushWeaponTrace(row);}
    if(loaded&&Value(c.item+0x50,state)&&state==1&&Value(c.item+0xE4,prepared)&&prepared&&Value(c.item+0xED,disabled)&&!disabled&&Value(c.item+0xEF,firing)&&!firing){
        engine.NativeReloadCompleted(c.player,c.JournalId(),c.model,c.ammo);
        EmptyState(c,false);
        auto row=WeaponTraceBase(WeaponTraceEvent::NativeLoaded,c);row.startCount=observed.beginCount;row.startReserve=observed.beginReserve;PushWeaponTrace(row);}
    if(observed.model){AcquireSRWLockExclusive(&lock);if(auto* profile=CylinderMotion(observed.player,observed.model))if(profile->motion.collecting)profile->motion.Finish(false);ReleaseSRWLockExclusive(&lock);}
    if(own)TraceNativeAction(WeaponTraceEvent::NativeEnd,owned,false);return result;
}
}
bool Install(bool enabled,LogCallback log){
    if(!enabled)return false;
    if(installed)return true;
    wchar_t exe[MAX_PATH]{};
    const DWORD length=GetModuleFileNameW(nullptr,exe,MAX_PATH);
    ExecutableIdentity identity;
    if(!length||length>=MAX_PATH||!InspectExecutable(exe,identity))return false;
    const auto* profile=Kl2NativeStartLayout::Find(identity);
    if(!profile)return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto readRva=[](std::uint32_t rva,void* out,std::size_t count){
        if(!Read(image+rva,out,count))return false;
        NativeOriginalView::Normalize(reinterpret_cast<const void*>(image+rva),out,count);
        return true;
    };
    const auto base=static_cast<std::uint32_t>(image);
    const auto& p=profile->reload;
    if(!NativeReloadKL2Profile::ActionSites(readRva,base,p))return false;
    nativeLayout=profile;
    reloadLog=log;partProbeEnabled=log!=nullptr;InitCylinderCache();
    ammoProfile=NativeReloadKL2Profile::AmmoSites(readRva,base,*profile);
    const bool standard=profile==&Kl2NativeStartLayout::Standard;
    const unsigned char rigid[]={0x8b,0x44,0x24,8,0x81,0xec,0xbc,0,0,0,0x56,0x57,0x8b,0xf9,0x8b,0x48,4,0x8b,0x41,0x14};
    const unsigned char ready[]={0x8a,0x44,0x24,4,0x88,0x81,0xe4,0,0,0,0xc2,4,0};
    manualProfile=ammoProfile&&Match(profile->manualReload.readySetter,ready,sizeof(ready))&&
        Match(profile->weaponIntegration.rigidBinder,rigid,sizeof(rigid))&&
        NativeReloadKL2Profile::DescriptorSites(readRva,base,profile->reloadRender);
    nativeCapacity=reinterpret_cast<GetInt>(image+p.capacity);
    nativeCount=reinterpret_cast<SetInt>(image+p.setCount);
    nativeReserve=reinterpret_cast<SetInt>(image+p.setReserve);
    renderWorld=reinterpret_cast<SetWorld>(image+profile->camera.bindWorld);
    void* targets[]={reinterpret_cast<void*>(image+p.start),reinterpret_cast<void*>(image+p.update),reinterpret_cast<void*>(image+p.end)};
    void* hooks[]={reinterpret_cast<void*>(&Start),reinterpret_cast<void*>(&Update),reinterpret_cast<void*>(&End)};
    if(!standard){
        originalStart=reinterpret_cast<Action>(targets[0]);
        originalUpdate=reinterpret_cast<Action>(targets[1]);
        originalEnd=reinterpret_cast<Action>(targets[2]);
        const std::array<NativeVirtualSlots::Slot,3> slots{{
            {reinterpret_cast<void**>(image+p.actionType+8),targets[0],hooks[0]},
            {reinterpret_cast<void**>(image+p.actionType+0x10),targets[1],hooks[1]},
            {reinterpret_cast<void**>(image+p.actionType+0x14),targets[2],hooks[2]}
        }};
        if(!NativeVirtualSlots::Install(slots))return false;
    }else{
        void** originals[]={reinterpret_cast<void**>(&originalStart),reinterpret_cast<void**>(&originalUpdate),reinterpret_cast<void**>(&originalEnd)};
        unsigned n=0;
        for(;n<3;++n)if(MH_CreateHook(targets[n],hooks[n],originals[n])!=MH_OK)break;
        bool okay=n==3;
        for(unsigned i=0;okay&&i<3;++i)okay=MH_QueueEnableHook(targets[i])==MH_OK;
        if(okay)okay=MH_ApplyQueued()==MH_OK;
        if(!okay){for(unsigned i=0;i<n;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}return false;}
    }
    installed=true;
    manualProfile=manualProfile&&InstallCountGuard();
    nativeReadyProfile=manualProfile&&ReloadNativeReadyKL2::Profile(Match,*nativeLayout);
    nativeCleanupProfile=manualProfile&&ReloadNativeCleanupKL2::Profile(Match,*nativeLayout);
    const bool requestGate=manualProfile&&InstallReloadRequest();
    if(log)log(requestGate?"KL2 manual reload: owned request suppressed before native action and post-action fire latch.":"KL2 manual reload: original request retained; action backstop and release cleanup remain available.");
    if(log)log(nativeCleanupProfile?"KL2 manual reload: native End input-latch cleanup retained after fresh trigger release.":"KL2 manual reload: native input-latch cleanup profile unavailable.");
    if(log)log(nativeReadyProfile?"KL2 manual ready bridge: qualified native completion only for journal-ready idle gun with no pending burst.":"KL2 manual ready bridge unavailable; original native preparation retained.");
    const bool nativeMagazines=manualProfile&&InstallMagazineRendering();
    const bool nativeCartridges=standard&&manualProfile&&cartridge.Initialize(image,Read);
    const bool keepPistols=standard&&manualProfile&&InstallPistolSwitch();
    if(!standard)manualProfile=manualProfile&&nativeReadyProfile&&nativeCleanupProfile&&requestGate&&nativeMagazines;
    if(manualProfile&&log)log(keepPistols?"KL2 pistol switch: native selection retires outgoing pistol, draws incoming and stores outgoing in reserve; explicit drops unchanged.":"KL2 pistol switch: stock drop path retained; profile unavailable.");
    if(manualProfile&&log)log(nativeMagazines?"KL2 manual reload: native magazine packet/material/shadow replay enabled for qualified weapon loaders.":"KL2 manual reload: native magazine packet profile unavailable.");
    if(manualProfile&&log)log(nativeCartridges?"KL2 manual cartridge: qualified native ZParticle ejection effect enabled.":"KL2 manual cartridge: native particle profile unavailable.");
    if(log&&manualProfile)log(discardPolicy.load()==M::DiscardPolicy::Recover?"KL2 magazine discard: recover remaining ammo; three cosmetic copies, lifetime0.75s, no floor trace or pickup.":"KL2 magazine discard: lose remaining ammo; three cosmetic copies, lifetime0.75s, no floor trace or pickup.");
    if(log)log(manualProfile?"KL2 manual reload: original Start suppressed BEFORE animation; simulation owns magazines, native ammo and manual chamber.":"KL2 reload observer installed; manual ammo profile refused.");return true;
}
void SetRecoverEjectedAmmo(bool recover){const auto next=recover?M::DiscardPolicy::Recover:M::DiscardPolicy::Lose;
    if(discardPolicy.exchange(next)!=next&&reloadLog)reloadLog(recover?"KL2 magazine discard policy changed: recover remaining ammo.":"KL2 magazine discard policy changed: lose remaining ammo.");}
void SetPhysicalMode(bool enabled,bool available){const bool wanted=enabled&&manualProfile&&NativeDualKL2::SimulationAvailable(),previous=physicalEnabled.load();
    static bool dependencyReported=false;
    if(enabled&&manualProfile&&!NativeDualKL2::SimulationAvailable()){
        if(!dependencyReported&&reloadLog)reloadLog("KL2 manual reload unavailable: owned simulation callback missing; original firing and reload retained.");
        dependencyReported=true;
    }else dependencyReported=false;
#ifndef KL2_MANUAL_RELOAD_TEST
    // DirectSound work stays on the worker. Holster, ammo and impact
    // events use independent channels, separate from handoff haptics.
    static bool inventoryAudio=false;
    static InventoryFeedback::Reader cues;
    static InventoryFeedback::SoundEvent ammoSound,impactSound,landingSound;
    const bool inventory=VrInventoryKL2::Enabled();
    if((wanted&&!previous)||(inventory&&!inventoryAudio))ReloadAudioKL2::Initialize();
    inventoryAudio=inventory;
    if(inventory&&available){
        const auto view=VrInventoryKL2::Snapshot();
        const auto now=GetTickCount();
        // The game's event 7 can be inaudible on a detached holster item.
        // Use the installed pickup sample independently of holster rustles.
        ammoSound.Update(view.ammoSoundTick,now,[&]{
            if(!ReloadAudioKL2::Play(ReloadAudioKL2::Effect::Recover))return false;
            ++sounds;
            return true;
        });
        landingSound.Update(view.landingTick,now,[&]{
            if(view.impactTick&&DWORD(view.impactTick-view.landingTick)<120)return true;
            if(!ReloadAudioKL2::Play(ReloadAudioKL2::Effect::Landing))return false;
            ++sounds;return true;
        });
        impactSound.Update(view.impactTick,now,[&]{
            using E=ReloadAudioKL2::Effect;
            return ReloadAudioKL2::Play(view.metalImpact?E::GunHit:E::FistHit);
        });
        const auto bits=view.holsterSounds.bits;
        cues.Update(bits,now,view.tick&&now-view.tick<=150?3u:0u,[&](unsigned h,InventoryFeedback::Pulse){
            using E=ReloadAudioKL2::Effect;
            const auto cue=InventoryFeedback::Cue((bits>>InventoryFeedback::Shift(h))&3u);
            ReloadAudioKL2::Play(cue==InventoryFeedback::Cue::Shoulder?E::Shoulder:
                                 cue==InventoryFeedback::Cue::Draw?E::Draw:E::Stow);
        });
    }else cues={};
#else
    (void)previous;
#endif
    if(wanted!=previous&&reloadLog){char message[256];std::snprintf(message,sizeof(message),
        "KL2 reload mode transition: enabled=%u configured=%u profile=%u callback=%u gameplay=%u tick=%lu.",
        unsigned(wanted),unsigned(enabled),unsigned(manualProfile.load()),unsigned(NativeDualKL2::SimulationAvailable()),unsigned(available),static_cast<unsigned long>(GetTickCount()));reloadLog(message);}
    physicalConfigured=enabled;physicalEnabled.store(wanted);physicalAvailable=available;permissionTick=GetTickCount();
    if(!wanted){requestedItem=0;AcquireSRWLockExclusive(&lock);view={};viewManualOwnership=false;handCapture={};pickupFeedback={};ReleaseSRWLockExclusive(&lock);}
    FlushPartProbes();
}
bool IndependentEject(){return physicalEnabled.load();}
bool EjectOffhand(std::uintptr_t player,std::uintptr_t item,std::uint32_t generation,unsigned hand){
    if(hand>1||!item||!generation||!Permission()||!NativeDualKL2::SimulationCallbackActive(player)||
       !room||NativeAimKL2::SceneToken(player)!=room||engine.player!=player)return false;
    const auto held=VrInventoryKL2::Snapshot();
    Context c;
    if(held.player!=player||held.held!=3||held.primary!=1-hand||
       held.slots.hand[hand]!=VrInventoryKL2::Item{item,generation}||!Candidate(player,c,0)||c.item!=item||c.inventoryRef!=generation||
       Mechanism(c)==PhysicalReloadKL2::Loader::Native)return false;
    NativeHandsKL2::VisualFrame hands;
    if(!ReadAmmo(c,true,0)||!NativeHandsKL2::SnapshotVisual(hands)||hands.player!=player||
       hands.inventoryWeapon[hand]!=item||hands.inventoryReference[hand]!=generation||
       !hands.tracked[hand]||GetTickCount()-hands.tick>150||!ValidatePose(hands.finalWrist[hand],.05f))return false;
    M::Frame f;f.units=hands.unitsPerMetre;
    f.receiver=PhysicalReloadKL2::Receiver(hands.finalWrist[hand],PhysicalReloadKL2::ForCategory(c.category),f.units);
    const auto events=engine.OtherButton(player,c.JournalId(),c.model,c.category,c.ammo,f,
        [&](const M::Ammo& next){return Apply(c,next,0);});
    if(events&M::Eject){++ejected;EmptyState(c,true);}
    if(events&M::Forward)++racked;
    if(events)Sound(events);
    return true;
}
void SimulationTick(std::uintptr_t player){
    if(!NativeDualKL2::SimulationCallbackActive(player))return;
    const bool inventory=VrInventoryKL2::Enabled();
    const auto intent=inventory&&physicalEnabled?VRBridge::ReadPickup():VRBridge::PickupInput{};
    const bool direct=intent.valid&&intent.eject<2;
    const bool keyboard=(GetAsyncKeyState('R')&0x8000)!=0;
    if(!inventory||(!keyboard&&!direct))reloadPress={};
    else if(!reloadPress.down){
        const auto held=VrInventoryKL2::Snapshot();
        if(direct){
            const auto gun=held.slots.hand[intent.eject];
            reloadPress.down=true;reloadPress.player=player;reloadPress.tick=intent.tick;
            reloadPress.ownership=held.ownershipTick;
            if(held.player==player&&held.primary==intent.eject&&(held.held&(1u<<intent.eject))&&
               GetTickCount()-held.tick<=100&&std::int32_t(intent.tick-held.ownershipTick)>=0&&
               ManualEjectAvailable(player,gun.address,gun.reference))reloadPress.gun=gun;
        }else reloadPress.Allows(player,held,GetTickCount());
    }
    if(!Permission()){requestedItem=0;engine.Neutral();dryTrigger={};keyArmed=false;cleanupTicket={};return;}
    const auto token=NativeAimKL2::SceneToken(player);if(!token)return;
    NativeAction native;AcquireSRWLockShared(&lock);native=observation;ReleaseSRWLockShared(&lock);
    std::uint32_t nativeReference=0;
    if(native.action&&((room&&room!=token)||native.player!=player||!O::HeldBy(image,player,native.item,1,Read,*nativeLayout)||
       !Value(native.item+0x54,nativeReference)||nativeReference!=native.itemReference)){
        AcquireSRWLockExclusive(&lock);if(observation.action==native.action&&observation.item==native.item&&observation.itemReference==native.itemReference)observation={};ReleaseSRWLockExclusive(&lock);
    }
    if(room!=token||engine.player!=player){if((room&&room!=token)||(engine.player&&engine.player!=player))cleanupTicket={};ForgetEmptyWells();cylinderTravel[0]=cylinderTravel[1]={};engine={};binding={};bodyPocket.Reset();cartridge.player=cartridge.item=0;cartridge.lastSerial=0;AcquireSRWLockExclusive(&lock);partContacts={};palmAnchors={};fingerAnchors={};handCapture={};pickupFeedback={};for(auto& record:knownLoaders)record={};knownLoaderCursor=0;ReleaseSRWLockExclusive(&lock);for(auto& known:floorKnown)known=false;room=token;lastPhysics=0;}
    const DWORD now=GetTickCount();const float dt=lastPhysics?float(now-lastPhysics)*.001f:0;lastPhysics=now;Context c;const bool haveWeapon=Candidate(player,c)&&ReadAmmo(c,true);
    if(haveWeapon)RefillHelicopterSupply(c);
    if(cleanupTicket.active&&(!haveWeapon||cleanupTicket.player!=c.player||cleanupTicket.item!=c.item||cleanupTicket.model!=c.model||cleanupTicket.reference!=c.reference))cleanupTicket={};
    NativeHandsKL2::VisualFrame hands;const bool tracked=NativeHandsKL2::SnapshotVisual(hands)&&hands.player==player&&now-hands.tick<=150&&now-hands.inputTick<=150;const float units=tracked?hands.unitsPerMetre:100.f;
    if(haveWeapon)CompleteNativeReloadCleanup(c,hands,tracked,now);
    const auto id=haveWeapon?c.JournalId():0;
    if(engine.item&&engine.item!=id)requestedItem=0;
    if(!haveWeapon||binding.item!=c.item||binding.root!=c.root||binding.model!=c.model||binding.reference!=c.reference||(tracked&&(binding.hand!=hands.weaponHand||binding.ack!=hands.recenterAck||binding.rig!=hands.model||binding.rest!=hands.rest))){
        binding={};AcquireSRWLockExclusive(&lock);partContacts={};ReleaseSRWLockExclusive(&lock);
    }
    if(haveWeapon&&tracked){
        // First scripted equips may publish a provisional wrist/item socket.
        // Keep visual contacts in the same frame as the currently rendered gun
        // until the authored grip settles. Updating this binding never selects
        // a new ammo journal or replays the native reload.
        bool refresh=!binding.valid||!binding.canonical;
        if(!refresh){const auto gun=NativeWeaponKL2::SnapshotVisualDiagnostics().latest[1];
            if(gun.valid&&gun.player==c.player&&gun.weapon==c.item&&gun.physicalHand==hands.weaponHand&&
               gun.recenterAck==hands.recenterAck&&gun.rigModel==hands.model&&gun.rigRest==hands.rest&&now-gun.tick<=150){
                const Vec3 position{gun.gripPositionMetres[0],gun.gripPositionMetres[1],gun.gripPositionMetres[2]};
                const auto delta=Subtract(position,binding.socket.position);
                const Vec3 forward{gun.gripBasisFUR[0],gun.gripBasisFUR[1],gun.gripBasisFUR[2]},up{gun.gripBasisFUR[3],gun.gripBasisFUR[4],gun.gripBasisFUR[5]};
                refresh=!gun.canonical||Dot(delta,delta)>.0005f*.0005f||Dot(forward,binding.socket.basis.forward)<.9999939f||Dot(up,binding.socket.basis.up)<.9999939f;
            }
        }
        if(refresh)Bind(c,hands);
    }
    const auto loader=haveWeapon?Mechanism(c):PhysicalReloadKL2::Loader::Native;
    // A real rigid slide gets a short cycle on observed discharge. Leave
    // all chamber, trigger and ammunition state to the simulation.
    static std::uint64_t cycleItem=0;
    static DWORD cycleStart=0;
    if(!haveWeapon||c.category!=2||engine.player!=player||engine.item!=id||engine.model!=c.model||
       engine.phase!=PhysicalReloadKL2::Phase::Ready||!engine.inserted||!engine.chamber){
        cycleItem=0;
    }else if(c.ammo.count+1==engine.ammo.count&&c.ammo.reserve==engine.ammo.reserve){
        cycleItem=id;cycleStart=now;
    }
    const bool manualWeapon=loader!=PhysicalReloadKL2::Loader::Native;
    engine.discardPolicy=discardPolicy.load();
    const bool selecting=manualWeapon&&(!engine.selected||engine.item!=id||engine.model!=c.model);
    engine.Select(player,manualWeapon?id:0,manualWeapon?c.model:0,manualWeapon?c.category:0,manualWeapon?c.ammo:M::Ammo{},units);
    const bool key=(keyboard||direct)&&
        (!inventory||(reloadPress.gun==VrInventoryKL2::Item{c.item,c.inventoryRef}&&c.inventoryRef&&
                      reloadPress.player==player&&now-reloadPress.tick<=150&&
                      reloadPress.ownership==VrInventoryKL2::Snapshot().ownershipTick));
    if(!key)keyArmed=true;
    if(manualWeapon&&keyArmed&&key&&!keyWasDown&&(engine.inserted||c.category==1)&&engine.phase!=PhysicalReloadKL2::Phase::Slide&&engine.phase!=PhysicalReloadKL2::Phase::Finishing&&engine.phase!=PhysicalReloadKL2::Phase::Seated)requestedItem=c.item;
    keyWasDown=key;unsigned events=0;
    if(haveWeapon){
        M::Frame input;input.tick=now;input.units=units;input.valid=tracked&&binding.valid&&hands.controllerValid[0]&&hands.controllerValid[1]&&hands.tracked[binding.hand];input.blocked=!manualWeapon;input.sample=tracked?hands.inputTick:0;input.scene=NativeWeaponKL2::RecoilSceneGeneration();input.reference=tracked?hands.recenterAck:UINT32_MAX;input.eject=manualWeapon&&requestedItem==c.item;
        input.slideAvailable=loader==PhysicalReloadKL2::Loader::MagazineAndSlide;
        input.readyOnInsert=loader==PhysicalReloadKL2::Loader::MagazineOnly||loader==PhysicalReloadKL2::Loader::Cylinder;
        NativePartContacts parts;AcquireSRWLockShared(&lock);parts=partContacts;ReleaseSRWLockShared(&lock);if(parts.item!=c.item||parts.itemReference!=c.reference)parts={};
        const bool poseBound=input.valid;input.valid=poseBound&&(c.category==0||c.category==2||(parts.frame&&parts.receiver&&(!input.slideAvailable||parts.slide)));
        if(poseBound){const auto off=1-binding.hand;input.grip=hands.grip[off];
            input.supportGripHeld=NativeHandsKL2::SupportGripHeld(player,c.item,off);
            // Drive gestures from the raw controller, independently of the
            // captured draw hand; otherwise a constrained slide cannot move.
            input.palm=CavityWorld(hands,off,hands.controllerWrist[off]);input.pickupPoint=input.palm.position;input.pickupPointValid=true;
            input.slideDriverPoint=hands.controllerWrist[off].position;input.slideDriverValid=true;
            input.actionPickup=(GetAsyncKeyState('E')&0x8000)!=0;input.pickupRay=hands.centre;input.pickupRayValid=ValidatePose(input.pickupRay,.05f);
            NativeAuthoredInteractionKL2::Snapshot action;
            input.allowActionPickup=!NativeHudKL2::ActionAvailable(player)&&!NativeAuthoredInteractionKL2::Current(image,player,Read,action);
            const auto& wrist=hands.finalWrist[binding.hand];input.gun=NativeWeaponKL2Math::ToWorld(wrist,binding.gunLocal);
            input.receiver=NativeWeaponKL2Math::ToWorld(wrist,parts.receiver?parts.receiverLocal:binding.receiverLocal);input.slide=NativeWeaponKL2Math::ToWorld(wrist,parts.slide?parts.slideLocal:binding.slideLocal);
            input.seatedReceiver=input.receiver;if(parts.item==c.item&&parts.receiver)input.seatedReceiver=NativeWeaponKL2Math::ToWorld(wrist,parts.seatedLocal);else input.seatedReceiver.position=Add(input.receiver.position,Scale(input.receiver.basis.forward,.055f*units));input.seatedReceiverValid=true;
            if(c.category==2&&!parts.slide){
                // A loaded SMG can be manually cleared too. The smaller
                // ready-state contact leaves the normal support grip free.
                input.slideAvailable=true;
                if(parts.anchorValid&&ValidatePose(parts.anchorLocal,.05f))
                    input.slide.position=NativeWeaponKL2Math::ToWorld(wrist,parts.anchorLocal).position;
                input.slideRadius=engine.phase==PhysicalReloadKL2::Phase::NeedsChamber?.078f:.057f;
            }
            if(parts.slide){input.slideSegmentValid=true;input.slideA=Add(wrist.position,NativeWeaponKL2Math::Transform(wrist.basis,parts.slideA));input.slideB=Add(wrist.position,NativeWeaponKL2Math::Transform(wrist.basis,parts.slideB));input.slideRadius=parts.slideRadius;
                input.slideBox=NativeWeaponKL2Math::ToWorld(wrist,parts.slideBoxLocal);input.slideHalf=parts.slideHalf;input.slideBoxValid=true;input.slideClearance=SlideClearance(parts);}
            input.magazine=Feed(MagazineGrip(hands,off,hands.controllerWrist[off],parts),units,parts.receiver?parts.feedLength:.065f);input.magazineValid=true;input.magazineBodyLength=parts.receiver?2*parts.feedLength:.13f;
            ReloadBodyPocketKL2::Input pocketInput;pocketInput.player=player;pocketInput.scene=input.scene;pocketInput.reference=hands.recenterAck;
            pocketInput.pairId=hands.pairId;pocketInput.tick=now;pocketInput.sample=hands.inputTick;pocketInput.units=units;pocketInput.head=hands.centre;
            pocketInput.rootAnchor=hands.rawRoot.position;pocketInput.rootAnchorValid=hands.bodyAvailableForMesh&&ValidatePose(hands.rawRoot,.05f);
            ReloadBodyPocketKL2::Volume pocket;const bool inventorySpace=bodyPocket.Step(pocketInput,pocket);
            if(inventory){
                const auto slots=VrInventoryKL2::Snapshot();
                const VrInventoryKL2::Item gun{c.item,c.inventoryRef};
                const bool selected=slots.player==player&&slots.primary==binding.hand&&slots.slots.hand[binding.hand]==gun;
                if(!selected){input.valid=false;requestedItem=0;}
                // Use one inventory sample for both occupancy and the squeeze.
                // Do not retest the solved hand against an animated body.
                const bool freeHand=selected&&!slots.slots.hand[off]&&(slots.freeHands&(1u<<off));
                input.allowSupply=freeHand&&slots.beltClaim[off]==gun&&slots.tick&&now-slots.tick<=120;
                input.beltClaim=input.allowSupply;
                if(input.beltClaim){
                    input.beltPress=slots.beltPress[off];
                    input.supportGripHeld=false;
                }
                // A newer inventory squeeze can lead the solved wrist.
                // Keep release paired with the actual tip pose. A stale
                // inventory sample must never veto a more recent grip.
                if(input.beltClaim&&!engine.held&&slots.controllerTick&&now-slots.controllerTick<=100&&
                   static_cast<std::int32_t>(slots.controllerTick-input.sample)>0&&slots.controllerGrip[off]>.55f)
                    input.grip=slots.controllerGrip[off];
                // X/A acts on the selected well, independent of the hand
                // needed later to pick up, seat or chamber a magazine.
                if(slots.held==3||slots.slots.hand[off]||slots.portableHand==off){
                    input.ejectOnly=true;
                    // The release button needs the owner's wrist, not the
                    // other hand or a visible charging handle. Insertion
                    // and racking still require real part contacts.
                    if(!input.valid&&manualWeapon&&KnownAK(c))input.valid=true;
                    input.grip=0;input.actionPickup=false;
                    input.allowActionPickup=false;input.slideAvailable=false;
                }
            }else input.allowSupply=inventorySpace&&ReloadBodyPocketKL2::CanSupply(pocket,hands.controllerWrist[off].position,!engine.inserted);
            input.returnToPocket=inventorySpace&&ReloadBodyPocketKL2::Contains(pocket,input.palm.position);
        }
        const auto before=engine;events=manualWeapon?engine.Tick(input):0;
        // The provisional view only discovers native contact geometry. It
        // owns no ammo journal and must never apply that journal's empty ammo.
        const bool applied=!manualWeapon||Apply(c,engine.ammo);
        if(!applied){engine=before;events=0;rejectReason=Transaction;++rejected;}
        if(manualWeapon&&applied)EnsureNativePrepared(c,JournalChamberReady(c));
        if(events&M::Recovered){auto row=WeaponTraceBase(WeaponTraceEvent::MagazineRecovery,c);const auto& source=engine.lastRecoveredSource;
            row.recoveryItem=std::uint32_t(source.item);row.recoveryReference=std::uint32_t(source.item>>32);row.recoveryModel=source.model;
            row.heldRounds=engine.lastRecoveredRounds;row.flags=engine.lastRecoveryQueued?1u:0u;row.reserve=engine.ammo.reserve;PushWeaponTrace(row);}
        if(events&M::RoundEject){extractionBefore=c.ammo.count;extractionAfter=engine.ammo.count;++mechanismExtracted;
            auto port=input.slide;
            if(parts.handle&&parts.slide)port=NativeWeaponKL2Math::ToWorld(hands.finalWrist[binding.hand],parts.portLocal);
            else if(parts.slide){port=NativeWeaponKL2Math::ToWorld(hands.finalWrist[binding.hand],parts.slideBoxLocal);
                port.position=Add(port.position,Add(Scale(port.basis.right,parts.slideHalf.x+.001f*units),
                    Add(Scale(port.basis.up,parts.slideHalf.y*.25f),Scale(input.gun.basis.forward,parts.slideHalf.z*.1f))));}
            if(!parts.handle)port.position=Subtract(port.position,Scale(input.gun.basis.forward,ReloadMagwellProfilesKL2::SlideDistance(engine.slideTravel,parts.policeSlide)*units));
            NativeReloadCartridgeKL2::Input fx;fx.player=player;fx.item=c.item;fx.eventSerial=engine.ejectedRounds;
            fx.scene=input.scene;fx.reference=input.reference;fx.tick=hands.inputTick;fx.now=now;fx.unitsPerMetre=units;fx.position=port.position;
            fx.velocity=Scale(Add(Scale(input.gun.basis.right,1.1f),Add(Scale(input.gun.basis.up,.7f),Scale(input.gun.basis.forward,-.15f))),units);
            const auto fresh=[&](){std::uint32_t reference=0;NativeHandsKL2::VisualFrame current;
                return Permission()&&NativeDualKL2::SimulationCallbackActive(player)&&NativeWeaponKL2::RecoilSceneGeneration()==input.scene&&
                    Value(c.item+0x54,reference)&&reference==c.reference&&NativeHandsKL2::SnapshotVisual(current)&&current.player==player&&
                    current.recenterAck==input.reference&&now-current.inputTick<=150&&current.weaponHand==binding.hand;};
            if(cartridge.EmitAcceptedRound(fx,Read,fresh))++cartridgeEmitted;else ++cartridgeDeclined;
        }
        if(dryTrigger.Step(id,input.scene,input.reference,now,input.valid?hands.trigger[binding.hand]:0,input.valid&&manualWeapon,
                (!engine.chamber||engine.ammo.count<=0)&&engine.phase!=PhysicalReloadKL2::Phase::Slide&&engine.phase!=PhysicalReloadKL2::Phase::Finishing)){
            events|=M::DryFire;++mechanismDryClicks;
        }
        // Reconcile a rediscovered item with its own journal, including
        // a loaded replacement that the engine put into a reused pool slot.
        if(applied&&manualWeapon&&engine.item==id&&(selecting||(events&(M::Eject|M::Insert))))
            EmptyState(c,!engine.inserted);
        if(events&M::Eject){++ejected;requestedItem=0;}if(!engine.inserted)requestedItem=0;if(events&M::Insert){++inserted;requestedItem=0;}if(events&M::Forward)++racked;if(!input.valid){++waiting;rejectReason=tracked?Socket:Hands;}else rejectReason=manualWeapon?None:Loader;
        TraceWeaponInput(c,hands,input,parts,manualWeapon,events);
        PhysicalReloadKL2::Visual out;out.active=true;out.player=player;out.item=c.item;out.reference=input.reference;out.scene=input.scene;out.units=units;out.tick=now;out.gunValid=poseBound;out.hand=binding.valid?1-binding.hand:0;out.category=c.category;out.phase=!manualWeapon?PhysicalReloadKL2::Phase::Ready:(input.valid?engine.phase:PhysicalReloadKL2::Phase::Tracking);out.held=engine.held;out.seated=engine.phase==PhysicalReloadKL2::Phase::Finishing;out.inserted=!manualWeapon||engine.inserted;out.slideTravel=ReloadMagwellProfilesKL2::SlideDistance(engine.slideTravel,parts.policeSlide);out.receiver=input.receiver;out.slide=input.slide;out.gun=input.gun;out.magazine=engine.lastMagazine;
        static ChargingHandleKL2::ReturnStroke tabReturn;
        const bool returning=parts.handle&&parts.slide&&input.valid&&manualWeapon&&
            (engine.phase==PhysicalReloadKL2::Phase::Ready||engine.phase==PhysicalReloadKL2::Phase::NeedsChamber||
             engine.phase==PhysicalReloadKL2::Phase::Supply);
        const float spring=tabReturn.Sample(returning?id:0,now,before.phase==PhysicalReloadKL2::Phase::Slide,before.slideTravel);
        if(returning)out.slideTravel=spring;
        if(cycleItem&&cycleItem==id&&now-cycleStart<68&&engine.phase==PhysicalReloadKL2::Phase::Ready){
            const float ms=float(now-cycleStart);
            out.slideTravel=.032f*(ms<20.f?(.32f+.68f*ms/20.f):(68.f-ms)/48.f);
        }
        out.fireBlocked=manualWeapon&&(!engine.chamber||engine.ammo.count<=0||(engine.phase==PhysicalReloadKL2::Phase::Slide&&engine.slideTravel>.003f));
        out.magazineRounds=engine.heldRounds;
        if(engine.phase==PhysicalReloadKL2::Phase::Finishing&&!engine.seatReleased)out.phase=PhysicalReloadKL2::Phase::Seated;
        ReloadHandCapture capture;AcquireSRWLockShared(&lock);capture=handCapture;ReleaseSRWLockShared(&lock);
        if(poseBound){const auto off=1-binding.hand;const auto& wrist=hands.finalWrist[binding.hand];out.weaponWrist=wrist;
            const bool capturing=input.valid&&(engine.phase==PhysicalReloadKL2::Phase::Finishing||engine.phase==PhysicalReloadKL2::Phase::Slide);
            if(capturing){bool rebuilt=false;if(capture.item!=c.item||capture.player!=player||capture.hand!=off||capture.phase!=engine.phase||capture.reference!=input.reference){
                    rebuilt=true;
                    capture={};capture.player=player;capture.item=c.item;capture.hand=off;capture.reference=input.reference;capture.phase=engine.phase;
                    capture.feedToWrist=NativeWeaponKL2Math::ToLocal(input.magazine,hands.controllerWrist[off]);capture.seatStartLocal=NativeWeaponKL2Math::ToLocal(wrist,engine.seatStart);
                    capture.feedLength=(parts.receiver?parts.feedLength:.065f)*units;
                    const auto grip=Subtract(input.magazine.position,Scale(input.magazine.basis.forward,capture.feedLength));
                    capture.gripInWrist=NativeWeaponKL2Math::Inverse(hands.controllerWrist[off].basis,Subtract(grip,hands.controllerWrist[off].position));
                    auto target=hands.controllerWrist[off];auto contact=input.slide.position;
                    if(input.slideSegmentValid){const auto segment=Subtract(input.slideB,input.slideA);const float length=Dot(segment,segment);const float t=length>.0001f?std::clamp(Dot(Subtract(input.palm.position,input.slideA),segment)/length,0.f,1.f):0;contact=Add(input.slideA,Scale(segment,t));
                        if(parts.slide)contact=Add(contact,Scale(input.slide.basis.up,parts.slideHalf.y));}
                    if(engine.phase==PhysicalReloadKL2::Phase::Slide&&(parts.slide||c.category==2)){
                        AcquireSRWLockShared(&lock);const bool measured=fingerAnchors.player==player&&fingerAnchors.rig==hands.model&&fingerAnchors.rest==hands.rest&&fingerAnchors.valid[off];ReleaseSRWLockShared(&lock);
                        // Keep the actual controller wrist while the mechanism
                        // follows its stroke. Gripping does not snap the hand.
                        target=hands.controllerWrist[off];
                        auto row=WeaponTraceBase(WeaponTraceEvent::SlideGrip,c);row.part=off;row.flags=(measured?1u:0u)|4u;
                        const auto local=NativeWeaponKL2Math::ToLocal(input.gun,target);row.centre=Scale(local.position,1.f/units);row.basis=local.basis;row.half=Scale(parts.slideHalf,1.f/units);
                        const auto cavity=FingerLocal(hands,off),palm= PalmLocal(hands,off);row.cavityLocal=Scale(cavity.position,1.f/units);row.cavityBasis=cavity.basis;row.palmLocal=Scale(palm.position,1.f/units);PushWeaponTrace(row);
                    }else target.position=Add(target.position,Subtract(contact,input.palm.position));
                    capture.wristLocal=NativeWeaponKL2Math::ToLocal(engine.phase==PhysicalReloadKL2::Phase::Slide?input.slide:wrist,target);
                }
                capture.tick=now;capture.released=engine.seatReleased;capture.releaseTick=engine.seatReleaseSince;
                if(engine.phase==PhysicalReloadKL2::Phase::Finishing){
                    const auto guide=ReloadContactGeometryKL2::GuidedTip(input.receiver,input.seatedReceiver,units,c.category);
                    const auto start=NativeWeaponKL2Math::ToWorld(wrist,capture.seatStartLocal);const auto partial=BlendPose(start,guide,Smooth(float(now-engine.seatSince)/140.f));
                    if(engine.seatReleased){if(rebuilt||!before.seatReleased||before.phase!=PhysicalReloadKL2::Phase::Finishing)capture.releaseStartLocal=NativeWeaponKL2Math::ToLocal(wrist,partial);
                        out.magazine=BlendPose(NativeWeaponKL2Math::ToWorld(wrist,capture.releaseStartLocal),input.seatedReceiver,Smooth(float(now-engine.seatReleaseSince)/float(M::SeatTravelMs)));
                    }else out.magazine=partial;
                }
            }else capture={};
        }else if(capture.player!=player||capture.item!=c.item)capture={};
        const int target=input.valid?engine.ActionTarget(input):-1;
        const auto inv=inventory?VrInventoryKL2::Snapshot():VrInventoryKL2::View{};
        const unsigned primary=inventory&&inv.primary<2?inv.primary:1;
        if(c.category==1)out.cylinderWeight=cylinderTravel[primary].Step(id,!out.inserted,dt);
        if(inventory&&inv.held==3&&inv.primary<2&&inv.player==player){
            const auto gun=inv.slots.hand[1-primary];
            std::uint32_t model=0,type=0,ref=0;
            if(gun&&Value(gun.address+0xc4,model)&&model&&Value(model+0xac,type)&&type==1&&
               Value(gun.address+0x54,ref)&&ref){
                const auto otherId=(std::uint64_t(gun.reference)<<32)|gun.address;
                const auto journal=engine.SourceJournal(player,otherId,model,false);
                out.otherCylinder=gun.address;out.otherReference=ref;out.otherModel=model;
                out.otherGeneration=gun.reference;out.otherOpen=journal&&!journal->inserted;
                out.otherWeight=cylinderTravel[1-primary].Step(otherId,out.otherOpen,dt);
            }
        }
        const bool ownsManual=manualWeapon&&engine.selected&&(binding.valid||KnownManualSource(c));
        AcquireSRWLockExclusive(&lock);spareAvailable=manualWeapon&&engine.ammo.reserve>0;supplyGeneration=c.inventoryRef;view=out;viewItemReference=c.reference;viewManualOwnership=ownsManual;handCapture=capture;viewRig=tracked?hands.model:0;viewRest=tracked?hands.rest:0;
        pickupFeedback.player=player;pickupFeedback.tick=now;pickupFeedback.unitsPerMetre=units;pickupFeedback.targetAvailable=target>=0;
        if(target>=0){const auto& world=engine.world[target];pickupFeedback.target=Subtract(world.pose.position,Scale(world.pose.basis.forward,(parts.receiver?parts.feedLength:PhysicalReloadKL2::ForCategory(world.category).length*.5f)*units));pickupFeedback.targetRounds=unsigned(world.rounds);}
        if(events&M::Recovered){pickupFeedback.pickedTick=now;pickupFeedback.pickedRounds=unsigned(engine.lastRecoveredRounds);}if(events&M::RoundEject)pickupFeedback.ejectedTick=now;pickupFeedbackScene=input.scene;
        ReleaseSRWLockExclusive(&lock);if(events&M::ActionTake)++actionPicked;
    }else{dryTrigger={};AcquireSRWLockExclusive(&lock);view={};viewManualOwnership=false;handCapture={};pickupFeedback={};viewRig=viewRest=0;view.active=true;view.player=player;view.reference=tracked?hands.recenterAck:UINT32_MAX;view.units=units;view.tick=now;ReleaseSRWLockExclusive(&lock);c.player=player;TraceWeaponInput(c,hands,M::Frame{},NativePartContacts{},false,0);}
    engine.Advance(dt,units);
    if(engine.discardPolicy==M::DiscardPolicy::Physical){
        for(unsigned i=0;i<24;++i)if(engine.world[i].serial!=floorSerial[i]){floorSerial[i]=engine.world[i].serial;floorKnown[i]=false;}
        for(unsigned step=0;step<24;++step){const unsigned i=floorCursor++%24;if(!engine.NeedsFloor(i))continue;float height=0;if(NativeAimKL2::TraceFloor(player,engine.world[i].pose.position,units,height)){floorKnown[i]=true;floorHeights[i]=height;}break;}
        for(unsigned i=0;i<24;++i)if(engine.world[i].valid&&floorKnown[i]&&engine.Land(i,floorHeights[i],units)){events|=M::Impact;++contacts;}
    }
    AcquireSRWLockExclusive(&lock);for(unsigned i=0;i<24;++i)view.world[i]=engine.world[i];ReleaseSRWLockExclusive(&lock);Sound(events);
}
bool Active(std::uintptr_t player){if(!installed||!NativeWeaponKL2::RecoilSceneActive())return false;AcquireSRWLockShared(&lock);const auto copy=observation;ReleaseSRWLockShared(&lock);return copy.action&&copy.player==player&&GetTickCount()-copy.tick<=250&&O::HeldBy(image,player,copy.item,1,Read,*nativeLayout);}
bool PhysicalActive(std::uintptr_t player){if(!physicalEnabled)return false;AcquireSRWLockShared(&lock);const bool active=view.player==player&&view.item&&(view.phase!=PhysicalReloadKL2::Phase::Ready||requestedItem==view.item);ReleaseSRWLockShared(&lock);return active;}
bool BlockPhysicalFire(std::uintptr_t player,std::uintptr_t item,std::uintptr_t nativeCaller){
    blockedCount={};
    if(!Permission())return false;
    AcquireSRWLockShared(&lock);const auto copy=view;const auto itemReference=viewItemReference;const bool manualOwnership=viewManualOwnership;ReleaseSRWLockShared(&lock);
    // A queued reload is intent, not proof that the manual mechanism owns
    // this weapon now. Stale/unbound state must never disable ordinary fire.
    // Reload intent alone cannot make a chambered pistol inert. The pending
    // request may survive an equip/tracking gap; only the actual mechanism
    // (empty chamber or pulled bolt) has authority to reject this shot.
    const bool blocked=item&&copy.player==player&&copy.item==item&&manualOwnership&&GetTickCount()-copy.tick<=150&&
        copy.scene==NativeWeaponKL2::RecoilSceneGeneration()&&copy.fireBlocked;
    if(blocked){std::uint32_t reference=0,raw=0;
        if(!O::HeldBy(image,player,item,1,Read,*nativeLayout)||!Value(item+0x54,reference)||reference!=itemReference)return false;
        if(Value(item+0xDC,raw))blockedCount.Arm(image,player,item,copy.scene,reference,int(raw^0xBEEBBEEBu),GetTickCount(),nativeCaller,
            nativeLayout->reload.fireCall+0xc);
    }
    TraceWeaponFire(player,item,copy,itemReference,nativeCaller,blocked);
    return blocked;
}
bool ReserveBeltGrip(std::uintptr_t player,std::uintptr_t weapon,std::uint32_t generation,unsigned side,
                     Vec3 delta,bool press,bool aimed,bool nearObject){
    using Phase=PhysicalReloadKL2::Phase;
    if(!physicalEnabled||!player||!weapon||!generation||side>1)return false;
    AcquireSRWLockShared(&lock);
    const bool current=view.player==player&&view.item==weapon&&supplyGeneration==generation&&
        GetTickCount()-view.tick<=150;
    bool claim=false;
    if(current&&view.hand==side&&view.gunValid){
        claim=spareAvailable&&!view.held&&view.phase!=Phase::Slide&&view.phase!=Phase::Finishing&&
            ReloadBodyPocketKL2::WantsSpare(delta,!view.inserted,press,aimed,nearObject);
    }else if((!current||spareAvailable)&&ReloadBodyPocketKL2::WantsSpare(delta,true,press,aimed,nearObject)){
        // A draw/transfer invalidates the wrist solve before the next
        // simulation tick. Keep the grip for this empty gun only. Ammo is
        // debited later, after the new owner, wrist and reserve are proven.
        for(const auto& well:emptyWells)
            if(well.item==weapon&&well.generation==generation){claim=true;break;}
    }
    ReleaseSRWLockShared(&lock);
    return claim;
}
bool HandGripActive(std::uintptr_t player,unsigned side){if(!physicalEnabled)return false;AcquireSRWLockShared(&lock);const bool active=view.player==player&&view.hand==side&&GetTickCount()-view.tick<=150&&
    ((view.held&&!(view.phase==PhysicalReloadKL2::Phase::Finishing&&handCapture.released))||view.phase==PhysicalReloadKL2::Phase::Slide);ReleaseSRWLockShared(&lock);return active;}
bool FingerContactEnabled(){return physicalEnabled.load();}
bool PreferSlideGrip(std::uintptr_t player,std::uintptr_t weapon,unsigned side,const CameraPose& gunWrist,const CameraPose& handWrist){
    if(!Permission()||side>1||!ValidatePose(gunWrist,.05f)||!ValidatePose(handWrist,.05f))return false;
    AcquireSRWLockShared(&lock);const auto v=view;const auto parts=partContacts;const auto rig=viewRig,rest=viewRest;const auto reference=viewItemReference;const auto manualOwnership=viewManualOwnership;ReleaseSRWLockShared(&lock);
    const bool solid=v.category==2&&!parts.slide;
    if(!manualOwnership||v.player!=player||v.item!=weapon||v.hand!=side||v.category<=1||v.held||!v.gunValid||
       (!solid&&(!parts.slide||parts.item!=weapon||parts.itemReference!=reference))||GetTickCount()-v.tick>150||v.scene!=NativeWeaponKL2::RecoilSceneGeneration()||
       v.phase==PhysicalReloadKL2::Phase::Finishing||v.phase==PhysicalReloadKL2::Phase::Seated||!O::HeldBy(image,player,weapon,1,Read,*nativeLayout))return false;
    NativeHandsKL2::VisualFrame calibration;calibration.player=player;calibration.model=rig;calibration.rest=rest;calibration.unitsPerMetre=v.units;
    const auto point=CavityWorld(calibration,side,handWrist).position;
    if(solid){
        const bool open=v.phase==PhysicalReloadKL2::Phase::NeedsChamber;
        const auto local=NativeWeaponKL2Math::ToLocal(v.weaponWrist,v.slide);
        const auto centre=NativeWeaponKL2Math::ToWorld(gunWrist,local).position;
        return ReloadSlideCaptureKL2::Contains(point,v.units,2,open,centre,centre,open?.078f:.057f,{},{},false);
    }
    const auto a=Add(gunWrist.position,NativeWeaponKL2Math::Transform(gunWrist.basis,parts.slideA));
    const auto b=Add(gunWrist.position,NativeWeaponKL2Math::Transform(gunWrist.basis,parts.slideB));
    return ReloadSlideCaptureKL2::Contains(point,v.units,v.category,v.phase==PhysicalReloadKL2::Phase::NeedsChamber,
        a,b,parts.slideRadius,NativeWeaponKL2Math::ToWorld(gunWrist,parts.slideBoxLocal),parts.slideHalf,true,SlideClearance(parts));
}
void SetFingerContact(std::uintptr_t player,std::uintptr_t rig,std::uintptr_t rest,unsigned side,const CameraPose& local,float units){
    if(!physicalEnabled||!player||!rig||!rest||side>1||!std::isfinite(units)||units<1||units>1000||!ValidatePose(local,.05f))return;
    const auto position=Scale(local.position,1.f/units);const auto length=Dot(position,position);if(length<.02f*.02f||length>.25f*.25f)return;
    AcquireSRWLockExclusive(&lock);if(fingerAnchors.player!=player||fingerAnchors.rig!=rig||fingerAnchors.rest!=rest){fingerAnchors={};fingerAnchors.player=player;fingerAnchors.rig=rig;fingerAnchors.rest=rest;}
    fingerAnchors.metres[side]=local;fingerAnchors.metres[side].position=position;fingerAnchors.valid[side]=true;ReleaseSRWLockExclusive(&lock);++fingerMeasured;
}
bool HandGripGeometry(std::uintptr_t player,unsigned side,const CameraPose& gunWrist,const CameraPose& handWrist,CameraPose& shape,Vec3& half,bool& slide){
    if(!Permission()||side>1||!ValidatePose(gunWrist,.05f)||!ValidatePose(handWrist,.05f))return false;
    AcquireSRWLockShared(&lock);const auto v=view;const auto parts=partContacts;const auto rig=viewRig,rest=viewRest;ReleaseSRWLockShared(&lock);
    if(v.player!=player||v.hand!=side||!v.gunValid||GetTickCount()-v.tick>150||parts.item!=v.item||!O::HeldBy(image,player,v.item,1,Read,*nativeLayout))return false;
    slide=v.phase==PhysicalReloadKL2::Phase::Slide;
    if(v.category==1&&v.held){slide=true;shape=handWrist;half={.01f*v.units,.01f*v.units,.01f*v.units};return true;}
    if(slide&&parts.slide){shape=NativeWeaponKL2Math::ToWorld(gunWrist,parts.slideBoxLocal);half=parts.slideHalf;
        const auto barrel=NativeWeaponKL2Math::Transform(gunWrist.basis,NativeWeaponKL2Math::Inverse(v.weaponWrist.basis,v.gun.basis.forward));shape.position=Subtract(shape.position,Scale(barrel,v.slideTravel*v.units));
    }else if(v.held&&parts.receiver){half=parts.magHalf;
        if(v.phase==PhysicalReloadKL2::Phase::Seated||v.phase==PhysicalReloadKL2::Phase::Finishing){shape=NativeWeaponKL2Math::ToWorld(gunWrist,NativeWeaponKL2Math::ToLocal(v.weaponWrist,v.magazine));shape.position=Subtract(shape.position,Scale(shape.basis.forward,parts.feedLength*v.units));}
        else{NativeHandsKL2::VisualFrame calibration;calibration.player=player;calibration.model=rig;calibration.rest=rest;calibration.unitsPerMetre=v.units;shape=MagazineGrip(calibration,side,handWrist,parts);}
    }else return false;
    return ValidatePose(shape,.05f)&&Finite(half)&&half.x>0&&half.y>0&&half.z>0;
}
PickupFeedback SnapshotPickupFeedback(){
    if(!Permission())return {};AcquireSRWLockShared(&lock);const auto feedback=pickupFeedback;const auto scene=pickupFeedbackScene;const auto item=view.item;ReleaseSRWLockShared(&lock);
    if(!feedback.player||GetTickCount()-feedback.tick>150||scene!=NativeWeaponKL2::RecoilSceneGeneration()||!O::HeldBy(image,feedback.player,item,1,Read,*nativeLayout))return {};return feedback;
}
bool ReloadHandTarget(std::uintptr_t player,unsigned side,const CameraPose& gunWrist,CameraPose& wrist){
    if(!Permission()||side>1||!ValidatePose(gunWrist,.05f)||!ValidatePose(wrist,.05f))return false;
    AcquireSRWLockShared(&lock);const auto capture=handCapture;const auto v=view;ReleaseSRWLockShared(&lock);
    const auto phase=v.phase==PhysicalReloadKL2::Phase::Seated?PhysicalReloadKL2::Phase::Finishing:v.phase;
    const auto now=GetTickCount();if(capture.player!=player||capture.item!=v.item||capture.hand!=side||capture.phase!=phase||capture.reference!=v.reference||now-capture.tick>150||!O::HeldBy(image,player,v.item,1,Read,*nativeLayout))return false;
    if(phase==PhysicalReloadKL2::Phase::Slide)return true;
    if(v.category==1&&phase==PhysicalReloadKL2::Phase::Finishing)return !capture.released;
    if(phase!=PhysicalReloadKL2::Phase::Finishing)return false;
    // Keep the whole grasp in one magazine-relative frame while the guide
    // aligns it. On release the wrist leaves from that pose while the
    // detached magazine completes its remaining travel independently.
    const auto local=capture.released?capture.releaseStartLocal:NativeWeaponKL2Math::ToLocal(v.weaponWrist,v.magazine);
    const auto magazine=NativeWeaponKL2Math::ToWorld(gunWrist,local);
    auto target=NativeWeaponKL2Math::ToWorld(magazine,capture.feedToWrist);
    if(v.category>=2){
        // A side approach to a long magazine can turn its guide through a
        // large angle. Keep the physical palm pointing where the player holds
        // it while its measured grip centre follows the guided part.
        const auto centre=Subtract(magazine.position,Scale(magazine.basis.forward,capture.feedLength));
        target.basis=wrist.basis;
        target.position=Subtract(centre,NativeWeaponKL2Math::Transform(wrist.basis,capture.gripInWrist));
    }
    const float weight=capture.released?1.f-Smooth(float(now-capture.releaseTick)/45.f):1.f;
    return weight>0&&NativeWeaponKL2Math::BlendGrip(wrist,target,weight,wrist);
}
bool HasDetachedMagazines(){return physicalEnabled&&hasEmpty;}
bool HideDetachedMagazine(std::uintptr_t entry,std::uintptr_t extra,CameraPose& out,PartReader read){
    if(!HasDetachedMagazines()||!entry||!extra)return false;
    // Both draw paths can rebuild a rigid entry on detach. The geometry
    // hierarchy and the generation of its owning item survive that change.
    const auto version=emptyVersion.load(std::memory_order_acquire);
    thread_local unsigned seen=0,count=0;
    thread_local EmptyWell pending[64];
    if(seen!=version){
        AcquireSRWLockShared(&lock);count=0;
        for(const auto& w:emptyWells)if(w.item)pending[count++]=w;
        seen=version;ReleaseSRWLockShared(&lock);
    }
    if(!count)return false;
    std::uint32_t geometry=0;
    if(!O::Read(entry+0x198,geometry,read))return false;
    auto ancestor=geometry;
    for(unsigned depth=0;ancestor&&depth<8;++depth){
        for(unsigned i=0;i<count;++i){
            const auto& w=pending[i];
            if(ancestor!=w.root)continue;
            std::uint32_t model=0,ref=0;
            ReloadPartsKL2::Part part;
            if(!O::Read(w.item+0xc4,model,read)||model!=w.model||
               !NativeDualKL2Ownership::Reference(image,w.item,w.root,read,ref,nullptr,nativeLayout->collision.referenceManager)||
               ref!=w.generation||!ReloadPartsKL2::Inspect(image,entry,extra,geometry,read,part)||
               part.kind!=ReloadPartsKL2::Kind::Magazine)return false;
            out={};out.basis.forward=out.basis.up=out.basis.right={};++hidden;return true;
        }
        std::uint32_t parent=0;
        if(!O::Read(ancestor+0x50,parent,read)||parent==ancestor)break;
        ancestor=parent;
    }
    return false;
}
static void PrepareBolt(std::uintptr_t primitive,float travel){
    std::uint32_t magic=0,id=0,list=0,control=0,count=0,vertices=0;
    if(!Value(primitive,magic)||magic!=0x80089||!Value(primitive+0x28,id)||
       !ReloadPartsKL2::Handle(image,id,Read,list)||!Value(list,id)||
       !ReloadPartsKL2::Handle(image,id,Read,control)||!Value(control,count)||
       !SmgBoltKL2::Triangles(count)||!Value(control+4,id)||
       !ReloadPartsKL2::Handle(image,id,Read,vertices))return;
    unsigned char data[1847*40];
    if(Read(vertices,data,count*40))SmgBoltKL2::Prepare(data,count,travel);
}
// A secondary revolver has no primary reload binding. Recognize the
// original frame/cylinder pair before allowing its own manual release.
bool OtherCylinder(const PhysicalReloadKL2::Visual& v,std::uintptr_t entry,std::uintptr_t extra,
                   std::uintptr_t geometry,const CameraPose& rendered,CameraPose& output){
    namespace G=ReloadContactGeometryKL2;
    using Kind=ReloadPartsKL2::Kind;
    const auto item=v.otherCylinder;
    std::uint32_t ref=0,root=0,model=0,handle=0;
    ReloadPartsKL2::Part part;
    if(!item||!O::HeldBy(image,v.player,item,0,Read,*nativeLayout)||!Value(item+4,root)||
       !Value(item+0x54,ref)||ref!=v.otherReference||!Value(item+0xc4,model)||model!=v.otherModel||
       !NativeDualKL2Ownership::Reference(image,item,root,Read,handle)||handle!=v.otherGeneration||
       !ReloadPartsKL2::Inspect(image,entry,extra,geometry,Read,part)||!part.contactValid||!part.bindValid)return false;
    const ReloadMagwellProfilesKL2::Signature sig{part.centre,part.half,part.bindPose};
    if(part.kind==Kind::Frame||part.kind==Kind::Cylinder){
        AcquireSRWLockExclusive(&lock);
        auto* profile=CylinderMotion(v.player,model,true);
        if(!profile->motion.ready&&!profile->motion.collecting){
            if(part.kind==Kind::Frame)profile->frame=sig;else profile->cylinder=sig;
            for(unsigned i=0;i<storedCylinderCount;++i)
                if(ReloadCylinderCacheKL2::Matches(storedCylinders[i],profile->frame,profile->cylinder,v.units)&&
                   ReloadCylinderCacheKL2::Restore(storedCylinders[i],profile->motion)){
                    profile->units=v.units;profile->signature=true;break;
                }
        }
        ReleaseSRWLockExclusive(&lock);
    }
    if(part.kind==Kind::Cartridge&&v.otherOpen){
        output=rendered;output.basis.forward=output.basis.up=output.basis.right={};return true;
    }
    if(v.otherWeight<=0||(part.kind!=Kind::Cylinder&&part.kind!=Kind::Slide&&part.kind!=Kind::Cartridge))return false;
    CameraPose posed,opened;G::Bounds bounds;
    if(!G::BoneWorld(rendered,part.bindPose,posed)||!G::BuildBounds(posed,part.centre,part.half,bounds))return false;
    AcquireSRWLockShared(&lock);
    const auto* profile=CylinderMotion(v.player,model);
    const bool have=profile&&profile->motion.OpenWorld(part.bone,bounds.world,opened);
    ReleaseSRWLockShared(&lock);
    if(!have)return false;
    output=BlendPose(rendered,NativeWeaponKL2Math::ToWorld(opened,NativeWeaponKL2Math::ToLocal(bounds.world,rendered)),v.otherWeight);
    return true;
}
bool RemapRigidPart(std::uintptr_t entry,std::uintptr_t extra,const CameraPose& rendered,CameraPose& output,bool captureContact,std::uintptr_t actualState){
    SmgBoltKL2::next.vertices=0;
    ++partAttempts;if(!physicalEnabled||!Permission()){++partUnbound;return false;}auto v=MagazineVisual(actualState);if(!v.item||GetTickCount()-v.tick>150){++partUnbound;return false;}
    std::uint32_t geometry=0,root=0;O::Held held;held.player=v.player;held.weapon[1]=v.item;held.weapon[0]=v.otherCylinder;std::uintptr_t weapon=0;unsigned side=2;
    std::uint32_t itemReference=0;
    if(!Value(entry+0x198,geometry)||!O::MeshOwner(image,held,geometry,Read,weapon,side)){++partUnowned;return false;}
    if(side==0&&weapon&&weapon==v.otherCylinder)return OtherCylinder(v,entry,extra,geometry,rendered,output);
    if(!v.gunValid||weapon!=v.item||side!=1||!O::HeldBy(image,v.player,v.item,1,Read,*nativeLayout)||!Value(v.item+4,root)||!Value(v.item+0x54,itemReference)||!itemReference){++partUnowned;return false;}
    ReloadPartsKL2::Part part;ReloadPartsKL2::Trace trace;
    // A child mesh can use another resource than the item's attachment root.
    // Ownership is proved through the root, bone definitions through the mesh.
    const bool match=ReloadPartsKL2::Inspect(image,entry,extra,geometry,Read,part,&trace);CapturePartProbe(entry,geometry,root,v.item,match,trace);
    if(!match){++partUnknown;return false;}++partMatched;
    TraceWeaponGeometry(v.item,itemReference,part,trace);
    // MeshFromEntry used this exact draw generation to produce rendered.
    // A published eye/shadow snapshot may describe another solved wrist.
    NativeHandsKL2::VisualFrame hands;const bool haveHands=(captureContact?NativeHandsKL2::SnapshotDrawVisual(hands):(actualState&&NativeHandsKL2::SnapshotShadowVisual(actualState,hands)))&&hands.player==v.player&&hands.weaponHand<2&&hands.recenterAck==v.reference;
    const auto wrist=haveHands?hands.finalWrist[hands.weaponHand]:v.weaponWrist;
    namespace G=ReloadContactGeometryKL2;
    CameraPose posedBone;const bool boneKnown=part.bindValid&&G::BoneWorld(rendered,part.bindPose,posedBone);
    if(part.kind==ReloadPartsKL2::Kind::Frame){G::Bounds bounds;
        namespace H=ChargingHandleKL2;
        const auto key=H::Identity(weapon,itemReference);
        H::Part* tab=nullptr;
        if((v.category==17||v.category==3)&&boneKnown&&part.contactValid){
            AcquireSRWLockShared(&lock);
            if(partContacts.item==weapon&&partContacts.itemReference==itemReference&&partContacts.handle&&
               partContacts.handle->category==v.category&&
               ReloadMagwellProfilesKL2::Same(partContacts.frameSignature,{part.centre,part.half,part.bindPose}))
                tab=partContacts.handle;
            ReleaseSRWLockShared(&lock);
            if(tab)tab->Arm(key,v.slideTravel,captureContact);
        }
        if(v.category==2&&v.slideTravel>.0001f)PrepareBolt(trace.primitive,v.slideTravel);
        if(captureContact&&haveHands&&boneKnown&&part.contactValid&&G::BuildBounds(posedBone,part.centre,part.half,bounds)){
            AcquireSRWLockExclusive(&lock);if(partContacts.item!=v.item||partContacts.itemReference!=itemReference)partContacts={};
            partContacts.item=v.item;partContacts.itemReference=itemReference;
            partContacts.frame=true;partContacts.frameLocal=NativeWeaponKL2Math::ToLocal(wrist,bounds.world);partContacts.frameHalf=bounds.half;
            partContacts.frameSignature={part.centre,part.half,part.bindPose};
            if(tab&&tab==partContacts.handle&&tab->visible.load(std::memory_order_acquire)==key){
                // The contact and the visible part share the same model-space
                // point. Never derive it from the broad frame bounding box.
                const auto gun=NativeWeaponKL2Math::ToWorld(wrist,NativeWeaponKL2Math::ToLocal(v.weaponWrist,v.gun));
                auto local=[&](H::Point p){
                    auto pose=gun;
                    pose.position=Add(rendered.position,NativeWeaponKL2Math::Transform(rendered.basis,{p.x,p.y,p.z}));
                    return NativeWeaponKL2Math::ToLocal(wrist,pose);
                };
                const auto grip=local(tab->centre);
                if(ValidatePose(grip,.05f)&&Dot(grip.position,grip.position)<.45f*.45f*v.units*v.units){
                    partContacts.slideBoxLocal=partContacts.slideLocal=grip;
                    partContacts.portLocal=local(tab->port);
                    const auto half=tab->halfMetres;
                    partContacts.slideHalf=Scale(Vec3{half.x,half.y,half.z},v.units);
                    const auto wing=Scale(grip.basis.right,tab->gripSpan*v.units);
                    partContacts.slideA=Subtract(grip.position,wing);
                    partContacts.slideB=Add(grip.position,wing);
                    partContacts.slideRadius=.045f;
                    partContacts.slide=true;
                }
            }
            if(v.category==2&&!partContacts.slide){
                if(partContacts.anchorResource!=trace.resource){
                    partContacts.anchorResource=trace.resource;
                    partContacts.anchorValid=ReloadPartsKL2::SlideAnchor(trace,Read,partContacts.anchorBind);
                }
                CameraPose anchor;
                if(partContacts.anchorValid&&G::BoneWorld(rendered,partContacts.anchorBind,anchor)){
                    const auto local=NativeWeaponKL2Math::ToLocal(wrist,anchor);
                    if(Dot(local.position,local.position)<.45f*.45f*v.units*v.units)partContacts.anchorLocal=local;
                    else partContacts.anchorValid=false;
                }
            }
            ReleaseSRWLockExclusive(&lock);
        }return false;
    }
    NativePartContacts parts;AcquireSRWLockShared(&lock);parts=partContacts;const bool nativeLoading=observation.action&&observation.item==v.item&&observation.itemReference==itemReference;ReleaseSRWLockShared(&lock);
    if(parts.item!=v.item||parts.itemReference!=itemReference)parts={};
    if(v.category==1){
        LateHands(v,actualState);
        const auto gun=NativeWeaponKL2Math::ToWorld(wrist,NativeWeaponKL2Math::ToLocal(v.weaponWrist,v.gun));
        std::uint32_t model=0;if(!Value(v.item+0xC4,model))return false;
        const bool moving=part.kind==ReloadPartsKL2::Kind::Cylinder||part.kind==ReloadPartsKL2::Kind::Cartridge||part.kind==ReloadPartsKL2::Kind::Slide;
        if(!moving||!boneKnown||!part.contactValid)return false;
        G::Bounds bounds;if(!G::BuildBounds(posedBone,part.centre,part.half,bounds))return false;
        if(!parts.frame)return false;
        const auto receiverFrame=NativeWeaponKL2Math::ToWorld(wrist,parts.frameLocal);
        const auto local=NativeWeaponKL2Math::ToLocal(receiverFrame,bounds.world);
        CameraPose authored;bool haveAuthored=false,ready=false;float opening=0;
        AcquireSRWLockExclusive(&lock);auto* profile=CylinderMotion(v.player,model,true);
        if(part.kind==ReloadPartsKL2::Kind::Cylinder){const ReloadMagwellProfilesKL2::Signature signature{part.centre,part.half,part.bindPose};
            if(profile->signature&&(!ReloadMagwellProfilesKL2::Same(profile->frame,parts.frameSignature)||!ReloadMagwellProfilesKL2::Same(profile->cylinder,signature)||profile->units!=v.units))profile->motion={};
            profile->frame=parts.frameSignature;profile->cylinder=signature;profile->units=v.units;profile->signature=true;
            if(!profile->motion.ready&&!profile->motion.collecting)for(unsigned i=0;i<storedCylinderCount;++i)
                if(ReloadCylinderCacheKL2::Matches(storedCylinders[i],profile->frame,profile->cylinder,v.units)&&ReloadCylinderCacheKL2::Restore(storedCylinders[i],profile->motion)){
                    WeaponTraceRow row;row.event=WeaponTraceEvent::CylinderMotion;row.tick=GetTickCount();row.item=v.item;row.reference=itemReference;row.model=model;row.flags=3u;row.count=int(profile->motion.samples);PushWeaponTrace(row);break;}
        }
        if(captureContact&&haveHands)profile->motion.Sample(part.bone,part.kind==ReloadPartsKL2::Kind::Cylinder,local,
            local.position,v.units,GetTickCount());
        ready=profile->motion.ready;haveAuthored=profile->motion.OpenWorld(part.bone,bounds.world,authored);
        opening=v.cylinderWeight;
        ReleaseSRWLockExclusive(&lock);
        // The first ordinary reload supplies the game's real closed/open
        // poses. During it the original animation owns all rendering.
        if(nativeLoading)return false;
        if(part.kind==ReloadPartsKL2::Kind::Cylinder&&captureContact&&haveHands){
            const float length=G::Extent(bounds,gun.basis.forward);CameraPose tip=gun;
            tip.position=Add(bounds.world.position,Scale(gun.basis.forward,length));
            CameraPose seatedLocal;const auto tipLocal=NativeWeaponKL2Math::ToLocal(receiverFrame,tip);
            AcquireSRWLockExclusive(&lock);profile=CylinderMotion(v.player,model);
            const bool candidate=profile&&profile->motion.Open(part.bone,tipLocal,seatedLocal);
            const auto displacement=Scale(Subtract(seatedLocal.position,tipLocal.position),1.f/v.units);
            const bool anchor=candidate&&Dot(displacement,displacement)<=.12f*.12f;
            if(partContacts.item!=v.item||partContacts.itemReference!=itemReference)partContacts={};
            partContacts.item=v.item;partContacts.itemReference=itemReference;partContacts.cylinder=true;
            if(anchor&&length>.005f*v.units&&length<.12f*v.units){
                auto seated=NativeWeaponKL2Math::ToWorld(receiverFrame,seatedLocal);auto mouth=seated;
                mouth.position=Subtract(mouth.position,Scale(mouth.basis.forward,.015f*v.units));
                partContacts.receiver=true;partContacts.receiverLocal=NativeWeaponKL2Math::ToLocal(wrist,mouth);partContacts.seatedLocal=NativeWeaponKL2Math::ToLocal(wrist,seated);
                partContacts.cylinderTipLocal=NativeWeaponKL2Math::ToLocal(wrist,tip);partContacts.feedLength=length/v.units;
                partContacts.magHalf={G::Extent(bounds,gun.basis.right),G::Extent(bounds,gun.basis.up),length};
                if(!parts.receiver){WeaponTraceRow row;row.event=WeaponTraceEvent::Magwell;row.tick=GetTickCount();row.item=v.item;row.reference=itemReference;row.scene=v.scene;
                    std::strncpy(row.name,"native_cylinder_anchor",sizeof(row.name)-1);row.receiver=Scale(NativeWeaponKL2Math::ToLocal(gun,mouth).position,1.f/v.units);
                    row.slide=Scale(NativeWeaponKL2Math::ToLocal(gun,tip).position,1.f/v.units);row.travel=std::sqrt(Dot(displacement,displacement));PushWeaponTrace(row);}
            }ReleaseSRWLockExclusive(&lock);
        }else if(part.kind==ReloadPartsKL2::Kind::Cartridge&&captureContact&&haveHands){
            AcquireSRWLockExclusive(&lock);if(partContacts.item!=v.item||partContacts.itemReference!=itemReference)partContacts={};
            partContacts.item=v.item;partContacts.itemReference=itemReference;partContacts.cartridges=true;ReleaseSRWLockExclusive(&lock);
        }
        if(!ready)return false;
        AcquireSRWLockShared(&lock);parts=partContacts;ReleaseSRWLockShared(&lock);
        if(part.kind==ReloadPartsKL2::Kind::Cartridge&&!v.inserted){
            const char* ordinal=std::strrchr(trace.name,'_');
            const unsigned round=ordinal&&ordinal[1]>='0'&&ordinal[1]<='9'?unsigned(std::strtoul(ordinal+1,nullptr,10)):0;
            if(v.held&&(!round||round<=unsigned(std::max(0,v.magazineRounds)))){
                const auto source=NativeWeaponKL2Math::ToWorld(wrist,parts.cylinderTipLocal);
                output=NativeWeaponKL2Math::ToWorld(v.magazine,NativeWeaponKL2Math::ToLocal(source,rendered));
            }else{output=rendered;output.basis.forward=output.basis.up=output.basis.right={0,0,0};}return true;
        }
        if(haveAuthored&&opening>0){const auto& opened=authored;
            output=BlendPose(rendered,NativeWeaponKL2Math::ToWorld(opened,NativeWeaponKL2Math::ToLocal(bounds.world,rendered)),opening);return true;}
        return false;
    }
    G::Bounds frame;const bool haveFrame=parts.item==v.item&&parts.itemReference==itemReference&&parts.frame;
    if(haveFrame){frame.world=NativeWeaponKL2Math::ToWorld(wrist,parts.frameLocal);frame.half=parts.frameHalf;}
    G::MagazineContact magazine;G::SlideContact slide;
    const auto gun=NativeWeaponKL2Math::ToWorld(wrist,NativeWeaponKL2Math::ToLocal(v.weaponWrist,v.gun));
    CameraPose measuredMouth;bool meshMouth=parts.meshMouth;unsigned measuredFeedAxis=parts.meshFeedAxis;
    if(meshMouth)measuredMouth=NativeWeaponKL2Math::ToWorld(wrist,parts.meshMouthLocal);
    bool magazineKnown=part.kind==ReloadPartsKL2::Kind::Magazine&&boneKnown&&part.contactValid&&G::Magazine(posedBone,part.centre,part.half,v.units,magazine,haveFrame?&frame:nullptr,v.category,meshMouth?&measuredMouth:nullptr,measuredFeedAxis);
    if(magazineKnown&&captureContact&&haveHands&&!nativeLoading&&v.category!=0&&!meshMouth&&parts.frame){
        const char* profileName=nullptr;const bool haveMouth=ReloadMagwellProfilesKL2::Mouth(parts.frameSignature,{part.centre,part.half,part.bindPose},posedBone,measuredMouth,&profileName,&measuredFeedAxis);
        if(haveMouth){
            if(G::Magazine(posedBone,part.centre,part.half,v.units,magazine,haveFrame?&frame:nullptr,v.category,&measuredMouth,measuredFeedAxis)&&magazine.meshMouth){
                meshMouth=true;AcquireSRWLockExclusive(&lock);if(partContacts.item==v.item&&partContacts.itemReference==itemReference){partContacts.meshMouth=true;partContacts.meshFeedAxis=measuredFeedAxis;partContacts.meshMouthLocal=NativeWeaponKL2Math::ToLocal(wrist,measuredMouth);}ReleaseSRWLockExclusive(&lock);
                WeaponTraceRow row;row.event=WeaponTraceEvent::Magwell;row.tick=GetTickCount();row.item=v.item;row.reference=itemReference;row.scene=v.scene;row.resource=trace.resourceId;
                if(profileName)std::strncpy(row.name,profileName,sizeof(row.name)-1);
                row.receiver=Scale(NativeWeaponKL2Math::ToLocal(gun,magazine.mouth).position,1.f/v.units);row.slide=Scale(NativeWeaponKL2Math::ToLocal(gun,magazine.seatedTip).position,1.f/v.units);row.travel=magazine.seatTravel/v.units;PushWeaponTrace(row);
            }}
    }
    const bool police=v.category==6&&part.kind==ReloadPartsKL2::Kind::Slide&&boneKnown&&part.contactValid&&
        ReloadMagwellProfilesKL2::PoliceHawkSlide({part.centre,part.half,part.bindPose});
    const auto inset=police?ReloadMagwellProfilesKL2::PoliceHawkInset(posedBone.basis,v.units):Vec3{};
    if(police)posedBone.position=Add(posedBone.position,inset);
    const bool slideKnown=part.kind==ReloadPartsKL2::Kind::Slide&&boneKnown&&part.contactValid&&G::Slide(posedBone,part.centre,part.half,v.units,slide,v.category,&gun);
    if(captureContact&&haveHands&&(magazineKnown||slideKnown)){
        const auto point=magazineKnown?magazine.mouth:slide.top;const auto distance=Scale(Subtract(point.position,wrist.position),1.f/v.units);
        if(Dot(distance,distance)<.6f*.6f){AcquireSRWLockExclusive(&lock);if(partContacts.item!=v.item||partContacts.itemReference!=itemReference)partContacts={};partContacts.item=v.item;partContacts.itemReference=itemReference;
            if(magazineKnown){partContacts.receiverLocal=NativeWeaponKL2Math::ToLocal(wrist,magazine.mouth);partContacts.seatedLocal=NativeWeaponKL2Math::ToLocal(wrist,magazine.seatedTip);partContacts.receiver=true;partContacts.feedLength=magazine.feedLength/v.units;partContacts.magHalf=magazine.gripHalf;}
            if(magazineKnown&&(v.category==3||v.category==17)&&parts.frame){
                const ReloadMagwellProfilesKL2::Signature clip{part.centre,part.half,part.bindPose};
                ChargingHandleKL2::Part* handle=nullptr;
                if(v.category==17&&ReloadMagwellProfilesKL2::Bullpup(parts.frameSignature,clip))handle=&BullpupBoltKL2::handle;
                if(v.category==3&&ReloadMagwellProfilesKL2::Type88(parts.frameSignature,clip))handle=&Type88BoltKL2::handle;
                if(partContacts.handle&&handle!=partContacts.handle)partContacts.slide=false;
                partContacts.handle=handle;
                partContacts.magazineOnly=handle!=nullptr;
            }
            if(slideKnown){partContacts.policeSlide=police;partContacts.slideBoxLocal=NativeWeaponKL2Math::ToLocal(wrist,slide.box.world);partContacts.slideHalf=slide.box.half;
                partContacts.slideLocal=NativeWeaponKL2Math::ToLocal(wrist,slide.top);partContacts.slideA=NativeWeaponKL2Math::Inverse(wrist.basis,Subtract(slide.a,wrist.position));partContacts.slideB=NativeWeaponKL2Math::Inverse(wrist.basis,Subtract(slide.b,wrist.position));partContacts.slideRadius=slide.radius/v.units;partContacts.slide=true;}
            ReleaseSRWLockExclusive(&lock);}
    }
    if(magazineKnown&&nativeRenderReady){
        std::uint32_t model=0;if(!Value(v.item+0xC4,model))return false;
        clipPacket={extra,v.player,v.item,model,rendered,magazine.seatedTip,GetTickCount()};
        if(!Value(v.item+0x54,clipPacket.reference))return false;clipPacket.root=root;
        RememberClipPacket(clipPacket);
        CameraPose poses[26];const auto count=ClipCopies(clipPacket,v,poses);if(count)output=poses[0];else{output=rendered;output.basis.forward=output.basis.up=output.basis.right={0,0,0};}
        ++hidden;return true;
    }
    if(part.kind==ReloadPartsKL2::Kind::Magazine&&!v.inserted){output=rendered;output.basis.forward=output.basis.up=output.basis.right={0,0,0};++hidden;return true;}
    if(part.kind==ReloadPartsKL2::Kind::Slide&&(v.slideTravel>0||police)){
        output=rendered;
        const auto barrel=NativeWeaponKL2Math::Transform(wrist.basis,NativeWeaponKL2Math::Inverse(v.weaponWrist.basis,v.gun.basis.forward));
        const auto travel=ReloadMagwellProfilesKL2::SlideDistance(v.slideTravel,police);
        output.position=Subtract(Add(output.position,inset),Scale(barrel,travel*v.units));
        ++moved;return true;
    }
    return false;
}
bool ManualEjectAvailable(std::uintptr_t player,std::uintptr_t item,std::uint32_t generation){
    if(!physicalEnabled||!player||!item||!generation)return false;
    AcquireSRWLockShared(&lock);
    const bool ready=viewManualOwnership&&view.player==player&&view.item==item&&
        supplyGeneration==generation&&GetTickCount()-view.tick<=150;
    ReleaseSRWLockShared(&lock);
    return ready;
}
bool SuppressReloadHint(std::uintptr_t player,std::uint32_t recenterAck){
    if(!player||!Permission())return false;
    AcquireSRWLockShared(&lock);
    const bool suppress=view.active&&view.player==player&&view.reference==recenterAck&&
        GetTickCount()-view.tick<=150&&PhysicalReloadKL2::SuppressStockPrompt(view.phase);
    ReleaseSRWLockShared(&lock);
    return suppress;
}
PhysicalReloadKL2::Visual PhysicalVisual(){
    if(!Permission())return {};AcquireSRWLockShared(&lock);auto out=view;ReleaseSRWLockShared(&lock);if(GetTickCount()-out.tick>150)return {};
    LateHands(out);
    return out;
}
void ArmApplied(){++armApplied;}
Stats Snapshot(){SaveCylinderCache();Stats out;out.installed=installed;out.started=started;out.updated=updated;out.finished=finished;out.armApplied=armApplied;out.physicalEnabled=physicalEnabled;out.physicalConfigured=physicalConfigured;out.physicalProfile=manualProfile;out.physicalSimulation=NativeDualKL2::SimulationAvailable();out.physicalAvailable=physicalAvailable;out.physicalStarted=ejected;out.physicalWaiting=waiting;out.physicalInserted=inserted;out.physicalRejected=rejected;out.physicalReject=rejectReason;out.physicalCategory=lastCategory;out.nativeSuppressed=suppressed;out.manualRacks=racked;out.magazinePartsHidden=hidden;out.slidePartsMoved=moved;out.groundContacts=contacts;out.soundsPlayed=sounds;AcquireSRWLockShared(&lock);out.physicalPoseBound=view.gunValid;out.physicalPhase=unsigned(view.phase);out.physicalActive=view.item&&view.phase!=PhysicalReloadKL2::Phase::Ready;const auto copy=observation;ReleaseSRWLockShared(&lock);out.active=Active(copy.player);return out;}
const char* PhysicalRejectName(unsigned reason){constexpr const char* names[]={"none","scene_unavailable","other_hand_occupied","weapon_template","unsupported_loader","ammo_profile","waiting_hands","waiting_socket","item_changed","ammo_transaction","native_loader_geometry"};return reason<std::size(names)?names[reason]:"unknown";}
}
