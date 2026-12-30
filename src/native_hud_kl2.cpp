#include "profile_timing.hpp"
#include "render_dispatch_kl2.hpp"
#include "render_counters_kl2.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "render_read_kl2.hpp"
#include <d3d9.h>
#include "MinHook.h"
#include "native_hud_kl2.hpp"
#include "native_hud_kl2_math.hpp"
#include "native_hud_kl2_shadow.hpp"
#include "native_renderer_kl2_profile.hpp"
#include "native_hit_marker_kl2_profile.hpp"
#include "native_world_markers_kl2.hpp"
#include "native_gameplay_hud_kl2.hpp"
#include "native_legacy_hud_kl2.hpp"
#include "native_caption_kl2.hpp"
#include "native_recovery_kl2.hpp"
#include "native_tutorial_kl2.hpp"
#include "native_arcade_escape_kl2.hpp"
#include "vr_bridge.hpp"
#include "native_original_view.hpp"
#include <utility>
#include "native_hand_hud_kl2.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include "native_weapon_kl2.hpp"
#include "native_reload_kl2.hpp"
#include "native_locomotion_kl2.hpp"
#include "reload_pickup_notice_kl2.hpp"
#include "native_aim_kl2.hpp"
#include "native_reticle_kl2_math.hpp"
#include "native_reticle_kl2_eligibility.hpp"
#include "native_reticle_dual_kl2.hpp"
#include "native_weapon_icon_kl2_math.hpp"
#include "native_interface_kl2_math.hpp"
#include "native_hud_kl2_search_thunk.hpp"
#include "native_font_guard_kl2.hpp"
#include "native_camera_kl2.hpp"
#include "native_billboard_kl2_math.hpp"
#include "native_hud_trace_kl2.hpp"
#include "native_hud_element_settings_kl2.hpp"
#include "native_stereo_outputs_kl2.hpp"
#include "profile.hpp"
#include <atomic>
#include <array>
#include <cstring>
#include <vector>
#include <limits>
#include <cwchar>
#include <string>

namespace NativeHudKL2 {
namespace {
static_assert(sizeof(void*)==4,"KL2 native HUD is x86 only");
using Draw=bool(__thiscall*)(void*,void*);
using Indexed=HRESULT(__thiscall*)(void*,D3DPRIMITIVETYPE,INT,UINT,UINT,UINT,UINT);
Draw originalDraw=nullptr;
Indexed originalIndexed=nullptr;
using HitMarkerDraw=void(__thiscall*)(void*,void*,void*);
HitMarkerDraw originalHitMarkerDraw=nullptr;
HideHitMarkers hideHitMarkers=nullptr;
WorldMarkerScene worldMarkerScene=nullptr;
WorldMarkerScene captionScene=nullptr,captionCutscene=nullptr;
std::atomic<bool> originalMarkers{false},originalTutorials{false},originalWeaponIcon{false};
std::atomic<bool> weaponFontsInstalled{false};
bool emptyFontProfile=false;
std::atomic<std::uint64_t> coverRowsSuppressed{0},coverMessagesSuppressed{0};
std::atomic<std::uint64_t> weaponIconCaptured{0},weaponIconDrawn{0},weaponIconRejected{0};
std::atomic<bool> worldMarkerRendererReady{false},directionInstalled{false};
std::atomic<std::uint64_t> worldMarkerCaptured{0},worldMarkerDrawn{0},worldMarkerRejected{0},worldMarkerFailures{0};
std::atomic<std::uint64_t> directionCalls{0},directionSuppressed{0},directionCaptured{0};
std::atomic<unsigned> lastWorldMarkerCount{0},lastDirectionCount{0};
std::atomic<bool> gameplayHudVisible{false};
std::atomic<bool> gameplayHudHumanShield{false};
std::atomic<bool> gameplayHudInstalled{false};
std::atomic<ProvideHandFrame> handProvide{nullptr};
std::atomic<bool> handControlsEnabled{true},handInterfaceEnabled{true};
std::atomic<bool> handHudEnabled{true},nativeReticleEnabled{false},handHudReady{false};
std::atomic<std::uint64_t> ammoCaptured{0},ammoRejected{0},actionCaptured{0},handHudDrawn{0},handHudRejected{0};
std::atomic<std::uint64_t> palmPromptDrawn{0},weaponAmmoDrawn{0},actionHintDrawn{0},coverHintDrawn{0},emptyReloadDrawn{0};
std::atomic<std::uint64_t> reloadPromptSuppressed{0};
std::atomic<std::uint64_t> weaponSearchSuppressed{0};
std::atomic<std::uint64_t> reticleSuppressed{0},reticleDrawn{0},reticleRejected{0};
std::atomic<std::uint64_t> reticleBatches{0},reticleSecondaryDraws{0},reticleSecondaryFallbacks{0};
std::atomic<std::uint64_t> reticleNativeCaptured{0},reticleNativeRouted{0},reticleTargetRejected{0};
std::atomic<std::uint64_t> reticleUpdateCalls{0},reticleLocalUpdates{0},reticleDrawCalls{0},reticleLocalDraws{0};
std::atomic<std::uint64_t> reticleEligibilityCalls{0},reticleEligibilityOverrides{0},reticleEligibilityRejected{0};
NativeReticleKL2Eligibility::Snapshot reticleEligibilitySnapshot;
NativeReticleKL2Eligibility::Reason reticleEligibilityReason=NativeReticleKL2Eligibility::Reason::Inactive;
std::uint32_t reticleEligibilityTick=0,reticleResourcesBefore[4]{},reticleResourcesAfter[4]{};
std::atomic<std::uint64_t> stateBlocksCreated{0},stateBlocksReused{0},stateBlockFallbacks{0},stateBlockCaptureFailed{0};
std::atomic<std::uint64_t> gameplayHudSuppressed{0},keyboardGlyphSuppressed{0},actionDirectionSuppressed{0},vrLegendDrawn{0},vrLegendFailures{0};
HitMarkerDraw originalPlayerInfoDisplay=nullptr;
HitMarkerDraw originalWeaponDisplay=nullptr,originalUseActionDisplay=nullptr,originalCoverDisplay=nullptr,originalActionMarkerDisplay=nullptr;
HitMarkerDraw originalCrossHairDisplay=nullptr;
using CrossHairUpdate=void(__thiscall*)(void*);
using CrossHairEligible=bool(__thiscall*)(void*);
CrossHairUpdate originalCrossHairUpdate=nullptr;CrossHairEligible originalCrossHairEligible=nullptr;
struct ReticleUpdateScope {std::uintptr_t display=0,player=0;std::uint32_t scene=0;bool active=false;};
thread_local ReticleUpdateScope reticleUpdateScope;
thread_local bool weaponTextActive=false,weaponHintActive=false;
thread_local const unsigned char* vaultGuideCopy=nullptr;
bool vaultGuideProfile=false;
std::uintptr_t __fastcall PoiFontSetHook(void*,void*,const char*);
void DrawNativeVault(void* display,void* manager,void* state,std::uintptr_t player);
std::atomic<std::uintptr_t> pointDisplay{0};
using SpriteEmit=std::uintptr_t(__thiscall*)(void*,std::uint32_t,const void*,const void*,const void*,std::uint32_t,std::uint32_t,std::uint32_t);
SpriteEmit originalSpriteEmit=nullptr;
// Preserve EAX opaquely: the native caller/instance owns its result semantics.
using SpriteDraw=std::uintptr_t(__thiscall*)(void*,void*);
SpriteDraw originalSpriteDraw=nullptr,originalRainDraw=nullptr;
thread_local bool worldSpriteDraw=false;
std::atomic<bool> immediateQuadWritersQualified{false};
std::atomic<std::uint64_t> billboardLevelled{0},billboardRejected{0},worldSpritePreserved{0};
using GameplayProducer=NativeGameplayHudKL2::Producer;
struct GameplayScope {GameplayProducer producer=GameplayProducer::None;std::uintptr_t manager=0,player=0,display=0;NativeCameraMath::Vec3 markerWorld{};bool markerWorldValid=false;std::uint32_t markerVtable=0x7BDBA4;std::uintptr_t state=0;NativeCameraMath::Vec3 nativeAnchor{};bool anchorValid=false,trackerArrow=false;std::uintptr_t markerGroup=0;bool markerBase=false,inventoryIcons=false;};
thread_local GameplayScope gameplayScope;
std::atomic<bool> trackerProfile{false};
bool DrawTracker(void*,void*,void*,HitMarkerDraw);
thread_local unsigned poiNativeTextPackets=0;
bool TrackerSpriteSource(const void*,std::uintptr_t);
void TrackerFontSource(void*);
bool HideCoverHints(){NativeTutorialKL2::Options options;return weaponFontsInstalled&&NativeTutorialKL2::context&&NativeTutorialKL2::context(options)&&options.directVault;}
// Selection 0 is the original empty panel. Other entries are weapon textures.
// Slot 64 is outside the game's firearm selector.
// ActionMarker reads its map at 505E6E/5063C0. Action 28 is
// UI_KL_Communications_01#Throw (the native explosive drop).
constexpr unsigned PortablePicture=64;
std::atomic<bool> portableCached{false};
struct WristIcon {unsigned selection=UINT32_MAX;};
struct ReticlePacket {
    WristIcon wrist{};
    std::uintptr_t reticleGun=0;
    bool secondary=false;
    enum class Role {Reticle,Weapon,WeaponText,HiddenWeapon,WeaponHint,PoiTitle,WorldMarker,Pickup,PickupPart,Direction,TrackerArrow,StaticPanel,Loot,Vault};Role role=Role::Reticle;
    std::uintptr_t entry=0,player=0,display=0;std::uint32_t slot=2,scene=0,tick=0,stamp=0,caller=0;std::uint64_t serial=0;
    std::uint32_t material[5]{},geometry=0,header[3]{};
    NativeCameraMath::Vec3 world{},nativeAnchor{};bool anchorValid=false;std::uint32_t markerVtable=0x7BDBA4;
    std::array<std::uint64_t,2> payloadDigest{};
    std::uintptr_t markerGroup=0;bool markerBase=false;float lootRemoved=0;
};
std::atomic<std::uint64_t> ammoPacketsCaptured{0},worldPacketsCaptured{0},compactPacketsCaptured{0};
SRWLOCK reticlePacketLock=SRWLOCK_INIT;
// Two native queue slots may overlap while both eyes' UI is submitted.
std::array<ReticlePacket,512> reticlePackets;std::uint64_t packetSerial=0;
struct ReticleDrawScope {bool active=false;std::uintptr_t player=0;std::uint32_t scene=0;ReticlePacket::Role role=ReticlePacket::Role::Reticle;std::uintptr_t display=0;NativeCameraMath::Vec3 world{},nativeAnchor{};bool anchorValid=false;std::uint32_t markerVtable=0;std::uintptr_t markerGroup=0;bool markerBase=false;float lootRemoved=0;std::uint32_t material=0;
    enum class ShadowVeto { None, HiddenWeapon, HiddenElement, ReticleDisabled };
    ShadowVeto shadowVeto=ShadowVeto::None;
    WristIcon wrist{};
    std::uintptr_t reticleGun=0;
    bool secondary=false;
};
thread_local ReticleDrawScope reticleDrawScope;
namespace HudElements=NativeHudElementsKL2;
namespace HudSettings=NativeHudElementSettingsKL2;
HudElements::Item Element(ReticlePacket::Role role,std::uint32_t vt){
    using R=ReticlePacket::Role;using I=HudElements::Item;
    switch(role){case R::Weapon:case R::WeaponText:case R::HiddenWeapon:return I::Weapon;
    case R::Pickup:case R::PickupPart:return I::Pickup;case R::PoiTitle:return I::Poi;
    case R::WeaponHint:return I::WeaponHint;case R::Vault:return I::Vault;case R::Reticle:return I::Reticle;
    case R::Loot:return I::Loot;case R::Direction:return I::Compass;case R::TrackerArrow:return I::Goal;
    case R::WorldMarker:{const auto item=HudElements::Native(vt);return vt==0x7BDF6C?I::Partner:item==I::Count?I::Goal:item;}
    case R::StaticPanel:return HudElements::Native(vt);default:return I::Count;}
}
struct TargetMarker {VrInventoryKL2::Item item{};NativeCameraMath::Vec3 world{};DWORD tick=0;};
thread_local TargetMarker focusMarkers[2];
bool FocusPicture(unsigned selection);
bool FocusMarker(bool& replace){
    using namespace NativeCameraMath;
    const auto& draw=reticleDrawScope;
    if(draw.role!=ReticlePacket::Role::WorldMarker||draw.markerVtable!=0x7BDBA4||
       !VrInventoryKL2::Enabled()||HudSettings::Get(HudElements::Item::Pickup).mode==HudElements::Mode::Hidden)return false;
    const auto inv=VrInventoryKL2::Snapshot();
    if(inv.player!=draw.player)return false;
    const auto now=GetTickCount();
    // ActionMarker packets queued before SetOwner can outlive the pickup.
    // Suppress only the former floor anchor, including a cross-hand transfer.
    if(inv.RetiredMarker(draw.world,now)){replace=true;return true;}
    for(unsigned h=0;h<2;++h){
        const auto& t=inv.target[h];
        if(!t.item||now-t.tick>130||!(inv.freeHands&(1u<<h)))continue;
        if(!t.MatchesMarker(draw.world))continue;
        // A focused weapon always uses the same texture and centre.
        // Holding Y merely enables the *other* native markers.
        // While the weapon texture is being cached, do not substitute a
        // single native pointer frame for the hand-targeted weapon icon.
        replace=(!t.portable&&handInterfaceEnabled.load(std::memory_order_relaxed))||
            FocusPicture(t.portable?PortablePicture:t.selection);
        focusMarkers[h]={t.item,draw.world,now};
        return true;
    }
    return false;
}
bool NativePacketVisible(const HudElements::Option& setting) {
    if(reticleDrawScope.wrist.selection<=PortablePicture)return true; // texture cache only
    if(setting.mode!=HudElements::Mode::Hidden){
        if(reticleDrawScope.role==ReticlePacket::Role::PickupPart&&reticleDrawScope.markerGroup==16)return true;
        bool replace=false;
        if(FocusMarker(replace))return !replace;
    }
    return HudElements::Visible(setting.mode,gameplayHudVisible.load(std::memory_order_relaxed));
}
HitMarkerDraw originalDirectionDraw=nullptr;
std::atomic<bool> hitMarkerInstalled{false};
std::atomic<std::uint64_t> hitMarkerCalls{0},hitMarkerSuppressed{0},hitMarkerRejected{0},hitMarkerItems{0};
std::atomic<unsigned> lastHitMarkerCount{0};
using VertexAllocate=void*(__thiscall*)(void*,UINT,UINT,UINT*);
using IndexAllocate=void*(__thiscall*)(void*,UINT,UINT*);
using Unlock=void(__thiscall*)(void*);
VertexAllocate originalVertexAllocate=nullptr;
IndexAllocate originalIndexAllocate=nullptr;
Unlock originalVertexUnlock=nullptr,originalIndexUnlock=nullptr;
ProvideFrame provide=nullptr;
std::atomic<ProvidePairedFrame> providePairedFrame{nullptr};
bool PairedHudLeft(const Frame& right,Frame& left){
    if(right.eye!=1||!NativeStereoOutputsKL2::Pair::HudWindowOnThread())return false;
    const auto provider=providePairedFrame.load(std::memory_order_relaxed);
    return provider&&provider(0,left)&&left.eye==0&&left.pairId==right.pairId&&
        left.width==right.width&&left.height==right.height&&left.worldProjectionValid;
}
std::uintptr_t image=0;
std::atomic<bool> installed{false};
std::atomic<std::uint64_t> calls{0},scopes{0},uploads{0},rejected{0};
std::atomic<std::uint64_t> fullScreenPreserved{0};
std::atomic<std::uint64_t> genericCandidates{0},genericUploads{0};
std::atomic<std::uint64_t> callerRejected{0},cameraRejected{0},constantsRejected{0},viewportRejected{0};
std::atomic<std::uint64_t> bufferRejected{0},provenanceRejected{0},depthRejected{0},geometryRejected{0};
std::atomic<std::uint64_t> nativeLocks{0},nativeUnlocks{0},shadowCaptured{0},shadowRejected{0},shadowMisses{0};
std::atomic<std::uint64_t> shadowIgnoredFastWrites{0},shadowIgnoredQualifiedWrites{0},shadowControlWindows{0},shadowControlFallbacks{0};
std::atomic<std::uint64_t> shadowDeviceQueries{0},shadowDescriptorQueries{0},backendModuleReads{0};
std::atomic<std::uint64_t> scissorAdjusted{0},restoreFailures{0};
std::atomic<std::uint32_t> lastCaller{0},lastWriter{0},lastStride{0},lastReadStage{0};
std::atomic<DWORD> threadId{0};
std::atomic<unsigned> lastViewportWidth{0},lastViewportHeight{0},lastTargetWidth{0},lastTargetHeight{0};
std::atomic<std::uint64_t> scaledTargets{0};
SRWLOCK diagnosticLock=SRWLOCK_INIT;
struct AmmoSnapshot {NativeHandHudKL2::Ammo data{};std::uint32_t tick=0,scene=0;};
struct ActionSnapshot {std::uintptr_t player=0;std::uint32_t tick=0,scene=0;unsigned id=0,family=0;};
struct CoverSnapshot {std::uintptr_t player=0;std::uint32_t tick=0,scene=0;bool available=false;};
AmmoSnapshot ammoSnapshot;ActionSnapshot actionSnapshot;CoverSnapshot coverSnapshot;
struct TutorialSnapshot {std::uintptr_t player=0;std::uint32_t tick=0,scene=0;std::array<wchar_t,512> text{};};
TutorialSnapshot tutorialSnapshot;
SRWLOCK handDataLock=SRWLOCK_INIT;
NativeHandHudKL2::HelpDwell helpDwell;
float lastProjection[16]{};
float lastHitMarkerWorld[3]{};
using WorldMarker=NativeWorldMarkersKL2::Marker;
struct WorldSnapshot:NativeWorldMarkersKL2::Identity {std::array<WorldMarker,10> markers{};};
SRWLOCK worldMarkerLock=SRWLOCK_INIT;
WorldSnapshot hitSnapshot,directionSnapshot;
float lastConstants[16]{},lastQuadMinZ=0.f,lastQuadMaxZ=0.f;
SRWLOCK shadowLock=SRWLOCK_INIT;
NativeHudKL2Shadow::Cache shadow;
struct PendingWrite {
    DWORD writer=0;
    NativeHudKL2Shadow::Allocation allocation{};
    std::uintptr_t mapped=0,wrapper=0;
    std::uint64_t token=0;
    bool capture=false;
};
std::array<PendingWrite,16> pending{};
struct Scope {
    bool active=false,insideDraw=false;
    unsigned width=0,height=0,vertexCount=0;
    bool haveFirstIndex=false;std::uint32_t firstIndex=0;
    NativeHudKL2Math::Plane plane{};
    Frame frame{};
};
thread_local Scope scope;
thread_local std::vector<unsigned char> vertices;
struct SortedQuad {std::uint32_t flags=0,colour=0;};
thread_local std::vector<SortedQuad> sorted;
template<class T> bool Read(std::uintptr_t at,T& value) {
    return RenderReadKL2::Read(RenderReadKL2::Scene,at,&value,sizeof(value));
}
bool Match(std::uintptr_t rva,const unsigned char* expected,std::size_t size) {
    unsigned char bytes[32]{};SIZE_T got=0;
    return size<=sizeof(bytes)&&ReadProcessMemory(GetCurrentProcess(),
        reinterpret_cast<const void*>(image+rva),bytes,size,&got)&&got==size&&
        !std::memcmp(bytes,expected,size);
}
bool MarkerScene(){return worldMarkerScene&&worldMarkerScene();}
bool ReplaceMarkers(){return worldMarkerRendererReady.load()&&MarkerScene();}
void ClearMarkers(WorldSnapshot& snapshot){AcquireSRWLockExclusive(&worldMarkerLock);snapshot={};ReleaseSRWLockExclusive(&worldMarkerLock);}
bool LocalDisplay(void* display,std::uint32_t expectedVtable,std::uintptr_t& player) {
    std::uint32_t vt=0,owner=0;std::uintptr_t local=0;const auto at=reinterpret_cast<std::uintptr_t>(display);
    if(!Read(at,vt)||vt!=image+expectedVtable||!Read(at+0x10,owner)||
       !NativeWeaponKL2Ownership::CurrentPlayer(image,[](auto a,auto* v,auto n){SIZE_T got=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(a),v,n,&got)&&got==n;},local)||owner!=local)return false;
    player=local;return true;
}
bool ReadSpan(std::uintptr_t at,void* value,std::size_t bytes){
    return NativeWeaponKL2Ownership::Address(at,bytes)&&RenderReadKL2::Read(RenderReadKL2::Scene,at,value,bytes);
}
bool HideCoverFont(std::uintptr_t caller,void* font){
    if(caller!=0x2B6521||gameplayScope.producer!=GameplayProducer::PlayerInfo||!HideCoverHints())return false;
    for(unsigned record=3;record<=8;++record){std::uint32_t source=0;
        if(Read(gameplayScope.display+0xC0+record*0x9C,source)&&source==reinterpret_cast<std::uintptr_t>(font))return true;}
    return false;
}
bool HideCoverMessage(void* display){
    try{
    if(!HideCoverHints())return false;std::uint32_t font=0,vt=0,block=0;std::string text;
    if(!Read(reinterpret_cast<std::uintptr_t>(display),vt)||vt!=image+0x7BE0B0||
       !Read(reinterpret_cast<std::uintptr_t>(display)+0x2C,font)||!font||!Read(font,vt))return false;
    const bool known=vt==image+0x7AB45C||vt==image+0x7AC554||vt==image+0x7AD6BC||
        vt==image+0x7AC7B4||vt==image+0x7ADC44||vt==image+0x7ADE9C;
    return known&&Read(font+0xA4,block)&&block&&NativeTutorialKL2::Text(block+12,2048,ReadSpan,text)&&NativeTutorialKL2Text::CoverInstruction(text);
    }catch(...){return false;}
}
namespace DualReticle=NativeReticleDualKL2;
using ReticleRightGun=std::uintptr_t(__thiscall*)(void*);
ReticleRightGun originalReticleRightGun=nullptr;
SRWLOCK shapeLock=SRWLOCK_INIT;
DualReticle::Geometry builtShape;
struct OtherDisplay {
    DualReticle::Display display;
    DualReticle::Geometry previous;
    std::uintptr_t weapon=0;
};
thread_local OtherDisplay otherDisplay;
std::uintptr_t __fastcall ReticleRightGunHook(void* player,void*){
    if(DualReticle::WeaponQuery(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-image)&&
       otherDisplay.weapon&&reticleUpdateScope.player==reinterpret_cast<std::uintptr_t>(player))
        return otherDisplay.weapon;
    return originalReticleRightGun(player);
}
void UpdateOtherDisplay(const ReticleUpdateScope& scope,DualReticle::Geometry& alt){
    if(!scope.active||!VrInventoryKL2::Enabled())return;
    const auto inv=VrInventoryKL2::Snapshot();
    if(inv.held!=3||inv.primary>1||inv.player!=scope.player||GetTickCount()-inv.tick>150)return;
    const auto first=inv.slots.hand[inv.primary],second=inv.slots.hand[1-inv.primary];
    namespace O=NativeWeaponKL2Ownership;
    std::uint32_t model=0,texture=0;
    std::uint8_t count=0;float radius=0;
    if(!first||!second||first.address==second.address||
       !Read(scope.display+0x7a0,texture)||!texture||
       originalReticleRightGun(reinterpret_cast<void*>(inv.player))!=first.address||
       !O::HeldBy(image,inv.player,second.address,0,ReadSpan)||
       !Read(second.address+0xc4,model)||!model||!Read(model+0x220,count)||
       !Read(model+0x22c,radius)||!DualReticle::ValidShape(count,radius))return;
    auto& scratch=otherDisplay.display;
    const bool continuous=otherDisplay.previous.Current(inv,scope.display,scope.scene,GetTickCount());
    if(!ReadSpan(scope.display,scratch.bytes,continuous?0x884:sizeof scratch.bytes))return;
    scratch.Reset(continuous);
    // Resolve only this player's HUD queries while KL2 updates the private
    // display. The inventory, trigger and the real HUD remain untouched.
    {
        struct Restore {~Restore(){otherDisplay.weapon=0;}} restore;
        otherDisplay.weapon=second.address;
        originalCrossHairUpdate(scratch.bytes);
    }
    alt.display=scope.display;alt.player=scope.player;alt.scene=scope.scene;alt.tick=GetTickCount();
    alt.ownership=inv.ownershipTick;alt.primary=inv.primary;alt.guns[0]=inv.slots.hand[0];alt.guns[1]=inv.slots.hand[1];
    for(unsigned i=0;i<4;i++){
        auto& strip=alt.strips[i];
        // +7a0 holds pointers to atlas entries. SpriteEmit takes the
        // handle at the start of each entry, just like the original draw.
        std::uint32_t handle=0;
        if(scratch.Extract(i,strip)&&Read(strip.texture,handle)&&handle)strip.texture=handle;
        else strip={};
    }
    otherDisplay.previous=alt;
}
void __fastcall CrossHairUpdateHook(void* display,void*){
    ++reticleUpdateCalls;const auto previous=reticleUpdateScope;reticleUpdateScope={};
    struct Restore {ReticleUpdateScope previous;~Restore(){reticleUpdateScope=previous;}} restore{previous};
    std::uintptr_t player=0;const bool owned=MarkerScene()&&LocalDisplay(display,0x7BDC14,player);
    std::uint32_t before[4]{},after[4]{};
    if(owned){++reticleLocalUpdates;ReadSpan(reinterpret_cast<std::uintptr_t>(display)+0x7A0,before,sizeof(before));
        if(nativeReticleEnabled.load(std::memory_order_relaxed))reticleUpdateScope={reinterpret_cast<std::uintptr_t>(display),player,NativeWeaponKL2::RecoilSceneGeneration(),true};}
    originalCrossHairUpdate(display);
    if(owned&&originalReticleRightGun){
        DualReticle::Geometry buildingShape;
        UpdateOtherDisplay(reticleUpdateScope,buildingShape);
        AcquireSRWLockExclusive(&shapeLock);builtShape=buildingShape;ReleaseSRWLockExclusive(&shapeLock);
    }
    if(owned){ReadSpan(reinterpret_cast<std::uintptr_t>(display)+0x7A0,after,sizeof(after));
        AcquireSRWLockExclusive(&diagnosticLock);std::memcpy(reticleResourcesBefore,before,sizeof(before));std::memcpy(reticleResourcesAfter,after,sizeof(after));ReleaseSRWLockExclusive(&diagnosticLock);}
}
bool __fastcall CrossHairEligibleHook(void* display,void*){
    if(otherDisplay.weapon&&display==otherDisplay.display.bytes)return true;
    ++reticleEligibilityCalls;const bool native=originalCrossHairEligible(display);
    const auto caller=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-image);
    if(!reticleUpdateScope.active||reticleUpdateScope.display!=reinterpret_cast<std::uintptr_t>(display)||caller!=NativeReticleKL2Eligibility::Caller)return native;
    using namespace NativeReticleKL2Eligibility;NativeReticleKL2Eligibility::Snapshot snapshot;Reason reason=native?Reason::NativeOn:Reason::Inactive;
    const bool ready=nativeReticleEnabled.load(std::memory_order_relaxed)&&MarkerScene()&&
        reticleUpdateScope.scene==NativeWeaponKL2::RecoilSceneGeneration();
    const bool qualified=!native&&ready&&Capture(image,reinterpret_cast<std::uintptr_t>(display),reticleUpdateScope.player,ReadSpan,snapshot,reason);
    const bool override=Override(native,nativeReticleEnabled.load(std::memory_order_relaxed),MarkerScene(),
        reticleUpdateScope.active,caller,reticleUpdateScope.scene,NativeWeaponKL2::RecoilSceneGeneration(),qualified);
    if(native)reason=Reason::NativeOn;else if(override){reason=Reason::Override;++reticleEligibilityOverrides;}else ++reticleEligibilityRejected;
    AcquireSRWLockExclusive(&diagnosticLock);reticleEligibilitySnapshot=snapshot;reticleEligibilityReason=reason;reticleEligibilityTick=GetTickCount();ReleaseSRWLockExclusive(&diagnosticLock);
    return native||override;
}
bool PacketMaterial(const ReticlePacket& packet){return NativeReticleKL2Math::CopiedQuadMaterial(packet.material[3])||
    (packet.role!=ReticlePacket::Role::Reticle&&packet.display&&(packet.material[3]==3||packet.material[3]==5));}
std::size_t PacketStride(const ReticlePacket& packet){return packet.material[3]==5?0x28u:0x74u;}
bool FontEmitCaller(std::uintptr_t caller){return caller==image+0x4F77AC||caller==image+0x40D75C;}
bool PayloadDigest(std::uintptr_t at,std::size_t bytes,std::array<std::uint64_t,2>& digest){
    if(!bytes||bytes>2048*0x28)return false;
    std::array<unsigned char,4096> chunk;std::uint64_t a=14695981039346656037ULL,b=0x9E3779B97F4A7C15ULL;
    for(std::size_t done=0;done<bytes;){const auto n=std::min(chunk.size(),bytes-done);if(!ReadSpan(at+done,chunk.data(),n))return false;
        for(std::size_t i=0;i<n;++i){a=(a^chunk[i])*1099511628211ULL;b^=chunk[i]+0x9E3779B9ULL+(b<<6)+(b>>2);}done+=n;}
    digest={a,b};return true;
}
bool NativeReticleGeometry(const void* geometry,ReticlePacket& packet){
    if(packet.material[3]==5&&packet.role==ReticlePacket::Role::Reticle)return false;
    // Native fonts split at 2048 glyphs, not at the old 256-character UI cap.
    // Retain bounded fingerprints instead of copying a full maximum batch into
    // every cache slot. All native owner/material/header/slot/stamp checks stay.
    const auto limit=packet.role==ReticlePacket::Role::Reticle?4u:packet.role==ReticlePacket::Role::StaticPanel&&packet.material[3]==5?2048u:packet.role==ReticlePacket::Role::WeaponHint&&packet.material[3]==5?256u:64u;
    return ReadSpan(reinterpret_cast<std::uintptr_t>(geometry),packet.header,sizeof(packet.header))&&
        packet.header[0]&&packet.header[0]<=limit&&packet.header[2]&&
        PayloadDigest(packet.header[2],packet.header[0]*PacketStride(packet),packet.payloadDigest);
}
bool NativeReticleResource(std::uint32_t handle,ReticlePacket& packet){
    std::uint32_t descriptor=0;
    if(!handle)return false;
    if(handle&0x80000000u)descriptor=handle&0x7FFFFFFFu;
    else if(handle>0x100000u||!Read(image+0xAAC7B0+std::uintptr_t(handle)*4,descriptor))return false;
    return descriptor&&ReadSpan(descriptor,packet.material,sizeof(packet.material))&&
        PacketMaterial(packet);
}
bool CaptureReticlePacket(std::uintptr_t entry,ReticlePacket packet){
    std::uint32_t vt=0,material[5]{};
    const auto reject=[&](unsigned reason){NativeHudTraceKL2::Record(1,unsigned(packet.role),reason,packet.material[3],packet.header[0],packet.caller,vt?vt-image:0);return false;};
    if(!PacketMaterial(packet)||
       !entry||!Read(entry,vt)||vt!=image+0x799E9C||!Read(image+0xAF4D7C,packet.slot)||packet.slot>1||
       !Read(entry+0x1A4+packet.slot*4,packet.geometry)||!packet.geometry||
       !ReadSpan(entry+0x1AC+packet.slot*20,material,sizeof(material))||std::memcmp(material,packet.material,sizeof(material))||
       !Read(entry+0x1D4+packet.slot*4,packet.stamp))return reject(1);
    ReticlePacket actual;actual.role=packet.role;actual.secondary=packet.secondary;actual.material[3]=packet.material[3];
    if(!NativeReticleGeometry(reinterpret_cast<void*>(packet.geometry),actual)||
       actual.header[0]!=packet.header[0]||actual.header[1]!=packet.header[1]||
       actual.payloadDigest!=packet.payloadDigest)return reject(2);
    std::memcpy(packet.header,actual.header,sizeof(packet.header));
    NativeHudTraceKL2::Record(1,unsigned(packet.role),0,packet.material[3],packet.header[0],packet.caller,vt-image);
    const auto now=GetTickCount();packet.entry=entry;packet.tick=now;packet.scene=NativeWeaponKL2::RecoilSceneGeneration();
    AcquireSRWLockExclusive(&reticlePacketLock);auto* slot=&reticlePackets[0];
    for(auto& candidate:reticlePackets){if(candidate.entry==entry&&candidate.slot==packet.slot){slot=&candidate;break;}
        if(!candidate.entry||candidate.serial<slot->serial)slot=&candidate;}
    packet.serial=++packetSerial;*slot=packet;ReleaseSRWLockExclusive(&reticlePacketLock);++reticleNativeCaptured;if(packet.role==ReticlePacket::Role::WeaponText)++ammoPacketsCaptured;if(packet.role==ReticlePacket::Role::WorldMarker)++worldPacketsCaptured;if(packet.material[3]==5)++compactPacketsCaptured;if(packet.role==ReticlePacket::Role::Weapon)++weaponIconCaptured;return true;
}
bool MatchReticlePacket(std::uintptr_t entry,std::uintptr_t& player,ReticlePacket::Role* role=nullptr,ReticlePacket* matched=nullptr){
    std::uint32_t slot=2;if(!Read(image+0xAF4D80,slot)||slot>1)return false;
    ReticlePacket value;bool found=false;
    AcquireSRWLockShared(&reticlePacketLock);
    for(const auto& candidate:reticlePackets)if(candidate.entry==entry&&candidate.slot==slot){value=candidate;found=true;break;}
    ReleaseSRWLockShared(&reticlePacketLock);
    if(!found){NativeHudTraceKL2::Record(3,0,1);return false;}
    if(GetTickCount()-value.tick>250||value.scene!=NativeWeaponKL2::RecoilSceneGeneration())return false;
    if(value.role==ReticlePacket::Role::WorldMarker&&value.markerVtable!=0x7BDBA4&&value.markerVtable!=0x7BDFA4&&value.markerVtable!=0x7BE950&&value.markerVtable!=0x7BDF6C)return false;
    if(value.role==ReticlePacket::Role::TrackerArrow&&value.markerVtable!=0x7BE950)return false;
    if(value.role==ReticlePacket::Role::Loot&&value.markerVtable!=0x7BDBA4)return false;
    if(value.role==ReticlePacket::Role::StaticPanel&&value.markerVtable!=0x7BDF6C&&!NativeLegacyHudKL2::StaticPanel(value.markerVtable))return false;
    if(value.role!=ReticlePacket::Role::Reticle){std::uintptr_t current=0;if(!value.display||!LocalDisplay(reinterpret_cast<void*>(value.display),(value.role==ReticlePacket::Role::WorldMarker||value.role==ReticlePacket::Role::TrackerArrow||value.role==ReticlePacket::Role::Loot||value.role==ReticlePacket::Role::StaticPanel||value.role==ReticlePacket::Role::Direction||value.role==ReticlePacket::Role::Vault||(value.markerVtable==0x7BE844||(value.markerVtable==0x7BE738||value.markerVtable==0x7BE77C)))?value.markerVtable:0x7BE8C0,current)||current!=value.player)return false;}
    std::uint32_t vt=0,geometry=0,stamp=0,material[5]{};ReticlePacket actual;actual.role=value.role;actual.secondary=value.secondary;actual.material[3]=value.material[3];
    if(!Read(entry,vt)||vt!=image+0x799E9C||!Read(entry+0x1A4+slot*4,geometry)||geometry!=value.geometry||
       !Read(entry+0x1D4+slot*4,stamp)||stamp!=value.stamp||
       !ReadSpan(entry+0x1AC+slot*20,material,sizeof(material))||std::memcmp(material,value.material,sizeof(material))||
       !NativeReticleGeometry(reinterpret_cast<void*>(geometry),actual)||std::memcmp(actual.header,value.header,sizeof(actual.header))||
       actual.payloadDigest!=value.payloadDigest)return false;
    player=value.player;if(role)*role=value.role;if(matched)*matched=value;return true;
}
std::uintptr_t LevelWorldSprite(void* binder,void* state){
    if(worldSpriteDraw)return originalSpriteDraw(binder,state);
    std::uint32_t vt=0,entry=0,slot=2,kind=0,geometry=0,header[3]{};
    if(!Read(reinterpret_cast<std::uintptr_t>(binder),vt)||vt!=image+0x797FC4||
       !Read(reinterpret_cast<std::uintptr_t>(binder)+0xC,entry)||!Read(image+0xAF4D80,slot)||slot>1||
       !Read(entry+0x1AC+slot*20+12,kind))return originalSpriteDraw(binder,state);
    // Type1/7 and the separate Rain class are native world effects. In
    // particular a no-depth, near-camera rain quad is not a HUD rectangle.
    const bool prior=worldSpriteDraw;worldSpriteDraw=kind==1||kind==7;
    struct Restore{bool prior;~Restore(){worldSpriteDraw=prior;}} restore{prior};
    NativeCameraKL2::DrawProbe probe;
    if(!MarkerScene()||(kind!=1&&kind!=6)||!NativeCameraKL2::OwnEyeDraw(reinterpret_cast<std::uintptr_t>(state))||!NativeCameraKL2::ReadDrawProbe(probe))return originalSpriteDraw(binder,state);
    worldSpriteDraw=true;NativeCameraMath::Basis level;
    if(!NativeHudKL2Math::UprightBasis(probe.eye,level)||std::fabs(NativeCameraMath::Dot(level.up,probe.eye.basis.right))<.0001f)return originalSpriteDraw(binder,state);
    if(!Read(entry+0x1A4+slot*4,geometry)||!ReadSpan(geometry,header,sizeof header)||!header[0]||header[0]>2048||!header[2])return originalSpriteDraw(binder,state);
    thread_local std::vector<unsigned char> records;
    records.resize(header[0]*(kind==1?0x18:0x74));
    alignas(16) std::uint32_t copy[0x1DC/4]{},instance[4]{};
    if(!ReadSpan(header[2],records.data(),records.size())||!ReadSpan(entry,copy,sizeof copy)||!ReadSpan(reinterpret_cast<std::uintptr_t>(binder),instance,sizeof instance)||
       !NativeBillboardKL2Math::Level(records.data(),header[0],kind,probe.eye)){NativeHudTraceKL2::Billboard(kind,records.data(),records.size());++billboardRejected;return originalSpriteDraw(binder,state);}
    header[2]=std::uint32_t(reinterpret_cast<std::uintptr_t>(records.data()));copy[(0x1A4+slot*4)/4]=std::uint32_t(reinterpret_cast<std::uintptr_t>(header));
    instance[3]=std::uint32_t(reinterpret_cast<std::uintptr_t>(copy));++billboardLevelled;
    return originalSpriteDraw(instance,state);
}
std::uintptr_t __fastcall RainDrawHook(void* binder,void*,void* state){
    const bool prior=worldSpriteDraw;worldSpriteDraw=true;
    struct Restore{bool prior;~Restore(){worldSpriteDraw=prior;}} restore{prior};return originalRainDraw(binder,state);
}
std::uintptr_t __fastcall SpriteDrawHook(void* binder,void*,void* state){
    const auto previous=reticleDrawScope;reticleDrawScope={};
    struct Restore {ReticleDrawScope previous;~Restore(){reticleDrawScope=previous;}} restore{previous};
    std::uint32_t vt=0,entry=0;std::uintptr_t player=0;ReticlePacket::Role role=ReticlePacket::Role::Reticle;ReticlePacket matched;
    if(!MarkerScene()||!Read(reinterpret_cast<std::uintptr_t>(binder),vt)||vt!=image+0x797FC4||
       !Read(reinterpret_cast<std::uintptr_t>(binder)+0xC,entry)||!MatchReticlePacket(entry,player,&role,&matched))
        return LevelWorldSprite(binder,state);
    // Only the exact native command captured above may bypass the UI plane.
    // Unknown/foreign sprite/material/slot/generation always takes native code.
    if(role==ReticlePacket::Role::Reticle&&!nativeReticleEnabled.load(std::memory_order_relaxed))++reticleSuppressed;
    reticleDrawScope={true,player,NativeWeaponKL2::RecoilSceneGeneration(),role,matched.display,matched.world,matched.nativeAnchor,matched.anchorValid,matched.markerVtable,matched.markerGroup,matched.markerBase,matched.lootRemoved,matched.material[3]};
    reticleDrawScope.wrist=matched.wrist;
    reticleDrawScope.secondary=matched.secondary;
    reticleDrawScope.reticleGun=matched.reticleGun;
    if(role==ReticlePacket::Role::WorldMarker&&matched.markerVtable==0x7BDBA4&&
       (matched.caller==0x505F81||matched.caller==0x506697)&&VrInventoryKL2::Enabled()){
        const auto inv=VrInventoryKL2::Snapshot();
        if(inv.player==player&&inv.ownershipTick&&GetTickCount()-inv.ownershipTick<300)return 0;
    }
    if(immediateQuadWritersQualified.load(std::memory_order_relaxed)) {
        using Veto=ReticleDrawScope::ShadowVeto;
        // Freeze a hidden outcome before the native allocation. The indexed
        // hook honors it for this packet even if the settings change meanwhile.
        if(role==ReticlePacket::Role::HiddenWeapon)reticleDrawScope.shadowVeto=Veto::HiddenWeapon;
        else if(!NativePacketVisible(HudSettings::Get(Element(role,matched.markerVtable))))
            reticleDrawScope.shadowVeto=Veto::HiddenElement;
        else if(role==ReticlePacket::Role::Reticle&&!nativeReticleEnabled.load(std::memory_order_relaxed))
            reticleDrawScope.shadowVeto=Veto::ReticleDisabled;
    }
    ++reticleNativeRouted;return originalSpriteDraw(binder,state);
}
int __cdecl HideWeaponLocate(void* display){
    std::uintptr_t player=0;
    if(!MarkerScene()||!LocalDisplay(display,0x7BE738,player))return 0;
    ++weaponSearchSuppressed;
    return 1; // Keep ObjectView on Y; its redundant teaching record stays hidden.
}
void CaptureAmmo(std::uintptr_t player) {
    const auto now=GetTickCount();const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    thread_local std::uintptr_t previousPlayer=0;thread_local DWORD previousTick=0;thread_local std::uint32_t previousScene=0;
    if(previousPlayer==player&&previousScene==scene&&now-previousTick<20)return;
    previousPlayer=player;previousScene=scene;previousTick=now;
    NativeHandHudKL2::Ammo data;const bool okay=scene&&NativeHandHudKL2::CaptureAmmo(image,player,ReadSpan,data);
    AcquireSRWLockExclusive(&handDataLock);ammoSnapshot=okay?AmmoSnapshot{data,now,scene}:AmmoSnapshot{};ReleaseSRWLockExclusive(&handDataLock);
    if(okay)++ammoCaptured;else ++ammoRejected;
}
bool CaptureAction(void* display,std::uintptr_t player) {
    ActionSnapshot next;std::uint8_t visible=0;std::uint32_t id=0,committed=0,family=0,owner=0;
    const auto at=reinterpret_cast<std::uintptr_t>(display);
    const bool okay=Read(at+0x138,visible)&&visible&&Read(at+0x124,id)&&id&&id<=28&&
        Read(player+0xCFC,committed)&&committed==id&&Read(player+0xD04,family)&&family<=7&&
        Read(at+0x10,owner)&&owner==player;
    if(okay)next={player,GetTickCount(),NativeWeaponKL2::RecoilSceneGeneration(),id,family};
    AcquireSRWLockExclusive(&handDataLock);actionSnapshot=next;ReleaseSRWLockExclusive(&handDataLock);
    if(okay)++actionCaptured;
    return okay&&NativeHandHudKL2::ActionPrompt(id,family,gameplayHudHumanShield.load(std::memory_order_relaxed));
}
void CaptureCover(void* display,std::uintptr_t player) {
    std::uint8_t active=0;CoverSnapshot next;
    if(Read(reinterpret_cast<std::uintptr_t>(display)+0x6B8,active)&&active)
        next={player,GetTickCount(),NativeWeaponKL2::RecoilSceneGeneration(),true};
    AcquireSRWLockExclusive(&handDataLock);coverSnapshot=next;ReleaseSRWLockExclusive(&handDataLock);
}
bool ShowWeaponLesson(){
    return HudElements::WeaponLesson(HudSettings::Get(HudElements::Item::WeaponHint).mode,
        gameplayHudVisible.load(std::memory_order_relaxed),VrInventoryKL2::Enabled());
}
void CaptureTutorial(void* display,std::uintptr_t player){
    TutorialSnapshot next;std::string text;
    try{
    if(NativeTutorialKL2::installed&&NativeTutorialKL2::WeaponHint(image,reinterpret_cast<std::uintptr_t>(display),player,ReadSpan,text)){
        const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0);
        if(count>0&&count<512){if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),next.text.data(),count)==count){
            next.player=player;next.tick=GetTickCount();next.scene=NativeWeaponKL2::RecoilSceneGeneration();}}
    }
    }catch(...){next={};++NativeTutorialKL2::rejected;}
    AcquireSRWLockExclusive(&handDataLock);tutorialSnapshot=std::move(next);ReleaseSRWLockExclusive(&handDataLock);
}
void GameplayDraw(void* display,void* manager,void* state,std::uint32_t vtable,GameplayProducer producer,HitMarkerDraw original) {
    std::uintptr_t player=0;const bool scene=MarkerScene();const bool owned=scene&&LocalDisplay(display,vtable,player);
    if(producer==GameplayProducer::CrossHair){++reticleDrawCalls;if(owned)++reticleLocalDraws;}
    if(owned&&producer==GameplayProducer::UseAction){
        std::uint32_t id=0;Read(reinterpret_cast<std::uintptr_t>(display)+0x124,id);
        if(NativeHandHudKL2::HideGrabPrompt(id,VrInventoryKL2::Enabled(),gameplayHudHumanShield.load(std::memory_order_relaxed))){
            AcquireSRWLockExclusive(&handDataLock);actionSnapshot={};ReleaseSRWLockExclusive(&handDataLock);
            return;
        }
        if((id==17||id==10)&&VrInventoryKL2::Enabled()){
            // A one-word replacement for the native key is scaled to the
            // entire widget, sometimes including the weapon marker bounds.
            // Keep the interaction available with no floating Grip label.
            CaptureAction(display,player);
            return;
        }
        if(id==16&&VrInventoryKL2::Enabled())CaptureAction(display,player);
        if(id==6&&originalMarkers){
            std::uintptr_t owner=0;
            const auto poi=pointDisplay.load();
            std::uint8_t visible=0;
            std::uint32_t title=0,pool=0;
            if(poi&&LocalDisplay(reinterpret_cast<void*>(poi),0x7BE77C,owner)&&owner==player&&
               Read(poi+0x24,visible)&&visible&&Read(poi+0x38,title)&&title&&Read(title+0xA4,pool)&&pool)return;
        }
        const bool fontOnly=id==16&&VrInventoryKL2::Enabled()&&originalMarkers&&
            HudSettings::Get(HudElements::Item::Pickup).mode!=HudElements::Mode::Hidden;
        if(!fontOnly&&!HudSettings::Visible(id==6?HudElements::Item::Poi:HudElements::Item::Pickup,gameplayHudVisible))return;
    }
    if(owned&&handHudEnabled.load(std::memory_order_relaxed)){
        if(producer==GameplayProducer::Weapon){if(!VrInventoryKL2::Enabled())CaptureAmmo(player);if((!originalWeaponIcon&&!originalMarkers)||!weaponFontsInstalled){++gameplayHudSuppressed;return;}}
        if(producer==GameplayProducer::UseAction)CaptureAction(display,player);
        if(producer==GameplayProducer::Cover)CaptureCover(display,player);
        if(producer==GameplayProducer::PlayerInfo&&!originalTutorials&&ShowWeaponLesson())CaptureTutorial(display,player);
    }
    const auto targetVisible=[&](){
        if(!VrInventoryKL2::Enabled())return false;
        const auto inv=VrInventoryKL2::Snapshot();
        return inv.player==player&&(inv.target[0].item||inv.target[1].item);
    };
    if(owned&&producer==GameplayProducer::Weapon&&!targetVisible()&&
       !HudSettings::Visible(HudElements::Item::Weapon,gameplayHudVisible)){
        std::uint8_t nearby=0;
        if(!HudSettings::Visible(HudElements::Item::Pickup,gameplayHudVisible)||(Read(reinterpret_cast<std::uintptr_t>(display)+0x12D4,nearby)&&!nearby))return;
    }
    const bool restoreNative=(producer==GameplayProducer::UseAction&&originalMarkers)||(producer==GameplayProducer::ActionMarker&&originalMarkers)||(producer==GameplayProducer::PlayerInfo&&originalTutorials)||(producer==GameplayProducer::Weapon&&(originalWeaponIcon||originalMarkers)&&weaponFontsInstalled);
    if(!restoreNative&&NativeGameplayHudKL2::Hide(producer,scene,owned,gameplayHudVisible.load(std::memory_order_relaxed))){
        if(producer==GameplayProducer::ActionMarker)++actionDirectionSuppressed;
        ++gameplayHudSuppressed;return;}
    const auto previous=gameplayScope;gameplayScope=owned?GameplayScope{producer,reinterpret_cast<std::uintptr_t>(manager),player,reinterpret_cast<std::uintptr_t>(display)}:GameplayScope{};
    if(owned)gameplayScope.markerVtable=vtable;
    struct Restore {GameplayScope previous;~Restore(){gameplayScope=previous;}} restore{previous};
    gameplayScope.state=reinterpret_cast<std::uintptr_t>(state);
    original(display,manager,state);
}
void __fastcall PlayerInfoDisplayHook(void* display,void*,void* manager,void* state){
    if(NativeHudTraceKL2::enabled.load(std::memory_order_relaxed)){
        static thread_local std::uintptr_t observed=0;static thread_local DWORD tick=0;std::uintptr_t player=0;
        if((observed!=reinterpret_cast<std::uintptr_t>(display)||GetTickCount()-tick>1000)&&LocalDisplay(display,0x7BE738,player)){
            observed=reinterpret_cast<std::uintptr_t>(display);
            tick=GetTickCount();
            for(unsigned i=0;i<16;++i){std::uint32_t font=0,pool=0;std::string text;
                if(Read(observed+0xC0+i*0x9C,font)&&font&&Read(font+0xA4,pool)&&pool&&NativeTutorialKL2::Text(pool+12,512,ReadSpan,text))NativeHudTraceKL2::Info(i,text);}
        }
    }
    GameplayDraw(display,manager,state,0x7BE738,GameplayProducer::PlayerInfo,originalPlayerInfoDisplay);
}
void __fastcall WeaponDisplayHook(void* display,void*,void* manager,void* state){GameplayDraw(display,manager,state,0x7BE8C0,GameplayProducer::Weapon,originalWeaponDisplay);}
void __fastcall UseActionDisplayHook(void* display,void*,void* manager,void* state){GameplayDraw(display,manager,state,0x7BE844,GameplayProducer::UseAction,originalUseActionDisplay);}
void __fastcall CoverDisplayHook(void* display,void*,void* manager,void* state){
    std::uintptr_t player=0;
    if(HideCoverHints()&&MarkerScene()&&LocalDisplay(display,0x7BE9A0,player)){
        if(vaultGuideProfile&&originalMarkers&&HudSettings::Visible(HudElements::Item::Vault,gameplayHudVisible)&&
           NativeLocomotionKL2::VaultActionAvailable(player))DrawNativeVault(display,manager,state,player);
        return;
    }
    GameplayDraw(display,manager,state,0x7BE9A0,GameplayProducer::Cover,originalCoverDisplay);
}
void __fastcall ActionMarkerDisplayHook(void* display,void*,void* manager,void* state){GameplayDraw(display,manager,state,0x7BDBA4,GameplayProducer::ActionMarker,originalActionMarkerDisplay);}
void __fastcall CrossHairDisplayHook(void* display,void*,void* manager,void* state){
    // This class also draws a separate native meter. Keep its original draw
    // and discard only the four proved aiming sprites in SpriteEmitHook.
    GameplayDraw(display,manager,state,0x7BDC14,GameplayProducer::CrossHair,originalCrossHairDisplay);
}
std::uintptr_t __fastcall SpriteEmitHook(void* manager,void*,std::uint32_t texture,const void* geometry,const void* transform,
                                       const void* position,std::uint32_t type,std::uint32_t flags,std::uint32_t extra) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    std::uint32_t vtable=0;
    if(!TrackerSpriteSource(geometry,caller))return 0;
    // These two local action pointers can be emitted without a live
    // world anchor on the pickup frame, before FocusMarker can match it.
    // Keep the icon, loot layers, tracker and unrelated action displays.
    if(gameplayScope.producer==GameplayProducer::ActionMarker&&gameplayScope.markerVtable==0x7BDBA4&&
       gameplayScope.player&&gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)&&
       VrInventoryKL2::Enabled()&&NativeGameplayHudKL2::SkipSprite(gameplayScope.producer,
           static_cast<std::uint32_t>(caller-image),type)){
        const auto inv=VrInventoryKL2::Snapshot();
        if(inv.player==gameplayScope.player&&inv.ownershipTick&&GetTickCount()-inv.ownershipTick<300)return 0;
    }
    const bool staticPanel=gameplayScope.producer==GameplayProducer::StaticPanel||
        (gameplayScope.producer==GameplayProducer::ActionMarker&&gameplayScope.markerVtable==0x7BDF6C&&!gameplayScope.markerWorldValid);
    if(staticPanel&&originalMarkers&&gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)){
        ReticlePacket packet;packet.role=ReticlePacket::Role::StaticPanel;packet.player=gameplayScope.player;packet.display=gameplayScope.display;packet.markerVtable=gameplayScope.markerVtable;
        const bool qualified=packet.player&&NativeReticleResource(texture,packet)&&NativeReticleGeometry(geometry,packet);
        const auto entry=originalSpriteEmit(manager,texture,geometry,transform,position,type,flags,extra);
        packet.caller=std::uint32_t(caller-image);NativeHudTraceKL2::Record(0,unsigned(packet.role),qualified?0:1,packet.material[3],packet.header[0],packet.caller,packet.markerVtable);if(qualified)CaptureReticlePacket(entry,packet);return entry;
    }
    if(originalTutorials&&gameplayScope.producer==GameplayProducer::PlayerInfo&&gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)&&
       ((caller==image+0x2B64A5&&reinterpret_cast<std::uintptr_t>(geometry)==gameplayScope.display+0x94C)||(weaponHintActive&&FontEmitCaller(caller)))){
        // Suppress the backing quad as well as the outgoing font.
        if(!ShowWeaponLesson()){++reloadPromptSuppressed;return 0;}
        ReticlePacket packet;packet.role=ReticlePacket::Role::WeaponHint;packet.player=gameplayScope.player;packet.display=gameplayScope.display;packet.markerVtable=0x7BE738;
        const bool qualified=packet.player&&NativeReticleResource(texture,packet)&&NativeReticleGeometry(geometry,packet);
        const auto entry=originalSpriteEmit(manager,texture,geometry,transform,position,type,flags,extra);
        packet.caller=std::uint32_t(caller-image);NativeHudTraceKL2::Record(0,unsigned(packet.role),qualified?0:1,packet.material[3],packet.header[0],packet.caller,packet.markerVtable);if(qualified)CaptureReticlePacket(entry,packet);return entry;
    }
    if(vaultGuideCopy&&gameplayScope.producer==GameplayProducer::Cover&&gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)){
        ReticlePacket packet;packet.role=ReticlePacket::Role::Vault;packet.player=gameplayScope.player;packet.display=gameplayScope.display;packet.markerVtable=0x7BE9A0;
        if(!packet.player||!NativeReticleResource(texture,packet))return 0;
        if(packet.material[3]==3){
            // This stock material borrows the header. Only the live icon
            // header may outlive the local CoverDisplay copy.
            if(caller!=image+0x2E5FFF||geometry!=vaultGuideCopy+0x4F8)return 0;
            geometry=reinterpret_cast<const void*>(packet.display+0x4F8);
        }
        if(!NativeReticleGeometry(geometry,packet))return 0;
        packet.caller=std::uint32_t(caller-image);
        const auto entry=originalSpriteEmit(manager,texture,geometry,transform,position,type,flags,extra);
        CaptureReticlePacket(entry,packet);return entry;
    }
    if(gameplayScope.producer==GameplayProducer::PlayerInfo&&HideCoverHints()&&caller==image+0x2B64A5){
        const auto at=reinterpret_cast<std::uintptr_t>(geometry),first=gameplayScope.display+0x28;
        if(at>=first&&(at-first)%0x9C==0&&NativeInterfaceKL2Math::CoverRecord(unsigned((at-first)/0x9C))){++coverRowsSuppressed;return 0;}
    }
    if(gameplayScope.producer==GameplayProducer::ActionMarker&&originalMarkers&&gameplayScope.markerWorldValid&&
       gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)){
        ReticlePacket packet;packet.role=gameplayScope.trackerArrow?ReticlePacket::Role::TrackerArrow:ReticlePacket::Role::WorldMarker;packet.player=gameplayScope.player;packet.display=gameplayScope.display;packet.world=gameplayScope.markerWorld;packet.nativeAnchor=gameplayScope.nativeAnchor;packet.anchorValid=gameplayScope.anchorValid&&caller!=image+0x505F81&&caller!=image+0x506697;packet.markerVtable=gameplayScope.markerVtable;
        packet.markerGroup=gameplayScope.markerGroup;packet.markerBase=gameplayScope.markerBase;
        const bool qualified=packet.player&&NativeReticleResource(texture,packet)&&NativeReticleGeometry(geometry,packet);
        if(qualified&&packet.markerVtable==0x7BDBA4&&packet.header[0]==1){
            const auto site=caller-image;
            const bool fill=site==0x5062BC||site==0x5068D8;
            if(fill||site==0x50607B||site==0x506213||site==0x50682F){
                packet.role=ReticlePacket::Role::Loot;
                // The stock fill layer lowers its top edge and advances the
                // matching UV edge by the value in the current native quad.
                if(fill&&(!Read(packet.display+0x70,packet.lootRemoved)||
                   !std::isfinite(packet.lootRemoved)||packet.lootRemoved<0||packet.lootRemoved>1))return 0;
            }
        }
        // Tracker source geometry below is a temporary UI copy. Only native
        // copied packets may escape its draw; never queue borrowed stack data.
        if(packet.markerVtable==0x7BE950&&(!qualified||packet.material[3]==3))return 0;
        const auto entry=originalSpriteEmit(manager,texture,geometry,transform,position,type,flags,extra);
        packet.caller=std::uint32_t(caller-image);NativeHudTraceKL2::Record(0,unsigned(packet.role),qualified?0:1,packet.material[3],packet.header[0],packet.caller,packet.markerVtable);if(qualified)CaptureReticlePacket(entry,packet);return entry;
    }
    if(gameplayScope.producer==GameplayProducer::Direction&&originalMarkers&&gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)){
        ReticlePacket packet;packet.role=ReticlePacket::Role::Direction;packet.player=gameplayScope.player;packet.display=gameplayScope.display;packet.markerVtable=0x7BDC68;
        const bool qualified=packet.player&&NativeReticleResource(texture,packet)&&NativeReticleGeometry(geometry,packet);
        const auto entry=originalSpriteEmit(manager,texture,geometry,transform,position,type,flags,extra);
        packet.caller=std::uint32_t(caller-image);NativeHudTraceKL2::Record(0,unsigned(packet.role),qualified?0:1,packet.material[3],packet.header[0],packet.caller,packet.markerVtable);if(qualified)CaptureReticlePacket(entry,packet);return entry;
    }
    if(VrInventoryKL2::Enabled()&&gameplayScope.player&&gameplayScope.display&&type==0xB&&
       gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)&&
       (gameplayScope.producer==GameplayProducer::Weapon||gameplayScope.producer==GameplayProducer::UseAction)){
        std::uint32_t pictures=0,ammo=0;
        if(Read(gameplayScope.display+8,pictures)&&pictures&&texture&&
           ((Read(pictures+105*12,ammo)&&ammo==texture)||(Read(pictures+106*12,ammo)&&ammo==texture)))return 0;
    }
    if(gameplayScope.producer==GameplayProducer::Weapon&&(originalWeaponIcon||originalMarkers)&&gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)){
        const bool pickup=originalMarkers&&caller==image+0x1ECA33&&type==0xB;
        const bool handsOnly=VrInventoryKL2::Enabled();
        const bool icon=caller==image+0x1EC7E0&&type==0xB&&reinterpret_cast<std::uintptr_t>(geometry)==gameplayScope.display+0xD8;
        const bool decoration=caller==image+0x1EC902&&type==0xC&&reinterpret_cast<std::uintptr_t>(geometry)==gameplayScope.display+0x304;
        if(handsOnly&&caller==image+0x1EC7E0&&type==0xB){
            // WeaponDisplay loops over its two slots. Use its live sprite
            // resource table once, even when the first native slot is empty.
            if(gameplayScope.inventoryIcons||!originalWeaponIcon)return 0;
            if(!icon&&reinterpret_cast<std::uintptr_t>(geometry)!=gameplayScope.display+0x15c)return 0;
            gameplayScope.inventoryIcons=true;
            const auto inventory=VrInventoryKL2::Snapshot();
            const auto now=GetTickCount();
            std::uint32_t table=0,map=0;
            // The same selection -> picture lookup used by WeaponDisplay at 48BD1D.
            if(!Read(image+0x48BD20,map)||map!=image+0x114DB68||
               !Read(gameplayScope.display+8,table)||!table)return 0;
            bool queued[PortablePicture+1]{};
            const auto queue=[&](unsigned selection){
                if(selection>PortablePicture||queued[selection])return;
                queued[selection]=true;
                std::uint32_t index=107,resource[3]{};
                if(selection==PortablePicture){
                    if(portableCached.load(std::memory_order_relaxed))return;
                    std::uint32_t tag=0;
                    if(!Read(image+0x8ED8A8+28*4,index)||index!=194||
                       !Read(image+0x8EEE2C,tag)||tag!=index)return;
                }else if(selection&&(!Read(map+selection*4,index)||index<58||index>104))return;
                if(!ReadSpan(table+12*index,resource,sizeof(resource))||
                   !resource[1]||!resource[2]||resource[1]>4096||resource[2]>4096)return;
                ReticlePacket packet;
                packet.player=gameplayScope.player;packet.display=gameplayScope.display;
                packet.markerVtable=0x7BE8C0;packet.role=ReticlePacket::Role::Weapon;packet.caller=0x1EC7E0;
                packet.wrist.selection=selection;
                if(!NativeReticleResource(resource[0],packet)||!NativeReticleGeometry(geometry,packet))return;
                const auto entry=originalSpriteEmit(manager,resource[0],geometry,transform,position,type,flags,extra);
                CaptureReticlePacket(entry,packet);
            };
            queue(PortablePicture);
            for(const auto& t:inventory.target)if(t.item&&now-t.tick<140)queue(t.portable?PortablePicture:t.selection);
            if(!HudSettings::Visible(HudElements::Item::Weapon,gameplayHudVisible))return 0;
            for(unsigned side=0;side<2;++side)for(bool pocket:{false,true}){
                const auto* ammo=pocket?inventory.PocketAmmoFor(side,gameplayScope.player,now):
                                        inventory.AmmoFor(side,gameplayScope.player,now);
                if(ammo&&ammo->selection){queue(0);queue(ammo->selection);}
            }
            return 0;
        }
        if(handsOnly&&(decoration||pickup))return 0;
        ReticlePacket packet;packet.player=gameplayScope.player;packet.display=gameplayScope.display;packet.markerVtable=0x7BE8C0;
        if(pickup)packet.role=ReticlePacket::Role::Pickup;
        else if(handsOnly||!originalWeaponIcon)packet.role=ReticlePacket::Role::HiddenWeapon;
        else if(icon)packet.role=ReticlePacket::Role::Weapon;
        else packet.role=ReticlePacket::Role::WeaponText;
        const bool qualified=packet.player&&NativeReticleResource(texture,packet)&&NativeReticleGeometry(geometry,packet);
        const auto entry=originalSpriteEmit(manager,texture,geometry,transform,position,type,flags,extra);
        packet.caller=std::uint32_t(caller-image);NativeHudTraceKL2::Record(0,unsigned(packet.role),qualified?0:1,packet.material[3],packet.header[0],packet.caller,packet.markerVtable);if(qualified)CaptureReticlePacket(entry,packet);return entry;
    }
    if(originalMarkers&&gameplayScope.markerVtable==0x7BE77C&&gameplayScope.producer==GameplayProducer::UseAction&&FontEmitCaller(caller)){
        ++poiNativeTextPackets;
        ReticlePacket packet;packet.role=ReticlePacket::Role::PoiTitle;packet.player=gameplayScope.player;packet.display=gameplayScope.display;packet.markerVtable=0x7BE77C;
        packet.markerBase=gameplayScope.markerBase;
        const bool qualified=NativeReticleResource(texture,packet)&&NativeReticleGeometry(geometry,packet);
        const auto entry=originalSpriteEmit(manager,texture,geometry,transform,position,type,flags,extra);
        packet.caller=std::uint32_t(caller-image);NativeHudTraceKL2::Record(0,unsigned(packet.role),qualified?0:1,packet.material[3],packet.header[0],packet.caller,packet.markerVtable);if(qualified)CaptureReticlePacket(entry,packet);return entry;
    }
    if(gameplayScope.producer==GameplayProducer::UseAction&&originalMarkers&&gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)&&(caller==image+0x35730B||FontEmitCaller(caller))){
        ReticlePacket packet;packet.role=caller==image+0x35730B?ReticlePacket::Role::Pickup:ReticlePacket::Role::PickupPart;packet.player=gameplayScope.player;packet.display=gameplayScope.display;packet.markerVtable=0x7BE844;
        std::uint32_t id=0;if(Read(gameplayScope.display+0x124,id)&&id==6)packet.role=ReticlePacket::Role::PoiTitle;
        if(id==16&&VrInventoryKL2::Enabled()){
            if(packet.role!=ReticlePacket::Role::PickupPart)return 0;
            packet.markerGroup=16;
        }
        const bool qualified=packet.player&&NativeReticleResource(texture,packet)&&NativeReticleGeometry(geometry,packet);
        if(packet.markerGroup==16&&!qualified)return 0;
        const auto entry=originalSpriteEmit(manager,texture,geometry,transform,position,type,flags,extra);
        packet.caller=std::uint32_t(caller-image);NativeHudTraceKL2::Record(0,unsigned(packet.role),qualified?0:1,packet.material[3],packet.header[0],packet.caller,packet.markerVtable);if(qualified)CaptureReticlePacket(entry,packet);return entry;
    }
    const bool keepOriginalAction=gameplayScope.producer==GameplayProducer::ActionMarker&&originalMarkers;
    if(gameplayScope.producer!=GameplayProducer::None&&gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)&&
       !keepOriginalAction&&
       NativeGameplayHudKL2::SkipSprite(gameplayScope.producer,static_cast<std::uint32_t>(caller-image),type)&&
       Read(reinterpret_cast<std::uintptr_t>(manager),vtable)&&vtable==image+0x755484) {
        if(gameplayScope.producer==GameplayProducer::UseAction)++keyboardGlyphSuppressed;
        else if(gameplayScope.producer==GameplayProducer::CrossHair){
            if(nativeReticleEnabled.load(std::memory_order_relaxed)){
                ReticlePacket packet;packet.player=gameplayScope.player;
                if(packet.player&&NativeReticleResource(texture,packet)&&NativeReticleGeometry(geometry,packet)){
                    const auto layer=DualReticle::Layer(static_cast<std::uint32_t>(caller-image));
                    DualReticle::Strip strip;
                    std::uintptr_t otherGun=0;
                    if(layer<4&&originalReticleRightGun&&VrInventoryKL2::Enabled()){
                        const auto inv=VrInventoryKL2::Snapshot();
                        if(inv.held==3){
                            AcquireSRWLockShared(&shapeLock);
                            if(builtShape.Current(inv,gameplayScope.display,NativeWeaponKL2::RecoilSceneGeneration(),GetTickCount())){
                                strip=builtShape.strips[layer];
                                packet.reticleGun=builtShape.guns[inv.primary].address;
                                otherGun=builtShape.guns[1-inv.primary].address;
                            }
                            ReleaseSRWLockShared(&shapeLock);
                        }
                    }
                    const auto entry=originalSpriteEmit(manager,texture,geometry,transform,position,type,flags,extra);
                    if(!CaptureReticlePacket(entry,packet))++reticleRejected;
                    if(strip.count){
                        ReticlePacket alt;alt.player=packet.player;alt.secondary=true;alt.reticleGun=otherGun;
                        const std::uint32_t data[]={strip.count,strip.format,reinterpret_cast<std::uintptr_t>(strip.bytes.data())};
                        if(NativeReticleResource(strip.texture,alt)&&NativeReticleGeometry(data,alt)){
                            const auto second=originalSpriteEmit(manager,strip.texture,data,transform,position,type,flags,extra);
                            if(CaptureReticlePacket(second,alt))++reticleBatches;else ++reticleRejected;
                        }
                    }
                    return entry;
                }
                ++reticleRejected;
            }
            ++reticleSuppressed;
        }else ++actionDirectionSuppressed;
        return 0;
    }
    return originalSpriteEmit(manager,texture,geometry,transform,position,type,flags,extra);
}
void __fastcall DirectionDrawHook(void* display,void*,void* manager,void* state) {
    ++directionCalls;std::uintptr_t player=0;std::uint32_t count=0;
    if(MarkerScene()&&originalMarkers&&LocalDisplay(display,0x7BDC68,player)&&!HudSettings::Visible(HudElements::Item::Compass,gameplayHudVisible))return;
    if(!originalMarkers&&MarkerScene()&&LocalDisplay(display,0x7BDC68,player)) {
        lastDirectionCount=Read(reinterpret_cast<std::uintptr_t>(display)+0x28,count)&&count<=2?count:0;
        ClearMarkers(directionSnapshot);++directionSuppressed;return;
    }
    ClearMarkers(directionSnapshot);
    const auto previous=gameplayScope;
    if(originalMarkers&&MarkerScene()&&LocalDisplay(display,0x7BDC68,player))gameplayScope={GameplayProducer::Direction,reinterpret_cast<std::uintptr_t>(manager),player,reinterpret_cast<std::uintptr_t>(display)};
    struct Restore{GameplayScope old;~Restore(){gameplayScope=old;}} restore{previous};
    originalDirectionDraw(display,manager,state);
}

void __fastcall HitMarkerDrawHook(void* display,void*,void* manager,void* state) {
    ++hitMarkerCalls;
    using namespace NativeHitMarkerKL2Profile;
    std::uint32_t vtable=0,player=0,count=0;
    const auto at=reinterpret_cast<std::uintptr_t>(display);
    if(!Read(at,vtable)||vtable!=image+VtableRva||!Read(at+PlayerOffset,player)||!player||
       !Read(player+CountOffset,count)) {
        ClearMarkers(hitSnapshot);++hitMarkerRejected;originalHitMarkerDraw(display,manager,state);return;
    }
    HudSettings::Seen(HudElements::Item::HitMarkers);
    const auto decision=Decide(vtable==image+VtableRva,count,(hideHitMarkers&&hideHitMarkers())||!HudSettings::Visible(HudElements::Item::HitMarkers,gameplayHudVisible));
    if(decision==Decision::Reject){ClearMarkers(hitSnapshot);++hitMarkerRejected;originalHitMarkerDraw(display,manager,state);return;}
    lastHitMarkerCount=count;hitMarkerItems+=count;
    if(count) {
        float point[3]{};
        if(Read(player+PointsOffset,point)&&std::isfinite(point[0])&&std::isfinite(point[1])&&std::isfinite(point[2])) {
            AcquireSRWLockExclusive(&diagnosticLock);std::memcpy(lastHitMarkerWorld,point,sizeof(point));
            ReleaseSRWLockExclusive(&diagnosticLock);
        }
    }
    if(ReplaceMarkers()) {
        std::uintptr_t local=0;WorldSnapshot next;next.tick=GetTickCount();next.scene=NativeWeaponKL2::RecoilSceneGeneration();next.replaced=true;
        struct Entry {float xyz[3];unsigned char opaque[0x18];float life;unsigned char flags[4];};
        static_assert(sizeof(Entry)==0x2C,"native hit record");std::array<Entry,10> records{};
        SIZE_T got=0;const std::size_t bytes=count*sizeof(Entry);
        if(LocalDisplay(display,VtableRva,local)&&(!bytes||(ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(player+PointsOffset),records.data(),bytes,&got)&&got==bytes))) {
            next.player=local;float duration=.25f;Read(image+0x8E8AD8,duration);
            if(!std::isfinite(duration)||duration<.01f||duration>2.f)duration=.25f;
            if(decision!=Decision::Hide)for(unsigned i=0;i<count;++i) {
                const NativeCameraMath::Vec3 point{records[i].xyz[0],records[i].xyz[1],records[i].xyz[2]};
                if(!NativeCameraMath::Finite(point)||!std::isfinite(records[i].life)||records[i].life<=0)continue;
                const auto color=NativeWorldMarkersKL2::HitColor(records[i].life,duration);
                next.markers[next.count++]={point,color,NativeWorldMarkersKL2::Kind::Hit};
            }
            if(next.scene==NativeWeaponKL2::RecoilSceneGeneration()&&MarkerScene()) {
                AcquireSRWLockExclusive(&worldMarkerLock);hitSnapshot=next;ReleaseSRWLockExclusive(&worldMarkerLock);
                worldMarkerCaptured+=next.count;++hitMarkerSuppressed;return;
            }
        }
        ++worldMarkerRejected;
    }
    ClearMarkers(hitSnapshot);
    if(decision==Decision::Hide){++hitMarkerSuppressed;return;}
    originalHitMarkerDraw(display,manager,state);
}

bool InstallHitMarkers(LogCallback log) {
    using namespace NativeHitMarkerKL2Profile;
    if(hitMarkerInstalled)return true;
    const unsigned char entry[]={0x81,0xEC,0xA8,0,0,0,0x57,0x8B,0xF9,0x8D,0x8C,0x24,0x88,0,0,0};
    const unsigned char exit[]={0x5F,0x81,0xC4,0xA8,0,0,0,0xC2,8,0};
    const unsigned char loop[]={0x8B,0x77,0x10,0xD9,0x47,0x2C,0x81,0xC6,0x78,0x2D,0,0};
    std::uint32_t drawSlot=0,crosshairSlot=0;
    if(!Read(image+VtableRva+8,drawSlot)||drawSlot!=image+DrawRva||
       !Read(image+0x7BDC14+8,crosshairSlot)||crosshairSlot!=image+0x3663A0||
       !Match(DrawRva,entry,sizeof(entry))||!Match(0xFA5A7,exit,sizeof(exit))||
       !Match(0xFA3FA,loop,sizeof(loop))) {
        if(log)log("KL2 ZHitEnemyDisplay signatures differ; native hit-marker drawing retained.");return false;
    }
    void* target=reinterpret_cast<void*>(image+DrawRva);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&HitMarkerDrawHook),
       reinterpret_cast<void**>(&originalHitMarkerDraw))!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalHitMarkerDraw=nullptr;return false;}
    hitMarkerInstalled=true;
    if(log)log("KL2 hit markers: verified ZHitEnemyDisplay-only hook; native world point/lifetime with compact white actual-eye glyph; other HUD retained.");
    return true;
}
bool InstallDirections(LogCallback log) {
    if(directionInstalled)return true;
    const unsigned char draw[]={0x83,0xEC,0x30,0xD9,0xEE,0x56,0xD9,0x54,0x24,0x0C,0x8B,0xF1};
    const unsigned char tail[]={0x5E,0x83,0xC4,0x30,0xC2,8,0};
    std::uint32_t slot=0;
    if(!Match(0x24CFA0,draw,sizeof(draw))||!Match(0x24CFE5,tail,sizeof(tail))||
       !Read(image+0x7BDC70,slot)||slot!=image+0x24CFA0) {
        if(log)log("KL2 world direction markers: native producer signatures differ; native triangles retained.");return false;
    }
    void* target=reinterpret_cast<void*>(image+0x24CFA0);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&DirectionDrawHook),reinterpret_cast<void**>(&originalDirectionDraw))!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalDirectionDraw=nullptr;return false;}
    directionInstalled=true;if(log)log("KL2 ZDirectionDisplay: exact local-player navigation triangles hidden in active VR; no replacement triangle.");return true;
}

// Adapt the already-computed native caption Vec3. Never expose a temporary
// layout pointer, change the shared GUI descriptor, or lock native drawing.
using CaptionFontDraw=std::uintptr_t(__thiscall*)(void*,void*,void*,void*,const float*);
CaptionFontDraw originalCaptionFontDraw=nullptr;
std::atomic<bool> captionPositionInstalled{false};
std::atomic<std::uint64_t> captionPositionCandidates{0},captionPositionShifted{0},captionPositionRejected{0};
std::atomic<std::uint64_t> captionCinematicRaised{0};
std::atomic<float> captionLastDelta{0.f},captionLastInputX{0.f},captionLastOutputX{0.f};
void RecordCaptionOffset(const NativeCaptionKL2::Context& context,float inputX,float outputX){
    ++captionPositionShifted;captionLastDelta=context.delta;
    if(context.lift<0.f)++captionCinematicRaised;
    captionLastInputX=inputX;captionLastOutputX=outputX;
}
extern "C" {
void* KL2CaptionOriginOriginal=nullptr;
[[gnu::used]] void __cdecl KL2CaptionShiftOrigin(std::uintptr_t info,float (*origin)[3]){
    auto& context=NativeCaptionKL2::current;
    if(!context.active||context.info!=info)return;
    ++captionPositionCandidates;
    const float inputX=(*origin)[0];
    if(NativeCaptionKL2::ShiftOrigin(context,info,*origin))RecordCaptionOffset(context,inputX,(*origin)[0]);
    else ++captionPositionRejected;
}
__attribute__((naked)) void KL2CaptionOriginHook(){
    // Native ESI holds CaptionInfo. Preserve the live x87 stack, registers
    // and flags while moving the shared local Vec3 at original ESP+0x54.
    __asm__ volatile("pushfl\n\tpushal\n\tmovl %esp,%ebx\n\t"
        "subl $528,%esp\n\tandl $-16,%esp\n\tfxsave (%esp)\n\t"
        "subl $8,%esp\n\tleal 0x78(%ebx),%eax\n\tpushl %eax\n\tpushl %esi\n\t"
        "call _KL2CaptionShiftOrigin\n\taddl $16,%esp\n\t"
        "fxrstor (%esp)\n\tmovl %ebx,%esp\n\tpopal\n\tpopfl\n\tjmpl *_KL2CaptionOriginOriginal\n\t");
}
}
bool InstallCaptionOrigin(LogCallback log){
    using namespace NativeCaptionKL2;
    if(KL2CaptionOriginOriginal)return true;
    if(!Signature(ReadSpan,image+OriginRva,OriginCopy))return false;
    auto* target=reinterpret_cast<void*>(image+OriginRva);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&KL2CaptionOriginHook),&KL2CaptionOriginOriginal)!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);KL2CaptionOriginOriginal=nullptr;return false;}
    if(log)log("KL2 dialogue captions: the speaker icon, speaker name and lines use the same native caption offset.");
    return true;
}
bool CaptionPosition(void* font,std::uintptr_t caller,const float* position,const void* hook,float (&shifted)[3]){
    const auto& context=NativeCaptionKL2::current;
    if(!context.active||context.originShifted||!captionPositionInstalled.load(std::memory_order_acquire))return false;
    const auto object=reinterpret_cast<std::uintptr_t>(font);
    if(!NativeCaptionKL2::Member(context,object,caller))return false;
    ++captionPositionCandidates;
    std::uint32_t vtable=0,slots[2]{};float source[3]{};
    // A foreign extended draw might retain the input pointer. Pass it the
    // native caller's original argument, with its original lifetime.
    if(!Read(object,vtable)||!NativeCaptionKL2::FontVtable(image,vtable)||
       !ReadSpan(std::uintptr_t(vtable)+NativeCaptionKL2::FontDrawSlot,slots,sizeof(slots))||
       slots[0]!=reinterpret_cast<std::uintptr_t>(hook)||
       slots[1]!=image+NativeCaptionKL2::FontExtendedDrawRva||
       !ReadSpan(reinterpret_cast<std::uintptr_t>(position),source,sizeof(source))||
       !NativeCaptionKL2::Position(context,object,vtable,caller,source,shifted)){
        ++captionPositionRejected;return false;
    }
    RecordCaptionOffset(context,source[0],shifted[0]);
    return true;
}
std::uintptr_t __fastcall CaptionFontDrawHook(void* font,void*,void* manager,void* state,void* matrix,const float* position){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(HideCoverFont(caller-image,font)){++coverRowsSuppressed;return 0;}
    float shifted[3]{};
    return originalCaptionFontDraw(font,manager,state,matrix,
        CaptionPosition(font,caller,position,reinterpret_cast<const void*>(&CaptionFontDrawHook),shifted)?shifted:position);
}
bool InstallCaptionFonts(LogCallback log){
    if(captionPositionInstalled.load(std::memory_order_acquire))return true;
    if(!NativeCaptionKL2::Profile(ReadSpan,image)){
        if(log)log("KL2 caption font profile differs; native dialogue position retained.");return false;
    }
    originalCaptionFontDraw=reinterpret_cast<CaptionFontDraw>(image+NativeCaptionKL2::FontDrawRva);
    const auto replace=[&](unsigned i,bool install){return NativeOriginalView::PublishSlot(
        reinterpret_cast<void**>(image+NativeCaptionKL2::FontVtableRvas[i]+NativeCaptionKL2::FontDrawSlot),
        reinterpret_cast<void*>(originalCaptionFontDraw),reinterpret_cast<void*>(&CaptionFontDrawHook),install);};
    unsigned count=0;
    for(;count<NativeCaptionKL2::FontVtableRvas.size();++count)if(!replace(count,true))break;
    if(count!=NativeCaptionKL2::FontVtableRvas.size()){
        while(count){--count;replace(count,false);}return false;
    }
    captionPositionInstalled.store(true,std::memory_order_release);
    if(log)log("KL2 dialogue captions: use the dialogue layout, inset to the middle and raise the block in stereo cinematics.");
    return true;
}

std::array<HitMarkerDraw,NativeLegacyHudKL2::Entries.size()> legacyOriginals{};
bool legacyInstalled=false;std::atomic<std::uint64_t> legacySuppressed{0};
struct EscapePrompt {std::uintptr_t display=0,player=0;unsigned actions=0;DWORD tick=0;std::uint32_t scene=0;};
SRWLOCK escapeLock=SRWLOCK_INIT;
EscapePrompt escapePrompt;
thread_local unsigned* escapeDrawActions=nullptr;
std::atomic<bool> escapeInputInstalled{false};
unsigned CurrentEscapePrompts(std::uintptr_t player){
    AcquireSRWLockShared(&escapeLock);const auto prompt=escapePrompt;ReleaseSRWLockShared(&escapeLock);
    if(!prompt.actions||!prompt.tick||GetTickCount()-prompt.tick>150||
       prompt.scene!=NativeWeaponKL2::RecoilSceneGeneration()||!MarkerScene())return 0;
    std::uint8_t enabled=0,visible=0;std::uintptr_t owner=0;
    if(!Read(prompt.display+0x24,enabled)||!enabled||!Read(prompt.display+0x28,visible)||!visible||
       !LocalDisplay(reinterpret_cast<void*>(prompt.display),NativeArcadeEscapeKL2::Display,owner)||
       owner!=prompt.player||(player&&player!=owner))return 0;
    return prompt.actions;
}
template<std::size_t Index>void __fastcall LegacyDisplayHook(void* display,void*,void* manager,void* state){
    if constexpr(NativeLegacyHudKL2::Entries[Index].vtable==0x7BE0B0){
        if(originalTutorials&&MarkerScene()&&HideCoverMessage(display)){++legacySuppressed;++coverMessagesSuppressed;return;}
    }
    if constexpr(NativeLegacyHudKL2::Entries[Index].vtable==NativeCaptionKL2::ParentVtableRva){
        HudSettings::Seen(HudElements::Item::Caption);
        const bool scene=captionScene?captionScene():MarkerScene();
        if(scene&&!HudSettings::Visible(HudElements::Item::Caption,gameplayHudVisible))return;
        const auto context=NativeCaptionKL2::Capture(ReadSpan,image,reinterpret_cast<std::uintptr_t>(display),
            captionPositionInstalled.load(std::memory_order_relaxed)&&scene,scene&&captionCutscene&&captionCutscene());
        NativeCaptionKL2::Scope captionScope(context);
        return legacyOriginals[Index](display,manager,state);
    }
    std::uint32_t vt=0;
    if constexpr(NativeLegacyHudKL2::Entries[Index].vtable==0x7BDBE4){
        if(MarkerScene()){HudSettings::Seen(HudElements::Item::Checkpoint);if(!HudSettings::Visible(HudElements::Item::Checkpoint,gameplayHudVisible))return;}
    }
    if(MarkerScene()&&Read(reinterpret_cast<std::uintptr_t>(display),vt)&&
       vt==image+NativeLegacyHudKL2::Entries[Index].vtable&&!NativeLegacyHudKL2::Restored(vt-image,originalMarkers,originalTutorials)&&NativeLegacyHudKL2::Block(vt-image,true)){++legacySuppressed;return;}
    if constexpr(NativeLegacyHudKL2::StaticPanel(NativeLegacyHudKL2::Entries[Index].vtable)||NativeLegacyHudKL2::Entries[Index].vtable==0x7BE0B0){
        if(originalMarkers&&MarkerScene()){
            const auto item=HudElements::Native(NativeLegacyHudKL2::Entries[Index].vtable);
            HudSettings::Seen(item);
            if(!HudSettings::Visible(item,gameplayHudVisible.load(std::memory_order_relaxed)))return;
            std::uintptr_t player=0;
            if(LocalDisplay(display,NativeLegacyHudKL2::Entries[Index].vtable,player)){
                const auto old=gameplayScope;gameplayScope={GameplayProducer::StaticPanel,reinterpret_cast<std::uintptr_t>(manager),player,reinterpret_cast<std::uintptr_t>(display)};
                gameplayScope.markerVtable=NativeLegacyHudKL2::Entries[Index].vtable;
                struct Restore{GameplayScope scope;~Restore(){gameplayScope=scope;}} restore{old};
                if constexpr(NativeLegacyHudKL2::Entries[Index].vtable==NativeArcadeEscapeKL2::Display){
                    if(escapeInputInstalled.load(std::memory_order_acquire)){
                        unsigned actions=0;
                        auto* previous=escapeDrawActions;escapeDrawActions=&actions;
                        legacyOriginals[Index](display,manager,state);
                        escapeDrawActions=previous;
                        AcquireSRWLockExclusive(&escapeLock);
                        escapePrompt={reinterpret_cast<std::uintptr_t>(display),player,actions,GetTickCount(),NativeWeaponKL2::RecoilSceneGeneration()};
                        ReleaseSRWLockExclusive(&escapeLock);
                        return;
                    }
                }
                return legacyOriginals[Index](display,manager,state);
            }
        }
    }
    if constexpr(NativeLegacyHudKL2::Entries[Index].vtable==0x7BDFA4||NativeLegacyHudKL2::Entries[Index].vtable==0x7BE950||NativeLegacyHudKL2::Entries[Index].vtable==0x7BDF6C){
        std::uintptr_t player=0;
        if(originalMarkers&&MarkerScene()&&LocalDisplay(display,NativeLegacyHudKL2::Entries[Index].vtable,player)){
            // The parent also emits world player cards. Gate its screen table
            // per packet, otherwise Partner=always would disappear with Y.
            const auto previous=gameplayScope;gameplayScope={GameplayProducer::ActionMarker,reinterpret_cast<std::uintptr_t>(manager),player,reinterpret_cast<std::uintptr_t>(display)};
            if constexpr(NativeLegacyHudKL2::Entries[Index].vtable==0x7BDF6C)gameplayScope.producer=GameplayProducer::StaticPanel;
            gameplayScope.markerVtable=NativeLegacyHudKL2::Entries[Index].vtable;gameplayScope.state=reinterpret_cast<std::uintptr_t>(state);
            struct Restore{GameplayScope old;~Restore(){gameplayScope=old;}} restore{previous};
            if constexpr(NativeLegacyHudKL2::Entries[Index].vtable==0x7BE950){if(DrawTracker(display,manager,state,legacyOriginals[Index]))return;}
            return legacyOriginals[Index](display,manager,state);
        }
    }
    legacyOriginals[Index](display,manager,state);
}
template<std::size_t... I>auto LegacyDetours(std::index_sequence<I...>){
    return std::array<void*,sizeof...(I)>{{reinterpret_cast<void*>(&LegacyDisplayHook<I>)...}};
}
bool InstallLegacyHud(LogCallback log){
    if(legacyInstalled)return true;
    std::uint32_t save=0;
    if(!Read(image+0x7BEA40,save)||save!=image+0x4BFF80)return false;
    for(const auto& e:NativeLegacyHudKL2::Entries){std::uint32_t init=0,draw=0;
        if(!Read(image+e.vtable+4,init)||init!=image+0x43AB00||!Read(image+e.vtable+e.slot,draw)||draw!=image+e.draw)return false;
    }
    const auto detours=LegacyDetours(std::make_index_sequence<NativeLegacyHudKL2::Entries.size()>{});
    // Route the verified virtual draw slots. Do not detour these 23 method
    // bodies: the Steam build exits 0x8000DEAD during mission loading with
    // that catalog installed even when VR and every suppression are inactive.
    // Publish originals first so a concurrent native draw always has a target.
    for(unsigned i=0;i<detours.size();++i)
        legacyOriginals[i]=reinterpret_cast<HitMarkerDraw>(image+NativeLegacyHudKL2::Entries[i].draw);
    const auto replace=[&](unsigned i,bool install){
        const auto& e=NativeLegacyHudKL2::Entries[i];
        return NativeOriginalView::PublishSlot(reinterpret_cast<void**>(image+e.vtable+e.slot),
            reinterpret_cast<void*>(legacyOriginals[i]),detours[i],install);
    };
    unsigned created=0;
    for(;created<detours.size();++created)
        if(!replace(created,true))break;
    if(created!=detours.size()){
        while(created){--created;replace(created,false);}
        return false;
    }
    const unsigned char trackerDraw[]={0x6A,0xFF,0x68,0x89,0x22,0xAD,0,0x64,0xA1,0,0,0,0};
    const unsigned char trackerCache[]={0xD9,0x44,0x24,0x20,0xD9,0x5E,0xF0};
    const unsigned char trackerEdge[]={0xD9,0x02,0xD8,0x76,0xF4};
    trackerProfile=Match(0x4E2060,trackerDraw,sizeof trackerDraw)&&Match(0x291DF4,trackerCache,sizeof trackerCache)&&Match(0x4E2C5A,trackerEdge,sizeof trackerEdge);
    if(log)log(trackerProfile?"KL2 native tracker: five bounded UI records reprojected from fresh HMD; stock edge glyphs retain world goals and original owner; live tracker/camera untouched.":"KL2 native tracker profile differs; original draw retained.");
    legacyInstalled=true;
    if(InstallCaptionFonts(log)&&!InstallCaptionOrigin(log)&&log)
        log("KL2 dialogue captions: shared origin hook unavailable; using the native font position fallback.");
    if(log)log("KL2 legacy gameplay HUD: legacy native displays follow OriginalMarkers/OriginalTutorials; camera effects filtered; checkpoint and captions preserved in active VR; SavingGame icon, native updates and optional mod HUD retained.");return true;
}

using WeaponFontDraw=std::uintptr_t(__thiscall*)(void*,void*,void*,void*,const float*);
WeaponFontDraw originalWeaponFontDraw=nullptr;
void DrawNativeVault(void* display,void* manager,void* state,std::uintptr_t player){
    // The stock cover update activates row 11 from the CanVault flag (0x10).
    // Draw that row from a local copy. The game never enters cover for a hint.
    constexpr unsigned first=0x90,stride=0x70,count=15,row=11;
    const auto at=reinterpret_cast<std::uintptr_t>(display);
    alignas(16) std::array<unsigned char,0x710> copy;
    if(!manager||!state||!ReadSpan(at,copy.data(),copy.size()))return;
    std::uint32_t sprite=0,handle=0;
    const unsigned selected=first+row*stride;
    std::memcpy(&sprite,copy.data()+selected+4,sizeof sprite);
    ReticlePacket icon;icon.display=at;icon.role=ReticlePacket::Role::Vault;
    if(!sprite||!Read(sprite,handle)||!NativeReticleResource(handle,icon)||
       !NativeReticleGeometry(copy.data()+selected-0x68,icon))return;

    for(unsigned i=0;i<count;++i)copy[first+i*stride]=i==row?1:0;
    // Reuse the stock cover caption and its shadow. Restore the live font
    // objects after the draw has copied their glyphs into native packets.
    struct Caption {void* font=nullptr;std::string saved;};
    std::array<Caption,2> captions;
    using Set=std::uintptr_t(__thiscall*)(void*,const char*);
    const auto set=reinterpret_cast<Set>(image+0x496E50);
    for(unsigned i=0;i<captions.size();++i){
        std::uint32_t font=0,vt=0,setter=0,pool=0;
        if(!Read(at+0x6BC+i*4,font)||!font||!Read(font,vt)||
           (vt!=image+0x7AB45C&&vt!=image+0x7AC554&&vt!=image+0x7AD6BC)||
           !Read(vt+0x244,setter)||(setter!=image+0x496E50&&setter!=reinterpret_cast<std::uintptr_t>(&PoiFontSetHook))||
           !Read(font+0xA4,pool)||(pool&&!NativeTutorialKL2::Text(std::uintptr_t(pool)+12,1024,ReadSpan,captions[i].saved)))break;
        captions[i].font=reinterpret_cast<void*>(font);
    }
    const bool label=captions[0].font&&captions[1].font&&captions[0].font!=captions[1].font;
    copy[0x6B8]=label?1:0;
    copy[0x6B9]=0;
    struct Restore {
        GameplayScope scope;
        const unsigned char* copy;
        bool label;
        Set set;
        const std::array<Caption,2>& captions;
        ~Restore(){
            if(label)for(const auto& caption:captions)set(caption.font,caption.saved.c_str());
            gameplayScope=scope;vaultGuideCopy=copy;
        }
    } restore{gameplayScope,vaultGuideCopy,label,set,captions};
    gameplayScope={GameplayProducer::Cover,reinterpret_cast<std::uintptr_t>(manager),player,at};
    gameplayScope.markerVtable=0x7BE9A0;
    vaultGuideCopy=copy.data();
    if(label)for(const auto& caption:captions)set(caption.font,"B (hold)");
    originalCoverDisplay(copy.data(),manager,state);
    NativeHudTraceKL2::Info(18,"B (hold)");
}
WeaponFontDraw originalFrameDraw=nullptr;
bool frameHooksInstalled=false;
std::uintptr_t __fastcall FrameDrawHook(void* object,void*,void* manager,void* state,void* matrix,const float* position){
    std::uintptr_t owner=0;const bool owned=gameplayScope.player&&gameplayScope.display&&gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)&&
        LocalDisplay(reinterpret_cast<void*>(gameplayScope.display),gameplayScope.producer==GameplayProducer::Weapon?0x7BE8C0:gameplayScope.markerVtable,owner)&&owner==gameplayScope.player;
    if(!owned)return originalFrameDraw(object,manager,state,matrix,position);
    const auto role=gameplayScope.producer==GameplayProducer::Weapon?ReticlePacket::Role::WeaponText:
        gameplayScope.markerVtable==0x7BE77C?ReticlePacket::Role::PoiTitle:
        gameplayScope.producer==GameplayProducer::UseAction?ReticlePacket::Role::PickupPart:ReticlePacket::Role::StaticPanel;
    const auto item=Element(role,gameplayScope.markerVtable);HudSettings::Seen(item);
    NativeHudTraceKL2::Record(4,unsigned(role),0,0,0,0,gameplayScope.markerVtable);
    if(!HudSettings::Visible(item,gameplayHudVisible))return 0;
    return originalFrameDraw(object,manager,state,matrix,position);
}
bool InstallFrames(){
    if(frameHooksInstalled)return true;
    const std::uint32_t tables[]={0x7ACC84,0x7ACECC,0x7AC7B4,0x7ADC44,0x7ADE9C};std::uintptr_t native=0;
    for(auto vt:tables){std::uint32_t slot=0;if(!Read(image+vt+0x1E8,slot)||slot!=image+0x1A6D40)return false;native=slot;}
    originalFrameDraw=reinterpret_cast<WeaponFontDraw>(native);
    std::array<NativeVirtualSlots::Slot,5> slots;
    for(unsigned i=0;i<5;++i)slots[i]={reinterpret_cast<void**>(image+tables[i]+0x1E8),reinterpret_cast<void*>(native),reinterpret_cast<void*>(&FrameDrawHook)};
    frameHooksInstalled=NativeVirtualSlots::Install(slots);return frameHooksInstalled;
}
std::uintptr_t __fastcall WeaponFontDrawHook(void* font,void*,void* manager,void* state,void* matrix,const float* position){
    const auto address=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    float shifted[3]{};
    if(CaptionPosition(font,address,position,reinterpret_cast<const void*>(&WeaponFontDrawHook),shifted))
        return originalWeaponFontDraw(font,manager,state,matrix,shifted);
    const auto priorScope=gameplayScope;TrackerFontSource(font);
    struct RestoreTracker{GameplayScope old;~RestoreTracker(){gameplayScope=old;}} restoreTracker{priorScope};
    // Only the existing original weapon producer's text is withheld. Its exact
    // native icon packet is routed separately; all other fonts keep their draw.
    const auto caller=address-image;
    if(NativeHudTraceKL2::enabled.load(std::memory_order_relaxed)&&gameplayScope.markerVtable==0x7BDF6C){
        const unsigned field=caller==0x1E62FD?20:caller==0x1E6346?21:caller==0x1E68BB?22:0;
        static thread_local std::array<DWORD,3> seen{};
        if(field&&GetTickCount()-seen[field-20]>500){
            seen[field-20]=GetTickCount();std::uint32_t pool=0;std::string text;
            if(Read(reinterpret_cast<std::uintptr_t>(font)+0xA4,pool)&&pool&&NativeTutorialKL2::Text(pool+12,512,ReadSpan,text))NativeHudTraceKL2::Info(field,text);
        }
    }
    std::uint32_t hintFont=0;
    const bool weaponLesson=gameplayScope.producer==GameplayProducer::PlayerInfo&&gameplayScope.player&&
        Read(gameplayScope.display+0x9E4,hintFont)&&hintFont==reinterpret_cast<std::uintptr_t>(font);
    if(weaponLesson&&!ShowWeaponLesson()){++reloadPromptSuppressed;return 0;}
    if(gameplayScope.markerVtable==0x7BE77C){std::uint32_t shadowFont=0;
        gameplayScope.markerBase=Read(gameplayScope.display+0x3C,shadowFont)&&shadowFont==reinterpret_cast<std::uintptr_t>(font);}
    if(gameplayScope.player&&gameplayScope.display){
        auto item=gameplayScope.producer==GameplayProducer::Weapon?HudElements::Item::Weapon:
            gameplayScope.markerVtable==0x7BDF6C&&gameplayScope.markerWorldValid?HudElements::Item::Partner:HudElements::Native(gameplayScope.markerVtable);
        if(item!=HudElements::Item::Count){static thread_local std::array<DWORD,unsigned(HudElements::Item::Count)> last{};
            const auto now=GetTickCount();if(now-last[unsigned(item)]>=500){last[unsigned(item)]=now;std::uint32_t pool=0;std::string text;
                if(Read(reinterpret_cast<std::uintptr_t>(font)+0xA4,pool)&&pool&&NativeTutorialKL2::Text(std::uintptr_t(pool)+12,512,ReadSpan,text))HudSettings::Text(item,text);}
        }
    }
    if(HideCoverFont(caller,font)){++coverRowsSuppressed;return 0;}
    if(originalTutorials&&weaponLesson){
        const bool prior=weaponHintActive;weaponHintActive=true;struct Restore{bool previous;~Restore(){weaponHintActive=previous;}} restore{prior};
        return originalWeaponFontDraw(font,manager,state,matrix,position);
    }
    const bool unusedReturn=caller==0x1EC44D||caller==0x1EC49C||caller==0x1EC515||caller==0x1EC57E;
    if(unusedReturn&&(originalWeaponIcon||originalMarkers)&&gameplayScope.producer==GameplayProducer::Weapon&&gameplayScope.player&&
       gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)){
        if(!originalWeaponIcon||VrInventoryKL2::Enabled())return 0;
        std::uint32_t magazine=0,reserve=0,filled=0,empty=0;Read(gameplayScope.display+0xB8,magazine);Read(gameplayScope.display+0xC8,reserve);Read(gameplayScope.display+0xC0,filled);Read(gameplayScope.display+0xD0,empty);
        if(reinterpret_cast<std::uintptr_t>(font)!=magazine&&reinterpret_cast<std::uintptr_t>(font)!=reserve&&reinterpret_cast<std::uintptr_t>(font)!=filled&&reinterpret_cast<std::uintptr_t>(font)!=empty)return 0;
        const auto previous=weaponTextActive;weaponTextActive=true;struct Restore{bool old;~Restore(){weaponTextActive=old;}} restore{previous};
        return originalWeaponFontDraw(font,manager,state,matrix,position);
    }
    return originalWeaponFontDraw(font,manager,state,matrix,position);
}
bool InstallWeaponFonts(){
    if(weaponFontsInstalled)return true;
    (void)InstallFrames(); // Additional frame classes may differ; native fonts remain independently qualified.
    const unsigned char icon[]={0x6A,0,0x6A,1,0x6A,0x0B};
    const unsigned char geometry[]={0x81,0xC1,0xD8,0,0,0};
    const unsigned char textA[]={0xFF,0xD2,0xD9,0x44,0x24,0x18,0xD8,0xA4,0xBE,0xFC};
    const unsigned char textB[]={0xFF,0xD2,0xD9,0x45,0x40,0x0F,0xB6,0x84,0x37,0xFA};
    const unsigned char textC[]={0xFF,0xD0,0xD9,0x45,0x28,0x8B,0x56,0x0C,0xD9,0x5C};
    const unsigned char charGlyph[]={0x8B,0x52,0x14,0x6A,0,0x6A,1,0x50};
    const unsigned char glyph[]={0x8B,0x52,0x14,0x6A,0,0x6A,1,0x50,0x55};
    const unsigned char coverIcon[]={0x8D,0x46,0x94,0x50,0x8B,0x46,0x0C,0x8B,0,0x50,0xFF,0xD2};
    const unsigned char coverFont[]={0xFF,0xD2,0x8B,0x4E,0x2C,0x8B,1};
    const unsigned char message[]={0x8B,0x46,0x2C,0x05,0xA4,0,0,0,0x8B,0};
    if(!Match(0x1EC7BB,icon,sizeof icon)||!Match(0x1EC7C6,geometry,sizeof geometry)||
       !Match(0x1EC44B,textA,sizeof textA)||!Match(0x1EC49A,textB,sizeof textB)||
       !Match(0x1EC513,textA,sizeof textA)||!Match(0x1EC57C,textC,sizeof textC)||!Match(0x4F7790,glyph,sizeof glyph)||!Match(0x40D73D,charGlyph,sizeof charGlyph)||
       !Match(0x2B6499,coverIcon,sizeof coverIcon)||!Match(0x2B651F,coverFont,sizeof coverFont)||!Match(0xF5C96,message,sizeof message))return false;
    constexpr auto& fonts=NativeCaptionKL2::CharacterVtableRvas;
    std::array<NativeVirtualSlots::Slot,3> slots;
    originalWeaponFontDraw=reinterpret_cast<WeaponFontDraw>(image+0x1A6D40);
    for(unsigned i=0;i<3;++i)slots[i]={reinterpret_cast<void**>(image+fonts[i]+0x1E8),reinterpret_cast<void*>(originalWeaponFontDraw),reinterpret_cast<void*>(&WeaponFontDrawHook)};
    weaponFontsInstalled=NativeVirtualSlots::Install(slots);
    return weaponFontsInstalled;
}

using MarkerTransform=std::uintptr_t(__thiscall*)(void*,NativeCameraMath::Vec3*,void*,unsigned,float);
MarkerTransform originalMarkerTransform=nullptr;
using MarkerToView=std::uintptr_t(__thiscall*)(void*,NativeCameraMath::Vec3*);
MarkerToView originalMarkerToView=nullptr;
using MarkerUiView=std::uintptr_t(__thiscall*)(void*,NativeCameraMath::Vec3*,const float*);
MarkerUiView originalMarkerUiView=nullptr;
std::uintptr_t __fastcall MarkerUiViewHook(void* camera,void*,NativeCameraMath::Vec3* output,const float* input){
    const auto result=originalMarkerUiView(camera,output,input);const auto error=GetLastError();std::uint32_t ownedCamera=0;
    if(gameplayScope.producer==GameplayProducer::ActionMarker&&gameplayScope.markerVtable!=0x7BE950&&gameplayScope.markerWorldValid&&gameplayScope.state&&
       Read(gameplayScope.state+0x14C,ownedCamera)&&ownedCamera==reinterpret_cast<std::uintptr_t>(camera))
        gameplayScope.anchorValid=Read(reinterpret_cast<std::uintptr_t>(output),gameplayScope.nativeAnchor)&&NativeCameraMath::Finite(gameplayScope.nativeAnchor);
    SetLastError(error);return result;
}
using NavigationUpdate=void(__thiscall*)(void*);
NavigationUpdate originalNavigationUpdate=nullptr;
using NavigationProject=std::uintptr_t(__thiscall*)(void*,float*,const NativeCameraMath::Vec3*);
NavigationProject originalNavigationProject=nullptr;
thread_local std::uintptr_t navigationPlayer=0;
std::atomic<ProvideNavigationHead> navigationProvide{nullptr};
bool markerAdaptersInstalled=false;
std::atomic<std::uint64_t> markerWorldCaptured{0},markerWorldDrawn{0},navigationProjected{0},weaponTextDrawn{0},pickupNativeDrawn{0};
std::uintptr_t __fastcall MarkerToViewHook(void* geometry,void*,NativeCameraMath::Vec3* point){
    NativeCameraMath::Vec3 world;std::uint32_t camera=0,root=0;
    const bool owned=originalMarkers&&gameplayScope.producer==GameplayProducer::ActionMarker&&gameplayScope.markerVtable!=0x7BE950&&gameplayScope.player&&
        Read(gameplayScope.player+0xBD0,camera)&&camera&&Read(camera+4,root)&&root==reinterpret_cast<std::uintptr_t>(geometry)&&
        Read(reinterpret_cast<std::uintptr_t>(point),world)&&NativeCameraMath::Finite(world);
    const auto result=originalMarkerToView(geometry,point);const auto error=GetLastError();
    if(owned){
        gameplayScope.markerWorld=world;gameplayScope.markerWorldValid=true;gameplayScope.anchorValid=false;++markerWorldCaptured;
        const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-image;
        const auto provider=navigationProvide.load(std::memory_order_relaxed);
        NativeCameraMath::CameraPose head;
        // These four callers use the vector only to build native HUD artwork.
        // Keep its source centred at radial depth. The paired eye draw uses
        // the retained world point to place every layer of the marker.
        if((caller==0x3B81ED||caller==0x5060A9||caller==0x5066C5||caller==0x1E2D9D)&&provider&&
           provider(gameplayScope.player,head,nullptr)){
            const auto delta=NativeCameraMath::Subtract(world,head.position);
            const float depth=std::sqrt(NativeCameraMath::Dot(delta,delta));
            if(std::isfinite(depth))*point={0,0,std::clamp(depth,6.f,100000.f)};
        }
    }
    SetLastError(error);return result;
}
std::uintptr_t __fastcall MarkerTransformHook(void* display,void*,NativeCameraMath::Vec3* point,void* state,unsigned scale,float size){
    NativeCameraMath::Vec3 world;const bool owned=originalMarkers&&gameplayScope.producer==GameplayProducer::ActionMarker&&gameplayScope.markerVtable!=0x7BE950&&
        gameplayScope.display==reinterpret_cast<std::uintptr_t>(display)&&Read(reinterpret_cast<std::uintptr_t>(point),world)&&NativeCameraMath::Finite(world);
    const auto result=originalMarkerTransform(display,point,state,scale,size);const auto error=GetLastError();
    if(owned){gameplayScope.markerWorld=world;gameplayScope.markerWorldValid=true;gameplayScope.anchorValid=Read(reinterpret_cast<std::uintptr_t>(point),gameplayScope.nativeAnchor)&&NativeCameraMath::Finite(gameplayScope.nativeAnchor);++markerWorldCaptured;}
    SetLastError(error);return result;
}
void __fastcall NavigationUpdateHook(void* display,void*){
    const auto previous=navigationPlayer;navigationPlayer=0;std::uintptr_t player=0;
    if(originalMarkers&&MarkerScene()&&LocalDisplay(display,0x7BDC68,player))navigationPlayer=player;
    struct Restore{std::uintptr_t old;~Restore(){navigationPlayer=old;}} restore{previous};
    originalNavigationUpdate(display);
}
struct NavigationGoal {NativeCameraMath::Vec3 world{};std::uintptr_t player=0;std::uint32_t tick=0,scene=0;};
SRWLOCK navigationLock=SRWLOCK_INIT;std::array<NavigationGoal,3> navigationGoals{};
std::uintptr_t __fastcall NavigationProjectHook(void* player,void*,float* output,const NativeCameraMath::Vec3* point){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-image;
    const bool known=caller==0x1E772||caller==0x1E784||caller==0x478AE9;
    std::uintptr_t local=0;NativeCameraMath::Vec3 world;
    const bool owned=(known||navigationPlayer==reinterpret_cast<std::uintptr_t>(player))&&MarkerScene()&&
        NativeWeaponKL2Ownership::CurrentPlayer(image,ReadSpan,local)&&local==reinterpret_cast<std::uintptr_t>(player)&&
        Read(reinterpret_cast<std::uintptr_t>(point),world)&&NativeCameraMath::Finite(world);
    const auto result=originalNavigationProject(player,output,point);const auto error=GetLastError();
    if(owned){
        if(known){const unsigned slot=caller==0x478AE9?2:caller==0x1E784?1:0;
            AcquireSRWLockExclusive(&navigationLock);navigationGoals[slot]={world,local,GetTickCount(),NativeWeaponKL2::RecoilSceneGeneration()};ReleaseSRWLockExclusive(&navigationLock);}
        NativeCameraMath::CameraPose head;float next[2];const auto provider=navigationProvide.load(std::memory_order_relaxed);
        if(originalMarkers&&provider&&provider(local,head,nullptr)&&NativeInterfaceKL2Math::Navigation(head,world,next)){
            std::memcpy(output,next,sizeof next);++navigationProjected;}
    }
    SetLastError(error);return result;
}
bool PointOfInterestYawInternal(float& yaw){
    if(!MarkerScene())return false;std::uintptr_t local=0;if(!NativeWeaponKL2Ownership::CurrentPlayer(image,ReadSpan,local))return false;
    std::array<NavigationGoal,3> goals;AcquireSRWLockShared(&navigationLock);goals=navigationGoals;ReleaseSRWLockShared(&navigationLock);
    const auto now=GetTickCount();const auto scene=NativeWeaponKL2::RecoilSceneGeneration();NativeCameraMath::CameraPose head;
    const auto provider=navigationProvide.load(std::memory_order_relaxed);if(!provider||!provider(local,head,nullptr))return false;
    for(unsigned slot:{2u,0u,1u}){const auto& goal=goals[slot];float bearing[2];
        if(goal.player==local&&goal.scene==scene&&goal.tick&&now-goal.tick<=200&&NativeInterfaceKL2Math::Navigation(head,goal.world,bearing)){
            yaw=std::atan2(bearing[1],bearing[0]);return std::isfinite(yaw);}}
    return false;
}
bool poiInstalled=false;
using PoiUpdate=void(__thiscall*)(void*);PoiUpdate originalPoiUpdate=nullptr;
HitMarkerDraw originalPoiDraw=nullptr;
using PoiFontSet=std::uintptr_t(__thiscall*)(void*,const char*);PoiFontSet originalPoiFontSet=nullptr;
using UseActionLabel=void(__thiscall*)(void*);
using UseActionFormat=std::uintptr_t(__thiscall*)(void*,void*,const char*,unsigned,int);
UseActionLabel originalUseActionLabel=nullptr;
UseActionFormat originalUseActionFormat=nullptr;
struct UseLabel {bool active=false,shield=false,recovery=false,weaponPickup=false;};
thread_local UseLabel useLabel;
void __fastcall UseActionLabelHook(void* display,void*){
    struct Restore{UseLabel previous;~Restore(){useLabel=previous;}} restore{useLabel};
    useLabel={};
    std::uintptr_t player=0;std::uint32_t id=0;
    if(originalMarkers&&MarkerScene()&&LocalDisplay(display,0x7BE844,player)&&
       Read(reinterpret_cast<std::uintptr_t>(display)+0x124,id)&&id&&id<=28)
        useLabel={true,id==11||gameplayHudHumanShield.load(std::memory_order_relaxed),id==12||id==13,id==16};
    originalUseActionLabel(display);
}
std::uintptr_t __fastcall UseActionFormatHook(void* formatter,void*,void* output,const char* text,unsigned flags,int player){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-image;
    const unsigned escapeAction=NativeArcadeEscapeKL2::FormatAction(caller);
    if(escapeDrawActions&&escapeAction){
        *escapeDrawActions|=escapeAction;
        const auto error=GetLastError();
        std::string source,label;bool adapted=false;
        try{
            adapted=NativeTutorialKL2::Text(reinterpret_cast<std::uintptr_t>(text),512,ReadSpan,source)&&
                NativeArcadeEscapeKL2::Label(source,escapeAction,label);
        }catch(...){}
        SetLastError(error);
        if(adapted)return originalUseActionFormat(formatter,output,label.c_str(),flags,player);
    }
    if(useLabel.active&&caller==0x6ED0F){
        if(useLabel.weaponPickup&&VrInventoryKL2::Enabled())
            return originalUseActionFormat(formatter,output,"Grip",flags,player);
        const auto error=GetLastError();
        std::string source,label;bool adapted=false;
        try{
            adapted=NativeTutorialKL2::Text(reinterpret_cast<std::uintptr_t>(text),512,ReadSpan,source)&&
                NativeTutorialKL2Text::Utf8(source,true)&&NativeTutorialKL2Text::ContextActionLabel(source,label,
                    useLabel.shield,useLabel.recovery,VrInventoryKL2::Enabled(),useLabel.weaponPickup);
            if(adapted)HudSettings::Text(HudElements::Item::Pickup,label);
        }catch(...){}
        SetLastError(error);
        if(adapted)return originalUseActionFormat(formatter,output,label.c_str(),flags,player);
    }
    return originalUseActionFormat(formatter,output,text,flags,player);
}
bool PoiMember(std::uintptr_t display,std::uintptr_t font){
    std::uintptr_t local=0;std::uint32_t member=0;
    return display&&LocalDisplay(reinterpret_cast<void*>(display),0x7BE77C,local)&&
        ((Read(display+0x38,member)&&member==font)||(Read(display+0x3C,member)&&member==font));
}
bool PoiLabel(std::string_view source,std::string& result){
    constexpr std::string_view key="{HoldPointOfInterest}",mark="\xEE\x84\x80";
    std::size_t start=0;
    if(source.substr(0,key.size())==key)start=key.size();
    else if(source.substr(0,mark.size())==mark){const auto end=source.find(mark,mark.size());if(end==source.npos)return false;start=end+mark.size();}
    else return false;
    while(start<source.size()&&source[start]==' ')++start;
    if(start==source.size())return false;result="Y (hold) ";result+=source.substr(start);return true;
}
std::uintptr_t __fastcall PoiFontSetHook(void* font,void*,const char* text){
    std::string source,label;
    if(originalMarkers&&PoiMember(pointDisplay.load(),reinterpret_cast<std::uintptr_t>(font))&&
       NativeTutorialKL2::Text(reinterpret_cast<std::uintptr_t>(text),512,ReadSpan,source)&&PoiLabel(source,label))
        {HudSettings::Text(HudElements::Item::Poi,label);return originalPoiFontSet(font,label.c_str());} // Qualified setter copies into its own ZString.
    return originalPoiFontSet(font,text);
}
bool GeometryWorldPoint(std::uintptr_t target,NativeCameraMath::Vec3& world){
    std::uint32_t node=0;if(!Read(target+4,node)||!node)return false;NativeCameraMath::Vec3 p{};
    std::array<std::uint32_t,32> visited{};
    for(unsigned depth=0;depth<visited.size();++depth){
        for(unsigned i=0;i<depth;++i)if(visited[i]==node)return false;visited[depth]=node;
        float m[12];std::uint32_t parent=0,after=0;
        if(!ReadSpan(node,m,sizeof m)||!Read(node+0x50,parent))return false;
        for(float f:m)if(!std::isfinite(f))return false;
        p={p.x*m[6]+p.y*m[3]+p.z*m[0]+m[9],p.x*m[7]+p.y*m[4]+p.z*m[1]+m[10],p.x*m[8]+p.y*m[5]+p.z*m[2]+m[11]};
        if(!Read(node+0x50,after)||parent!=after||!NativeCameraMath::Finite(p))return false;
        if(!parent){world=p;return true;}node=parent;
    }return false;
}
// A single native draw over a bounded UI copy. The original tracker, game
// camera, character and physics stay untouched. All queued sprite descriptors
// are copied by the native emitter before this stack frame goes away.
struct TrackerFrame {
    alignas(16) std::array<unsigned char,0x680> bytes{};
    struct Record {NativeCameraMath::Vec3 world{},position{},anchor{};std::uintptr_t entity=0,font=0;bool valid=false,eligible=false;};
    std::array<Record,5> records{};std::uintptr_t named=0;float aspect=1;
};
thread_local TrackerFrame* trackerFrame=nullptr;
void SelectTrackerRecord(const TrackerFrame::Record& record,bool arrow){
    gameplayScope.markerWorld=record.world;gameplayScope.markerWorldValid=record.valid;
    gameplayScope.nativeAnchor=record.anchor;gameplayScope.anchorValid=record.valid&&!arrow;gameplayScope.trackerArrow=arrow;
    gameplayScope.markerGroup=record.entity;gameplayScope.markerBase=false;
}
bool TrackerSpriteSource(const void* geometry,std::uintptr_t caller){
    if(!trackerFrame||gameplayScope.markerVtable!=0x7BE950)return true;
    if(FontEmitCaller(caller))return gameplayScope.markerWorldValid;
    gameplayScope.markerWorldValid=false;gameplayScope.anchorValid=false;gameplayScope.trackerArrow=false;
    const auto start=reinterpret_cast<std::uintptr_t>(trackerFrame->bytes.data()),at=reinterpret_cast<std::uintptr_t>(geometry);
    for(unsigned i=0;i<5;++i)for(unsigned offset:{4u,0x38u,0x6Cu})if(at==start+0x28+i*0x110+offset){
        SelectTrackerRecord(trackerFrame->records[i],false);gameplayScope.markerBase=offset==4;return gameplayScope.markerWorldValid;}
    // Exact stock right/left/down/up triangle geometry. Several native goals
    // may share one edge; favour the current named POI used by Hold Y.
    const unsigned offsets[]={0x614,0x5E0,0x578,0x5AC};
    for(unsigned side=0;side<4;++side)if(at==start+offsets[side]){
        const TrackerFrame::Record* selected=nullptr;
        for(const auto& record:trackerFrame->records){const auto& p=record.position;
            if(!record.valid||!record.eligible||(std::fabs(p.x)<=1&&std::fabs(p.y)<=1))continue;
            const unsigned edge=std::fabs(p.x)>=std::fabs(p.y)*trackerFrame->aspect?(p.x>0?0:1):(p.y>0?3:2);
            if(edge==side&&(!selected||selected->entity!=trackerFrame->named))selected=&record;
        }
        if(selected)SelectTrackerRecord(*selected,true);return gameplayScope.markerWorldValid;
    }
    return false;
}
void TrackerFontSource(void* font){
    if(!trackerFrame||gameplayScope.markerVtable!=0x7BE950)return;
    gameplayScope.markerWorldValid=false;gameplayScope.anchorValid=false;gameplayScope.trackerArrow=false;
    for(const auto& record:trackerFrame->records)if(record.valid&&record.font&&record.font==reinterpret_cast<std::uintptr_t>(font)){SelectTrackerRecord(record,false);break;}
}
bool DrawTracker(void* display,void* manager,void* state,HitMarkerDraw original){
    if(!trackerProfile||trackerFrame)return false;
    NativeCameraMath::CameraPose head;float projection[16];const auto provider=navigationProvide.load(std::memory_order_relaxed);
    if(!provider||!provider(gameplayScope.player,head,projection))return false;
    TrackerFrame next;const auto source=reinterpret_cast<std::uintptr_t>(display);
    if(!ReadSpan(source,next.bytes.data(),next.bytes.size()))return false;
    const auto get=[&](unsigned offset,auto& value){std::memcpy(&value,next.bytes.data()+offset,sizeof value);};
    const auto put=[&](unsigned offset,const auto& value){std::memcpy(next.bytes.data()+offset,&value,sizeof value);};
    std::uint32_t layout=0,gd=0,named=0;float width=0,height=0;NativeCameraMath::Vec3 canvas;get(0xC,layout);
    if(!layout||!Read(layout+0x24,width)||!Read(layout+0x28,height)||!std::isfinite(width)||!std::isfinite(height)||width<=0||height<=0)return false;
    next.aspect=width/height;if(!std::isfinite(next.aspect)||next.aspect<.1f||next.aspect>10)return false;
    if(!Read(layout,canvas)||!NativeCameraMath::Finite(canvas)||std::fabs(canvas.x)<1e-5f||std::fabs(canvas.y)<1e-5f||canvas.z<=0)return false;
    if(Read(image+0x9D265C,gd)&&gd&&Read(gd+0x158C,named))next.named=named;
    unsigned count=0;
    for(unsigned i=0;i<5;++i){const unsigned offset=0x28+i*0x110;auto& record=next.records[i];std::uint32_t entity=0,font=0,type=0;
        get(offset,entity);get(offset+0xEC,font);get(offset+0x10C,type);record.entity=entity;record.font=font;
        if(!entity)continue;
        record.valid=GeometryWorldPoint(entity,record.world)&&NativeInterfaceKL2Math::TrackerPosition(head,projection,record.world,record.position);
        if(!record.valid){put(offset,std::uint32_t(0));continue;}
        // Native4E2107..2152 multiplies cached NDC by (-2*canvas.x,
        // -2*canvas.y,1). It is NOT already clip space. Every part of the
        // native icon/text group must cancel this same model-space anchor.
        record.anchor={-2*canvas.x*record.position.x,-2*canvas.y*record.position.y,record.position.z};
        if(entity==next.named){AcquireSRWLockExclusive(&navigationLock);navigationGoals[2]={record.world,gameplayScope.player,GetTickCount(),NativeWeaponKL2::RecoilSceneGeneration()};ReleaseSRWLockExclusive(&navigationLock);}
        float distance=0,minimum=0,maximum=0;get(offset+0xF0,distance);get(offset+0xF4,minimum);get(offset+0xF8,maximum);
        record.eligible=type==8||type==9||type==10||(std::isfinite(distance)&&std::isfinite(minimum)&&std::isfinite(maximum)&&distance>=minimum&&(maximum<=0||distance<maximum));
        put(offset+0xFC,record.position);++count;
    }
    // Rebase only the nineteen proved embedded compact geometry headers.
    // Font/resource/entity pointers still refer to the live native owners.
    const auto rebase=[&](unsigned offset){std::uint32_t payload=0,countQuads=0;get(offset,countQuads);get(offset+8,payload);
        if(countQuads!=1||payload!=source+offset+12)return false;
        put(offset+8,std::uint32_t(reinterpret_cast<std::uintptr_t>(next.bytes.data())+offset+12));return true;};
    for(unsigned i=0;i<5;++i)for(unsigned offset:{4u,0x38u,0x6Cu})if(!rebase(0x28+i*0x110+offset))return false;
    for(unsigned offset:{0x578u,0x5ACu,0x5E0u,0x614u})if(!rebase(offset))return false;
    const auto previous=trackerFrame;const auto previousScope=gameplayScope;trackerFrame=&next;
    struct Restore{TrackerFrame* old;GameplayScope scope;~Restore(){trackerFrame=old;gameplayScope=scope;}} restore{previous,previousScope};
    // Keep the real display as packet owner; the temporary address must never
    // become a deferred owner identity or survive through a borrowed packet.
    gameplayScope.markerWorldValid=false;gameplayScope.anchorValid=false;
    original(next.bytes.data(),manager,state);navigationProjected.fetch_add(count,std::memory_order_relaxed);return true;
}
void __fastcall PoiUpdateHook(void* display,void*){
    std::uintptr_t local=0;const bool owned=LocalDisplay(display,0x7BE77C,local);
    if(owned)pointDisplay=reinterpret_cast<std::uintptr_t>(display);
    originalPoiUpdate(display);
    std::uintptr_t after=0;
    if(!owned||!MarkerScene()||!LocalDisplay(display,0x7BE77C,after)||after!=local)return;
    using Target=std::uintptr_t(__thiscall*)(void*);
    // The native ItemNanny look helper17DD40 selects gd+158C for scripted
    // areas. Its fallback2B3630 selects the partner in ordinary gameplay.
    std::uint32_t gd=0,named=0;std::uintptr_t target=0;
    if(Read(image+0x9D265C,gd)&&gd)Read(gd+0x158C,named);
    target=named?named:reinterpret_cast<Target>(image+0x2B3630)(display);NativeCameraMath::Vec3 world;
    if(target&&GeometryWorldPoint(target,world)){
        AcquireSRWLockExclusive(&navigationLock);navigationGoals[2]={world,local,GetTickCount(),NativeWeaponKL2::RecoilSceneGeneration()};ReleaseSRWLockExclusive(&navigationLock);}
}
void __fastcall PoiDrawHook(void* display,void*,void* manager,void* state){
    std::uintptr_t local=0;std::uint8_t visible=0;
    const auto at=reinterpret_cast<std::uintptr_t>(display);
    const bool owned=originalMarkers&&MarkerScene()&&LocalDisplay(display,0x7BE77C,local);
    const auto outer=gameplayScope;
    if(owned){gameplayScope={GameplayProducer::UseAction,reinterpret_cast<std::uintptr_t>(manager),local,at};gameplayScope.markerVtable=0x7BE77C;}
    struct RestoreOuter{GameplayScope old;~RestoreOuter(){gameplayScope=old;}} restoreOuter{outer};
    const auto nativeTextBefore=poiNativeTextPackets;originalPoiDraw(display,manager,state);
    if(!owned||!Read(at+0x24,visible)||!visible||poiNativeTextPackets!=nativeTextBefore)return;
    pointDisplay=at;float position[3],matrix[12];if(!ReadSpan(at+0x14,position,sizeof position))return;
    for(float f:position)if(!std::isfinite(f))return;
    using Identity=void(__thiscall*)(float*);reinterpret_cast<Identity>(image+0x3F07A0)(matrix);
    using FontDraw=std::uintptr_t(__thiscall*)(void*,void*,void*,void*,const float*);
    // Draw the already laid-out native title and shadow through the same path
    // as the game's other HUD fonts; no replacement artwork or font atlas.
    const auto prior=gameplayScope;gameplayScope={GameplayProducer::UseAction,reinterpret_cast<std::uintptr_t>(manager),local,at};
    gameplayScope.markerVtable=0x7BE77C;
    struct Restore{GameplayScope old;~Restore(){gameplayScope=old;}} restore{prior};
    for(unsigned offset:{0x3Cu,0x38u}){std::uint32_t font=0,vt=0,extended=0,pool=0;std::string text,label;
        gameplayScope.markerBase=offset==0x3Cu;
        if(!Read(at+offset,font)||!font||!Read(font,vt)||(vt!=image+0x7AB45C&&vt!=image+0x7AC554&&vt!=image+0x7AD6BC)||
           !Read(vt+0x1EC,extended)||extended!=image+0x115BD0||!Read(font+0xA4,pool)||
           !NativeTutorialKL2::Text(pool+12,512,ReadSpan,text)||text.empty())continue;
        NativeHudTraceKL2::Info(offset==0x38?16:17,text);
        if(PoiLabel(text,label))originalPoiFontSet(reinterpret_cast<void*>(font),label.c_str());
        reinterpret_cast<FontDraw>(image+0x1A6D40)(reinterpret_cast<void*>(font),manager,state,matrix,position);
    }
}
bool InstallPoi(){
    if(poiInstalled)return true;
    std::uint32_t value=0;
    const unsigned char identity[]={0xD9,0xE8,0xD9,0x51,0x18,0xD9,0xEE,0xD9,0x51,0x1C,0xD9,0x51};
    const unsigned char setter[]={0x53,0x8B,0x5C,0x24,8,0x56,0x8B,0xF1};
    const unsigned char named[]={0x8B,0xB0,0x8C,0x15,0,0};
    const unsigned char target[]={0x56,0x8B,0xF1,0x8B,0x0D};
    if(!Read(image+0x7BE77C+8,value)||value!=image+0x316640||!Read(image+0x7BE77C+0x14,value)||value!=image+0x35990||
       !Match(0x496E50,setter,sizeof setter)||!Match(0x2B3630,target,sizeof target)||!Match(0x17DD49,named,sizeof named)||!Match(0x3F07A0,identity,sizeof identity))return false;
    originalPoiDraw=reinterpret_cast<HitMarkerDraw>(image+0x316640);originalPoiUpdate=reinterpret_cast<PoiUpdate>(image+0x35990);originalPoiFontSet=reinterpret_cast<PoiFontSet>(image+0x496E50);
    std::array<NativeVirtualSlots::Slot,5> slots{{
        {reinterpret_cast<void**>(image+0x7BE77C+8),reinterpret_cast<void*>(originalPoiDraw),reinterpret_cast<void*>(&PoiDrawHook)},
        {reinterpret_cast<void**>(image+0x7BE77C+0x14),reinterpret_cast<void*>(originalPoiUpdate),reinterpret_cast<void*>(&PoiUpdateHook)}}};
    const unsigned fonts[]={0x7AB45C,0x7AC554,0x7AD6BC};
    for(unsigned i=0;i<3;++i){if(!Read(image+fonts[i]+0x244,value)||value!=image+0x496E50)return false;
        slots[i+2]={reinterpret_cast<void**>(image+fonts[i]+0x244),reinterpret_cast<void*>(originalPoiFontSet),reinterpret_cast<void*>(&PoiFontSetHook)};}
    poiInstalled=NativeVirtualSlots::Install(slots);return poiInstalled;
}
bool InstallUseActionLabel(){
    const unsigned char refresh[]={0x6A,0xFF,0x68,0xE8,0x13,0xAD,0,0x64,0xA1};
    const unsigned char format[]={0x6A,0xFF,0x68,0x10,0x3B,0xAC,0,0x64,0xA1};
    const unsigned char call[]={0xE8,0x11,0xCC,0x34,0,0x8B,0x4E,0x28};
    std::uint32_t slot=0;
    if(!Read(image+0x7BE844+0x24,slot)||slot!=image+0x6EC60||
       !Match(0x6EC60,refresh,sizeof refresh)||!Match(0x3BB920,format,sizeof format)||!Match(0x6ED0A,call,sizeof call))return false;
    originalUseActionLabel=reinterpret_cast<UseActionLabel>(image+0x6EC60);
    const NativeVirtualSlots::Slot update{reinterpret_cast<void**>(image+0x7BE844+0x24),
        reinterpret_cast<void*>(originalUseActionLabel),reinterpret_cast<void*>(&UseActionLabelHook)};
    auto* formatAt=reinterpret_cast<void*>(image+0x3BB920);
    if(MH_CreateHook(formatAt,reinterpret_cast<void*>(&UseActionFormatHook),reinterpret_cast<void**>(&originalUseActionFormat))!=MH_OK)return false;
    if(MH_EnableHook(formatAt)!=MH_OK){MH_RemoveHook(formatAt);return false;}
    if(!NativeVirtualSlots::Install(std::array<NativeVirtualSlots::Slot,1>{{update}})){
        MH_DisableHook(formatAt);MH_RemoveHook(formatAt);return false;
    }
    return true;
}
using ReadEscapeAction=bool(__thiscall*)(void*);
ReadEscapeAction originalReadEscapeAction=nullptr;
bool __fastcall ReadEscapeActionHook(void* action,void*){
    using namespace NativeArcadeEscapeKL2;
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-image;
    const unsigned requested=InputAction(caller);
    if(requested&&(VRBridge::ReadEscapeActions()&requested)){
        const auto input=reinterpret_cast<std::uintptr_t>(action)-(requested==Share?0x260:0x26C);
        std::uint32_t vt=0,owner=0,flags=0;
        if(Read(input,vt)&&vt==image+0x7B7D0C&&Read(input+8,owner)&&owner&&
           (CurrentEscapePrompts(owner)&requested)&&Read(owner+0xED0,flags)&&!(flags&0x80))return true;
    }
    return originalReadEscapeAction(action);
}
bool InstallEscapeActions(){
    using namespace NativeArcadeEscapeKL2;
    const unsigned char readAction[]={0x51,0x57,0x8B,0xF9,0x8B,0x0D,0x84,0xB9,0xDD,0};
    const unsigned char shareInput[]={0x8D,0x8E,0x60,2,0,0,0xE8,0xD7,0x7E,0xFF,0xFF,0x84,0xC0};
    const unsigned char holdInput[]={0x8D,0x8E,0x6C,2,0,0,0xE8,0xA7,0x7E,0xFF,0xFF,0x84,0xC0};
    const unsigned char shareFormat[]={0xE8,0x7C,0x37,0x1E,0,0x8B,0x4B,0x3C};
    const unsigned char holdFormat[]={0xE8,0x9B,0x36,0x1E,0,0x8B,0x4B,0x4C};
    const unsigned char promptGate[]={0x8A,0x43,0x24,0x84,0xC0,0x0F,0x84,0x29,5,0,0,0x80,0x7B,0x28,0};
    std::uint32_t slot=0;
    if(!Read(image+0x7B7D0C+0x1C,slot)||slot!=image+0x844E0||
       !Match(ReadAction,readAction,sizeof readAction)||!Match(0x1FC42E,shareInput,sizeof shareInput)||
       !Match(0x1FC45E,holdInput,sizeof holdInput)||!Match(0x1D819F,shareFormat,sizeof shareFormat)||
       !Match(0x1D8280,holdFormat,sizeof holdFormat)||!Match(0x1D7E4F,promptGate,sizeof promptGate))return false;
    auto* target=reinterpret_cast<void*>(image+ReadAction);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&ReadEscapeActionHook),reinterpret_cast<void**>(&originalReadEscapeAction))!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return false;}
    escapeInputInstalled.store(true,std::memory_order_release);
    return true;
}
// Arcade overhead names/money// Arcade overhead names/money are emitted by the per-player record helper,
// inside FAPlayerList. Scope only that record, never its screen scoreboard.
using PlayerCardDraw=std::uintptr_t(__thiscall*)(void*,void*,void*,void*,void*,void*);
PlayerCardDraw originalPlayerCardDraw=nullptr;
std::uintptr_t __fastcall PlayerCardDrawHook(void* card,void*,void* localPlayer,void* target,void* manager,void* state,void* layout){
    const auto previous=gameplayScope;
    const bool owned=originalMarkers&&(gameplayScope.producer==GameplayProducer::ActionMarker||gameplayScope.producer==GameplayProducer::StaticPanel)&&gameplayScope.markerVtable==0x7BDF6C&&
        gameplayScope.player==reinterpret_cast<std::uintptr_t>(localPlayer)&&gameplayScope.manager==reinterpret_cast<std::uintptr_t>(manager)&&
        reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))==image+0x1E621C;
    if(owned){gameplayScope.producer=GameplayProducer::ActionMarker;gameplayScope.markerWorldValid=false;gameplayScope.anchorValid=false;gameplayScope.state=reinterpret_cast<std::uintptr_t>(state);gameplayScope.markerGroup=reinterpret_cast<std::uintptr_t>(target);}
    struct Restore{GameplayScope old;~Restore(){gameplayScope=old;}} restore{previous};
    return originalPlayerCardDraw(card,localPlayer,target,manager,state,layout);
}
bool InstallMarkerAdapters(){
    if(markerAdaptersInstalled)return true;
    const unsigned char card[]={0x83,0xEC,0x68,0x53,0x8B,0xD9,0x80,0x7B,0x40,0};
    const unsigned char transform[]={0x83,0xEC,8,0x56,0x8B,0xF1,0x8B,0x46,0x10};
    const unsigned char project[]={0x83,0xEC,0x78,0x56,0x8B,0xF1,0x8B,6};
    const unsigned char update[]={0x83,0xEC,8,0x56,0x57,0x8B,0xF1};
    const unsigned char toView[]={0x56,0x8B,0xF1,0x8B,0x4E,0x50,0x85,0xC9};
    std::uint32_t slot=0;
    if(!Match(0x3B8150,card,sizeof card)||!Match(0x1E2D80,transform,sizeof transform)||!Match(0x2CDA0,project,sizeof project)||!Match(0x157540,update,sizeof update)||!Match(0x473DD0,toView,sizeof toView)||
       !Read(image+0x7BDC68+0x14,slot)||slot!=image+0x157540||!Read(image+0x79BEB4+0x240,slot)||slot!=image+0x1DC0)return false;
    originalNavigationUpdate=reinterpret_cast<NavigationUpdate>(image+0x157540);
    auto* transformAt=reinterpret_cast<void*>(image+0x1E2D80);auto* projectAt=reinterpret_cast<void*>(image+0x2CDA0);
    if(MH_CreateHook(transformAt,reinterpret_cast<void*>(&MarkerTransformHook),reinterpret_cast<void**>(&originalMarkerTransform))!=MH_OK)return false;
    if(MH_CreateHook(projectAt,reinterpret_cast<void*>(&NavigationProjectHook),reinterpret_cast<void**>(&originalNavigationProject))!=MH_OK){MH_RemoveHook(transformAt);return false;}
    auto* viewAt=reinterpret_cast<void*>(image+0x473DD0);
    if(MH_CreateHook(viewAt,reinterpret_cast<void*>(&MarkerToViewHook),reinterpret_cast<void**>(&originalMarkerToView))!=MH_OK){MH_RemoveHook(transformAt);MH_RemoveHook(projectAt);return false;}
    auto* cardAt=reinterpret_cast<void*>(image+0x3B8150);
    if(MH_CreateHook(cardAt,reinterpret_cast<void*>(&PlayerCardDrawHook),reinterpret_cast<void**>(&originalPlayerCardDraw))!=MH_OK){MH_RemoveHook(transformAt);MH_RemoveHook(projectAt);MH_RemoveHook(viewAt);return false;}
    const NativeVirtualSlots::Slot dataSlot{reinterpret_cast<void**>(image+0x7BDC68+0x14),reinterpret_cast<void*>(originalNavigationUpdate),reinterpret_cast<void*>(&NavigationUpdateHook)};
    originalMarkerUiView=reinterpret_cast<MarkerUiView>(image+0x1DC0);
    const NativeVirtualSlots::Slot uiSlot{reinterpret_cast<void**>(image+0x79BEB4+0x240),reinterpret_cast<void*>(originalMarkerUiView),reinterpret_cast<void*>(&MarkerUiViewHook)};
    if(MH_EnableHook(transformAt)!=MH_OK||MH_EnableHook(projectAt)!=MH_OK||MH_EnableHook(viewAt)!=MH_OK||MH_EnableHook(cardAt)!=MH_OK||!NativeVirtualSlots::Install(std::array<NativeVirtualSlots::Slot,2>{{dataSlot,uiSlot}})){
        MH_DisableHook(transformAt);MH_DisableHook(projectAt);MH_DisableHook(viewAt);MH_DisableHook(cardAt);MH_RemoveHook(cardAt);MH_RemoveHook(transformAt);MH_RemoveHook(projectAt);MH_RemoveHook(viewAt);return false;}
    markerAdaptersInstalled=true;return true;
}

bool InstallGameplayHud(LogCallback log) {
    if(gameplayHudInstalled)return true;
    NativeHudTraceKL2::Initialize(reinterpret_cast<const void*>(&InstallGameplayHud));
    HudSettings::Initialize(reinterpret_cast<const void*>(&InstallGameplayHud));
    const unsigned char weapon[]={0x83,0xEC,0x5C,0x56,0x8B,0xF1,0x80,0x7E,0x24,0};
    const unsigned char use[]={0x83,0xEC,0x54,0x56,0x8B,0xF1,0x80,0xBE,0x38,1,0,0,0};
    const unsigned char playerInfo[]={0x83,0xEC,0x68,0x53,0x55,0x56,0x8B,0xD9,0x57};
    const unsigned char cover[]={0x83,0xEC,0x48,0x53,0x55,0x56,0x57,0x8B,0xF9};
    const unsigned char action[]={0x81,0xEC,0xA8,0,0,0,0x56,0x8B,0xF1,0x8B,0x46,0x10};
    const unsigned char emit[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x83,0xEC,0x44,0x53,0x56,0x8B,0x75,8};
    const unsigned char emitTail[]={0x5F,0x8B,0xC6,0x5E,0x5B,0x8B,0xE5,0x5D,0xC2,0x1C,0};
    const unsigned char crosshair[]={0x81,0xEC,0x84,0,0,0,0x55,0x8B,0xAC,0x24,0x8C,0,0,0,0x57,0x8B,0xF9};
    const unsigned char magazine[]={0x8B,0x81,0xDC,0,0,0,0x35,0xEB,0xBE,0xEB,0xBE,0xC3};
    const unsigned char reserve[]={0x8B,0x86,0xE0,0,0,0,0x35,0xEB,0xBE,0xEB,0xBE,0x5E,0xC2,4,0};
    const unsigned char locate[]={0xFF,0xD0,0xC6,0x86,0xF0,9,0,0,1};
    const unsigned char spriteDraw[]={0x81,0xEC,0x38,1,0,0,0x8B,0x41,4,0x53,0x55,0x56,0x8B,0x71,0x0C};
    const unsigned char crosshairUpdate[]={0xD9,0xEE,0x83,0xEC,0x34,0x53,0x55,0x56,0x8B,0xF1,0xD8,0x9E,0xA4,8,0,0};
    const unsigned char crosshairUpdateTail[]={0x5F,0x5E,0x5D,0x5B,0x83,0xC4,0x34,0xC3};
    const unsigned char eligibility[]={0x53,0x56,0x8B,0xF1,0x8B,0x4E,0x10,0xE8,0x74,0x67,0xFC,0xFF,0x8B,0x10};
    const unsigned char eligibilityCaller[]={0xE8,0x9D,0xA0,0xFB,0xFF,0x84,0xC0,0x75,0x10,0x33,0xED,0x89,0xAE,0xA0,7,0,0,0x89,0xAE,0xA4,7,0,0,0xEB,2,0x33,0xED};
    const unsigned char maskGetter[]={0x8B,0x81,0x1C,2,0,0,0xC3};
    std::uint32_t crosshairUpdateSlot=0;
    if(!Match(0x4E9720,crosshairUpdate,sizeof(crosshairUpdate))||!Match(0x4EA161,crosshairUpdateTail,sizeof(crosshairUpdateTail))||
       !Match(0x4A39B0,eligibility,sizeof(eligibility))||!Match(0x4E990E,eligibilityCaller,sizeof(eligibilityCaller))||
       !Match(0x2B5160,maskGetter,sizeof(maskGetter))||!Read(image+0x7BDC28,crosshairUpdateSlot)||crosshairUpdateSlot!=image+0x4E9720)return false;
    if(!Match(0x111F50,magazine,sizeof(magazine))||!Match(0x4B8173,reserve,sizeof(reserve)))return false;
    std::uint32_t spriteDrawSlot=0;
    if(!Match(0x43C320,spriteDraw,sizeof(spriteDraw))||!Read(image+0x797FC8,spriteDrawSlot)||spriteDrawSlot!=image+0x43C320)return false;
    const unsigned char fontSlot[]={0x8B,0xBC,0x86,0xA4,1,0,0},fontHeader[]={0x8B,0x77,8,0x8B,0x3F,0x83,0xC4,8,0x85,0xFF};
    emptyFontProfile=Match(0x43C758,fontSlot,sizeof fontSlot)&&Match(0x43C785,fontHeader,sizeof fontHeader);
    const unsigned char rainCode[]={0x81,0xEC,0xA8,0,0,0,0x53,0x55,0x56,0x8B,0xF1,0x8B,0x46,4,0x8B,0x48};
    std::uint32_t rainDraw=0;
    if(!Match(0x2E8260,rainCode,sizeof rainCode)||!emptyFontProfile||!Read(image+0x7980F8,rainDraw)||rainDraw!=image+0x2E8260)return false;
    std::uint32_t playerInfoDraw=0;
    if(!Match(0x147DD7,locate,sizeof(locate))||!Read(image+0x7BE740,playerInfoDraw)||playerInfoDraw!=image+0x2B6340)return false;
    if(!Match(0x2B6340,playerInfo,sizeof(playerInfo)))return false;
    const std::uint32_t tables[]={0x7BE8C0,0x7BE844,0x7BE9A0,0x7BDBA4,0x755484,0x7BDC14};
    const std::uint32_t rvas[]={0x1EC380,0x357100,0x2E5F60,0x505CD0,0x442D00,0x3663A0};
    const unsigned char* signatures[]={weapon,use,cover,action,emit,crosshair};
    const std::size_t sizes[]={sizeof(weapon),sizeof(use),sizeof(cover),sizeof(action),sizeof(emit),sizeof(crosshair)};
    for(unsigned i=0;i<6;++i){std::uint32_t slot=0;
        if(!Match(rvas[i],signatures[i],sizes[i])||!Read(image+tables[i]+(i==4?0x14:8),slot)||slot!=image+rvas[i])return false;
    }
    KL2HudSearchPredicate=&HideWeaponLocate;
    if(!Match(0x442ED7,emitTail,sizeof(emitTail)))return false;
    void* hooks[]={reinterpret_cast<void*>(&WeaponDisplayHook),reinterpret_cast<void*>(&UseActionDisplayHook),
        reinterpret_cast<void*>(&CoverDisplayHook),reinterpret_cast<void*>(&ActionMarkerDisplayHook),reinterpret_cast<void*>(&SpriteEmitHook),reinterpret_cast<void*>(&CrossHairDisplayHook),reinterpret_cast<void*>(&KL2HudSearchLookupThunk),reinterpret_cast<void*>(&SpriteDrawHook),
        reinterpret_cast<void*>(&CrossHairUpdateHook),reinterpret_cast<void*>(&CrossHairEligibleHook),reinterpret_cast<void*>(&PlayerInfoDisplayHook),reinterpret_cast<void*>(&KL2FontHeaderGuard),reinterpret_cast<void*>(&RainDrawHook),reinterpret_cast<void*>(&ReticleRightGunHook)};
    void** originals[]={reinterpret_cast<void**>(&originalWeaponDisplay),reinterpret_cast<void**>(&originalUseActionDisplay),
        reinterpret_cast<void**>(&originalCoverDisplay),reinterpret_cast<void**>(&originalActionMarkerDisplay),reinterpret_cast<void**>(&originalSpriteEmit),reinterpret_cast<void**>(&originalCrossHairDisplay),&KL2HudSearchLookupOriginal,reinterpret_cast<void**>(&originalSpriteDraw),
        reinterpret_cast<void**>(&originalCrossHairUpdate),reinterpret_cast<void**>(&originalCrossHairEligible),reinterpret_cast<void**>(&originalPlayerInfoDisplay),&KL2FontHeaderOriginal,reinterpret_cast<void**>(&originalRainDraw),reinterpret_cast<void**>(&originalReticleRightGun)};
    unsigned count=0;bool okay=true;
    const unsigned char getter[]={0x8b,0x81,0x88,0x03,0,0,0x8b,0x50,0x08,0x81,0xc1,0x88,0x03,0,0};
    std::uint32_t rightSlot=0;
    const unsigned char face[]={0xe8,0x06,0x3a,0xc1,0xff},shadow[]={0xe8,0x1e,0x39,0xc1,0xff};
    const unsigned hookCount=Read(image+NativeWeaponKL2Ownership::kPlayerVtableRva+0x4d4,rightSlot)&&
        rightSlot==image+0xf7110&&Match(0xf7110,getter,sizeof getter)&&Match(0x4e9c55,face,sizeof face)&&
        Match(0x4e9d3d,shadow,sizeof shadow)?14:13;
    const std::uint32_t extra[]={0x147DD7,0x43C320,0x4E9720,0x4A39B0,0x2B6340,0x43C785,0x2E8260,0xf7110};
    const auto target=[&](unsigned index){return reinterpret_cast<void*>(image+(index<6?rvas[index]:extra[index-6]));};
    for(;count<hookCount;++count)if(MH_CreateHook(target(count),hooks[count],originals[count])!=MH_OK){okay=false;break;}
    if(okay){
        okay=KL2HudSearchLookupOriginal&&!std::memcmp(KL2HudSearchLookupOriginal,locate,sizeof(locate));
        if(okay)KL2HudSearchAfterLookup=static_cast<unsigned char*>(KL2HudSearchLookupOriginal)+2;
    }
    if(okay)KL2FontHeaderContinue=reinterpret_cast<void*>(image+0x43C78A);
    if(okay)for(unsigned i=0;i<hookCount;++i)if(MH_QueueEnableHook(target(i))!=MH_OK){okay=false;break;}
    if(okay)okay=MH_ApplyQueued()==MH_OK;
    if(!okay){for(unsigned i=0;i<count;++i){MH_DisableHook(target(i));MH_RemoveHook(target(i));}return false;}
    const unsigned char vaultRow[]={0x6A,0x10,0xE8,0x51,0x01,0x17,0x00,0x84,0xC0,0x74,0x13,0x5F,0x5D,0xC6,0x86,0x60,0x05,0,0,1};
    const unsigned char coverEmit[]={0x8B,0x4E,0x3C,0x8D,0x46,0xD0,0x50,0x8B,0x01,0x50,0x8B,0xCB,0xFF,0xD2};
    std::uint32_t coverUpdate=0;
    vaultGuideProfile=Read(image+0x7BE9A0+0x14,coverUpdate)&&coverUpdate==image+0x1D4D00&&
        Match(0x1D4E88,vaultRow,sizeof vaultRow)&&Match(0x2E5FF1,coverEmit,sizeof coverEmit);
    if(log&&vaultGuideProfile)log("KL2 native vault guide: stock CoverDisplay CanVault row 11 qualified.");
    // This second native sprite branch can receive an empty slot while
    // the arcade intro queue changes ownership. Its own empty-count exit
    // is the ordinary epilogue, with no intervening state cleanup.
    const unsigned char spriteLoad[]={0x8B,0x28,0x8B,0x51,0x1C,0x8B,0x70,0x08,0x89,0x54,0x24,0x2C,0x85,0xED,0x0F,0x84,0xC5,0x0A,0x00,0x00};
    const unsigned char spriteExit[]={0x5F,0x5E,0x5D,0x5B,0x81,0xC4,0x38,1,0,0,0xC2,4,0};
    if(Match(0x43C8FC,spriteLoad,sizeof spriteLoad)&&Match(0x43D3D5,spriteExit,sizeof spriteExit)){
        auto* hook=reinterpret_cast<void*>(image+0x43C8FC);
        KL2SpriteHeaderEmptyExit=reinterpret_cast<void*>(image+0x43D3D5);
        if(MH_CreateHook(hook,reinterpret_cast<void*>(&KL2SpriteHeaderGuard),&KL2SpriteHeaderOriginal)==MH_OK){
            if(MH_EnableHook(hook)!=MH_OK)MH_RemoveHook(hook);
            else if(log)log("KL2 native HUD: second sprite header read uses the stock empty path on a null slot.");
        }
    }
    gameplayHudInstalled=true;InstallWeaponFonts();InstallMarkerAdapters();if(log)log("KL2 gameplay HUD: owned native ammo/icon at hand; object markers use actual eyes and navigation uses HMD heading; original CrossHair atlas retained.");return true;
}

constexpr D3DRENDERSTATETYPE markerStates[]={D3DRS_LIGHTING,D3DRS_FOGENABLE,D3DRS_ALPHABLENDENABLE,
    D3DRS_ALPHATESTENABLE,D3DRS_SRCBLEND,D3DRS_DESTBLEND,D3DRS_BLENDOP,D3DRS_SEPARATEALPHABLENDENABLE,
    D3DRS_CULLMODE,D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_STENCILENABLE,D3DRS_SCISSORTESTENABLE,
    D3DRS_SRGBWRITEENABLE,D3DRS_COLORWRITEENABLE,D3DRS_VERTEXBLEND,D3DRS_INDEXEDVERTEXBLENDENABLE,
    D3DRS_CLIPPLANEENABLE,D3DRS_CLIPPING,D3DRS_MULTISAMPLEMASK,D3DRS_FILLMODE};
constexpr D3DTEXTURESTAGESTATETYPE markerStages[]={D3DTSS_COLOROP,D3DTSS_COLORARG1,D3DTSS_ALPHAOP,D3DTSS_ALPHAARG1,D3DTSS_COLORARG2,D3DTSS_ALPHAARG2};
constexpr D3DSAMPLERSTATETYPE legendSamplers[]={D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER,D3DSAMP_MIPFILTER,D3DSAMP_ADDRESSU,D3DSAMP_ADDRESSV,D3DSAMP_SRGBTEXTURE};
template<class T> void ReleaseMarker(T*& p){if(p){p->Release();p=nullptr;}}
struct CardTexture {IDirect3DTexture9* texture=nullptr;std::wstring text;unsigned width=0,height=0;int font=0;std::uint32_t color=0;bool background=false;};
constexpr unsigned PickupBase=18,PictureBase=PickupBase+2;
// Grip glyphs from the game's UseAction font atlas, retained like wrist pictures.
struct GripGlyph {float x=0,y=0,w=0,h=0,u=0,v=0,du=0,dv=0;};
std::array<GripGlyph,4> gripGlyphs{};
constexpr unsigned GripAtlas=17;
std::array<CardTexture,PictureBase+PortablePicture+1> cardTextures;IDirect3DDevice9* cardDevice=nullptr;
bool FocusPicture(unsigned selection){
    return handInterfaceEnabled.load(std::memory_order_relaxed)&&selection&&selection<=PortablePicture&&
           cardTextures[PictureBase+selection].texture;
}
void ForgetCards(){portableCached=false;for(auto& card:cardTextures){ReleaseMarker(card.texture);card.text.clear();}cardDevice=nullptr;}
void CacheWristPicture(IDirect3DDevice9* device,unsigned selection){
    if(selection>PortablePicture)return;
    if(cardDevice!=device){ForgetCards();cardDevice=device;}
    IDirect3DBaseTexture9* texture=nullptr;
    if(FAILED(device->GetTexture(0,&texture))||!texture)return;
    auto& slot=cardTextures[PictureBase+selection];
    if(texture->GetType()!=D3DRTYPE_TEXTURE||texture==slot.texture){texture->Release();return;}
    auto* picture=static_cast<IDirect3DTexture9*>(texture);
    D3DSURFACE_DESC desc{};
    if(FAILED(picture->GetLevelDesc(0,&desc))||desc.Width>2048||desc.Height>2048){
        texture->Release();return;
    }
    ReleaseMarker(slot.texture);
    slot.texture=picture;slot.width=desc.Width;slot.height=desc.Height;
    if(selection==PortablePicture)portableCached=true;
}
bool PrepareCard(IDirect3DDevice9* device,unsigned slot,const std::wstring& text,unsigned width,unsigned height,int size,std::uint32_t color,bool background) {
    if(slot>=cardTextures.size()||text.empty()||text.size()>512||width<16||width>1024||height<16||height>512)return false;
    if(cardDevice!=device){ForgetCards();cardDevice=device;}
    auto& card=cardTextures[slot];
    if(card.texture&&card.text==text&&card.width==width&&card.height==height&&card.font==size&&card.color==color&&card.background==background)return true;
    if(card.width!=width||card.height!=height)ReleaseMarker(card.texture);
    card.text.clear();
    HDC dc=CreateCompatibleDC(nullptr);if(!dc)return false;
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;
    info.bmiHeader.biHeight=-int(height);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    void* pixels=nullptr;HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
    HFONT font=CreateFontW(-size,0,0,0,slot>=11&&slot<=16?FW_SEMIBOLD:FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    bool okay=bitmap&&pixels&&font;HGDIOBJ oldBitmap=nullptr,oldFont=nullptr;
    if(okay){
        oldBitmap=SelectObject(dc,bitmap);oldFont=SelectObject(dc,font);std::memset(pixels,0,std::size_t(width)*height*4);
        SetTextColor(dc,RGB(255,255,255));SetBkMode(dc,TRANSPARENT);RECT rect{8,4,int(width)-8,int(height)-4};
        if(slot==13||slot==14){
            const unsigned capacity=color>>16,filled=color&65535;
            const auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
            const auto brush=SelectObject(dc,GetStockObject(WHITE_BRUSH));
            for(unsigned i=0;i<filled;++i)
                Rectangle(dc,int(i*width/capacity)+2,0,int((i+1)*width/capacity)-2,int(height));
            SelectObject(dc,brush);SelectObject(dc,pen);
            okay=GdiFlush()!=FALSE;
        }else{
            const auto align=slot>=11&&slot<PictureBase?DT_CENTER|DT_VCENTER|DT_SINGLELINE:DT_LEFT|DT_WORDBREAK;
            okay=DrawTextW(dc,text.c_str(),-1,&rect,align|DT_NOPREFIX)>0&&GdiFlush();
        }
        if(okay&&!card.texture)okay=SUCCEEDED(device->CreateTexture(width,height,1,D3DUSAGE_DYNAMIC,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&card.texture,nullptr));
        if(okay){D3DLOCKED_RECT locked{};okay=SUCCEEDED(card.texture->LockRect(0,&locked,nullptr,D3DLOCK_DISCARD));
            if(okay){for(unsigned y=0;y<height;++y){auto* out=reinterpret_cast<std::uint32_t*>(static_cast<unsigned char*>(locked.pBits)+y*locked.Pitch);
                const auto* source=static_cast<const std::uint32_t*>(pixels)+y*width;
                for(unsigned x=0;x<width;++x){
                    const auto rgb=source[x];
                    const auto alpha=std::max({rgb&255u,(rgb>>8)&255u,(rgb>>16)&255u});
                    if(background){
                        // Place white ammo text over translucent black in straight alpha.
                        const unsigned opacity=alpha+(255u-alpha)*152u/255u;
                        const unsigned grey=255u*alpha/opacity;
                        out[x]=(opacity<<24)|(grey*0x010101u);
                    }else out[x]=(alpha<<24)|((slot==13||slot==14)?0xffffffu:color&0xFFFFFFu);
                }}
                okay=SUCCEEDED(card.texture->UnlockRect(0));}
        }
    }
    if(oldFont)SelectObject(dc,oldFont);if(oldBitmap)SelectObject(dc,oldBitmap);
    if(font)DeleteObject(font);if(bitmap)DeleteObject(bitmap);DeleteDC(dc);
    if(!okay){ReleaseMarker(card.texture);return false;}
    card.text=text;card.width=width;card.height=height;card.font=size;card.color=color;card.background=background;return true;
}
std::wstring ControlsText(unsigned hand,bool shield,bool /*firearm*/,unsigned /*weaponHand*/,NativeHandHudKL2::Button /*interaction*/,bool /*dualHeld*/=false,bool /*nativeLeftOnly*/=false,bool directVault=false) {
    std::wstring text=hand?L"RIGHT HAND\n":L"LEFT HAND\n";
    if(VrInventoryKL2::Enabled()){
        if(!hand){
            text+=shield?L"Y   Release shield\n":L"Y   Interact\n";
            text+=L"Hold Y   Show HUD\nStick   Move\n";
            if(!shield)text+=L"Click and hold   Sprint\nX   Reload left or only gun\n";
            text+=L"Menu   Pause\n";
        }else{
            text+=shield?L"A   Execute\n":L"A   Reload right or only gun\nB   Crouch / get up\nHold B   Vault\n";
            text+=L"Stick   Turn\nClick and hold   Calibrate VR\n";
        }
        if(!shield)text+=L"Hold Grip   Take / hold gun\nTrigger   Fire this gun\nBehind shoulder\nGrip   Draw    Release   Store\n";
        return text;
    }
    if(!hand){
        text+=L"Y hold: info\n";if(!shield)text+=L"Y tap: switch weapon\n";
        text+=shield?L"Stick: move\n":directVault?L"Stick: move\nClick: walk / run (standing)\n":L"Stick: move / peek from cover\nClick: walk / run (standing)\n";
        text+=L"Menu: pause\n";
    }else{
        if(!shield){
            text+=L"A hold + move: stand / sprint\nB tap: crouch / get up\n";
            text+=directVault?L"B hold: vault when available\n":L"B hold: enter cover\nRelease B: stay in cover\nB hold again + stick: traverse\n";
        }
        text+=L"Stick: turn | hold: calibrate VR\n";
    }
    return text;
}
enum class CardKind {Controls,Ammo,Action,Cover,Empty,Prompt,Picture,Panel};
struct CardDraw {unsigned slot=0;CardKind kind=CardKind::Controls;std::array<NativeHandHudKL2::Vertex,6> vertices{};};
unsigned BuildHandCards(IDirect3DDevice9* device,const HandFrame& hands,std::uint32_t scene,DWORD now,
    const NativeCameraMath::CameraPose& eye,const float* projection,unsigned width,unsigned height,std::array<CardDraw,24>& cards) {
    if(hands.optic){helpDwell={};return 0;}
    CoverSnapshot cover;
    AcquireSRWLockShared(&handDataLock);cover=coverSnapshot;ReleaseSRWLockShared(&handDataLock);
    const bool shield=gameplayHudHumanShield.load(std::memory_order_relaxed),held=gameplayHudVisible.load(std::memory_order_relaxed);
    unsigned count=0;
    const auto add=[&](unsigned slot,CardKind kind,unsigned side,const std::wstring& text,float wide,float high,float across,float above,
                       unsigned pixelsWide,unsigned pixelsHigh,int font,std::uint32_t color=0xFFFFFFu){
        if(count>=cards.size())return;NativeHandHudKL2::Panel panel;CardDraw next;next.slot=slot;next.kind=kind;
        if(!NativeHandHudKL2::NearHand(hands,side,wide*.92f,high*.92f,across,above,panel)||
           !NativeHandHudKL2::Quad(panel,eye,projection,width,height,next.vertices))return;
        if(!PrepareCard(device,slot,text,pixelsWide,pixelsHigh,font,color,kind==CardKind::Ammo)){++vrLegendFailures;return;}
        cards[count++]=next;
    };
    const bool controls=handControlsEnabled.load(std::memory_order_relaxed),gameInterface=handInterfaceEnabled.load(std::memory_order_relaxed);
    if(controls&&HudSettings::Visible(HudElements::Item::CustomControls,held)){
        for(unsigned side=0;side<2;++side)add(side+(shield?2:0),CardKind::Controls,side,
            ControlsText(side,shield,false,hands.weaponHand,NativeHandHudKL2::Button::None,false,false,hands.directVault),.30f,.20f,side?.04f:-.04f,-.15f,768,512,34);
    }
    const bool help=controls&&helpDwell.Step(hands,scene,now);if(!controls)helpDwell={};
    if(!held&&help&&HudSettings::Visible(HudElements::Item::CustomInfoPrompt,held))add(5,CardKind::Prompt,0,L"Hold Y for info",.125f,.018f,-.04f,.07f,512,64,36);
    if(controls&&!held&&!originalTutorials&&ShowWeaponLesson()){TutorialSnapshot tutorial;AcquireSRWLockShared(&handDataLock);tutorial=tutorialSnapshot;ReleaseSRWLockShared(&handDataLock);
        if(tutorial.player==hands.player&&tutorial.scene==scene&&now-tutorial.tick<=120)
            add(9,CardKind::Prompt,0,tutorial.text.data(),.31f,.06f,0,.20f,768,160,36);
    }
    // Vault is now the original game icon/key packet, not a mod text card.
    const bool coverAvailable=cover.player==hands.player&&cover.scene==scene&&now-cover.tick<=120&&cover.available;
    if(gameInterface&&!shield&&!hands.directVault)if(const auto* hint=NativeHandHudKL2::CoverHint(hands.coverKnown,hands.covered,coverAvailable))
        add(7,CardKind::Cover,1,hint,.18f,.03f,.03f,.14f,512,80,36);
    if(gameInterface&&!shield&&originalMarkers&&VrInventoryKL2::Enabled()&&HudSettings::Get(HudElements::Item::Pickup).mode!=HudElements::Mode::Hidden){
        // Both projections must use the same world point even if a new
        // simulation sample arrives in between the two eyes.
        static thread_local std::uint64_t pair=0;
        static thread_local std::uint32_t generation=0,stamp=0;
        static thread_local VrInventoryKL2::View targets;
        if(pair!=hands.pairId||generation!=scene||!stamp||now-stamp>120){
            pair=hands.pairId;generation=scene;stamp=now;targets=VrInventoryKL2::Snapshot();
        }
        VrInventoryKL2::Item shown{};
        for(unsigned h=0;h<2&&count<cards.size();++h){
            const auto& t=targets.target[h];
            if(!t.item||t.item==shown||targets.player!=hands.player||!hands.tracked[h]||
               !(targets.freeHands&(1u<<h))||stamp-t.tick>125)continue;
            using namespace NativeCameraMath;
            const float units=hands.unitsPerMetre;
            const auto& axes=hands.centre.basis;
            const float depth=Dot(Subtract(t.position,hands.centre.position),axes.forward)/units;
            if(!(depth>.26f&&depth<3.2f))continue;
            const auto& marker=focusMarkers[h];
            const unsigned picture=t.portable?PortablePicture:t.selection;
            const bool native=t.portable&&!FocusPicture(picture)&&marker.item==t.item&&now-marker.tick<100;
            const float size=std::clamp(depth,.42f,2.2f)*units;
            // Keep the anchor in world space even as the player tilts
            // their head or changes the visibility of the surrounding HUD.
            const auto anchor=native?marker.world:Add(t.position,{0,t.portable?.20f*units:.10f*units,0});
            NativeHandHudKL2::Panel panel{anchor,axes.right,axes.up,.14f*size,.057f*size};
            if(FocusPicture(picture)){
                CardDraw icon;icon.kind=CardKind::Picture;icon.slot=PictureBase+picture;
                if(t.portable)panel.width=panel.height;
                if(NativeHandHudKL2::Quad(panel,eye,projection,width,height,icon.vertices)){
                    if(!t.portable)for(auto& v:icon.vertices)v.v=.295f+v.v*.41f;
                    cards[count++]=icon;
                }
            }
            if(count>=cards.size())break;
            panel.centre=Subtract(anchor,Scale(axes.up,.047f*size));
            panel.width=.058f*size;panel.height=.022f*size;
            if(cardTextures[GripAtlas].texture&&count+4<=cards.size()){
                const auto first=count;
                for(const auto& glyph:gripGlyphs){
                    auto part=panel;
                    part.centre=Add(panel.centre,Add(Scale(axes.right,glyph.x*panel.width),Scale(axes.up,glyph.y*panel.height)));
                    part.width*=glyph.w;part.height*=glyph.h;
                    CardDraw letter;letter.slot=GripAtlas;letter.kind=CardKind::Prompt;
                    if(!NativeHandHudKL2::Quad(part,eye,projection,width,height,letter.vertices)){count=first;break;}
                    for(auto& v:letter.vertices){v.u=glyph.u+v.u*glyph.du;v.v=glyph.v+v.v*glyph.dv;v.color=0xffff3933;}
                    cards[count++]=letter;
                }
            }else{
                CardDraw next;next.slot=PickupBase+h;next.kind=CardKind::Prompt;
                if(NativeHandHudKL2::Quad(panel,eye,projection,width,height,next.vertices)&&
                   PrepareCard(device,next.slot,L"Grip",192,72,60,0xff3933,false))cards[count++]=next;
            }
            shown=t.item;
        }
    }
    if(gameInterface&&originalWeaponIcon&&VrInventoryKL2::Enabled()){
        const auto setting=HudSettings::Get(HudElements::Item::Weapon);
        if(setting.mode==HudElements::Mode::Hidden)return count;
        const auto inventory=VrInventoryKL2::Snapshot();
        if(!HudElements::Visible(setting.mode,held))return count;
        for(unsigned side=0;side<2;++side){
            const auto* gun=inventory.AmmoFor(side,hands.player,now);
            const auto* stored=inventory.PocketAmmoFor(side,hands.player,now);
            if(!gun&&!stored)continue;
            const float wide=std::clamp(setting.width*1.14f,.10f,.25f);
            const float x=std::min(.38f,std::fabs(setting.across)+wide*.52f);
            NativeHandHudKL2::Panel panel;
            if(!NativeHandHudKL2::NearHand(hands,side,wide,wide*.512f,side?x:-x,
                                          std::clamp(setting.above-.09f,-.38f,.38f),panel))continue;
            // Use one centre-eye plane for all layers in both eyes. Atlas V
            // cropping removes transparent padding without stretching the gun.
            const auto layer=[&](unsigned slot,CardKind kind,float cx,float cy,float w,float h,
                                 unsigned alpha=255,float top=0.f,float bottom=1.f){
                if(slot>=cardTextures.size()||!cardTextures[slot].texture||count>=cards.size())return;
                auto part=panel;
                part.centre=Add(part.centre,Add(Scale(panel.right,(cx-.5f)*panel.width),
                                               Scale(panel.up,(.5f-cy)*panel.height)));
                part.width*=w;part.height*=h;
                CardDraw draw;draw.kind=kind;draw.slot=slot;
                if(!NativeHandHudKL2::Quad(part,eye,projection,width,height,draw.vertices))return;
                for(auto& v:draw.vertices){
                    v.color=(alpha<<24)|0xffffffu;
                    v.v=top+v.v*(bottom-top);
                }
                cards[count++]=draw;
            };
            if(gun){
                layer(PictureBase,CardKind::Panel,.5f,.5f,1.25f,1.27f,245);
            }else{
                // The magazine frame is baked into Weapon_BG. Join the
                // clean regions above and below it, keeping both rows fixed.
                layer(PictureBase,CardKind::Panel,.5f,.1825f,1.25f,.635f,245,0.f,.436f);
                layer(PictureBase,CardKind::Panel,.5f,.8175f,1.25f,.635f,245,.627f,1.f);
            }
            for(bool lower:{false,true}){
                const auto* a=lower?stored:gun;
                if(!a)continue;
                const unsigned opacity=lower?79:240;
                const float cy=lower?.808f:.263f;
                const float icon=lower?.445f:.574f;
                if(a->selection&&a->selection<64)
                    layer(PictureBase+a->selection,CardKind::Picture,.64f,cy,icon,icon*.41f/.512f,opacity,.295f,.705f);
                const unsigned slot=11+side+(lower?4:0);
                wchar_t rounds[24];
                std::swprintf(rounds,std::size(rounds),L"%03u",a->magazine+a->reserve);
                const auto font=std::wcslen(rounds)>3?76:101;
                if(PrepareCard(device,slot,rounds,206,128,font,0xffffff,false))
                    layer(slot,CardKind::Ammo,.202f,cy,lower?.216f:.255f,lower?.256f:.31f,opacity);
            }
            if(gun&&gun->capacity){
                const unsigned n=std::min(gun->capacity,48u);
                const unsigned lit=std::min(n,(gun->magazine*n+gun->capacity-1)/gun->capacity);
                if(lit&&PrepareCard(device,13+side,L"magazine",816,32,12,(n<<16)|lit,false))
                    layer(13+side,CardKind::Panel,.5f,.542f,.877f,.056f,228);
            }
            HudSettings::Seen(HudElements::Item::Weapon);
        }
    }
    return count;
}
// A cached block is immutable while leased: nested/concurrent overlays need
// their own capture, otherwise their Capture would destroy the outer snapshot.
// Each lease owns a COM reference, so Reset can retire the cache independently.
struct StateBlockCache {
    IDirect3DDevice9* device=nullptr;IDirect3DStateBlock9* object=nullptr;
    std::uint64_t generation=0;bool leased=false;
};
StateBlockCache stateBlockCache;SRWLOCK stateBlockCacheLock=SRWLOCK_INIT;
void ForgetStateBlock(){
    AcquireSRWLockExclusive(&stateBlockCacheLock);auto* previous=stateBlockCache.object;
    stateBlockCache.object=nullptr;stateBlockCache.device=nullptr;stateBlockCache.leased=false;++stateBlockCache.generation;
    ReleaseSRWLockExclusive(&stateBlockCacheLock);ReleaseMarker(previous);
}
struct StateBlockLease {
    IDirect3DStateBlock9* object=nullptr;std::uint64_t generation=0;bool cached=false;
    StateBlockLease()=default;
    StateBlockLease(const StateBlockLease&)=delete;StateBlockLease& operator=(const StateBlockLease&)=delete;
    IDirect3DStateBlock9* operator->()const{return object;}
    bool Capture(IDirect3DDevice9* device){
        if(!device||object)return false;
        AcquireSRWLockExclusive(&stateBlockCacheLock);const auto observedGeneration=stateBlockCache.generation;
        if(stateBlockCache.object&&stateBlockCache.device==device&&!stateBlockCache.leased){
            object=stateBlockCache.object;object->AddRef();generation=stateBlockCache.generation;
            stateBlockCache.leased=true;cached=true;
        }
        ReleaseSRWLockExclusive(&stateBlockCacheLock);
        if(cached)++stateBlocksReused;
        else{
            if(FAILED(device->CreateStateBlock(D3DSBT_ALL,&object))||!object)return false;
            ++stateBlocksCreated;IDirect3DStateBlock9* previous=nullptr;
            AcquireSRWLockExclusive(&stateBlockCacheLock);
            if(stateBlockCache.generation==observedGeneration&&!stateBlockCache.leased&&
               (!stateBlockCache.object||stateBlockCache.device!=device)){
                previous=stateBlockCache.object;stateBlockCache.object=object;object->AddRef();
                stateBlockCache.device=device;generation=++stateBlockCache.generation;
                stateBlockCache.leased=true;cached=true;
            }
            ReleaseSRWLockExclusive(&stateBlockCacheLock);ReleaseMarker(previous);
            if(!cached)++stateBlockFallbacks;
        }
        if(SUCCEEDED(object->Capture()))return true;
        ++stateBlockCaptureFailed;
        IDirect3DStateBlock9* previous=nullptr;
        AcquireSRWLockExclusive(&stateBlockCacheLock);
        if(cached&&stateBlockCache.object==object&&stateBlockCache.generation==generation){
            previous=stateBlockCache.object;stateBlockCache.object=nullptr;stateBlockCache.device=nullptr;
            stateBlockCache.leased=false;++stateBlockCache.generation;
        }
        ReleaseSRWLockExclusive(&stateBlockCacheLock);ReleaseMarker(previous);return false;
    }
    ~StateBlockLease(){
        AcquireSRWLockExclusive(&stateBlockCacheLock);
        if(cached&&stateBlockCache.object==object&&stateBlockCache.generation==generation)stateBlockCache.leased=false;
        ReleaseSRWLockExclusive(&stateBlockCacheLock);ReleaseMarker(object);
    }
};
struct MarkerState {
    IDirect3DDevice9* device=nullptr;StateBlockLease block;
    explicit MarkerState(IDirect3DDevice9* value):device(value){}
    IDirect3DSurface9* target[4]{},*depth=nullptr;IDirect3DVertexBuffer9* stream=nullptr;
    IDirect3DVertexDeclaration9* declaration=nullptr;IDirect3DVertexShader9* vertex=nullptr;IDirect3DPixelShader9* pixel=nullptr;
    IDirect3DBaseTexture9* texture=nullptr;UINT offset=0,stride=0,frequency=1;unsigned targets=0;DWORD fvf=0;
    DWORD states[std::size(markerStates)]{},stages[std::size(markerStages)]{},stage1=0;
    DWORD samplers[std::size(legendSamplers)]{};
    D3DVIEWPORT9 viewport{};RECT scissor{};bool saved=false,ownScene=false,restoreSamplers=false;
    bool Save(){
        D3DCAPS9 caps{};
        if(FAILED(device->GetDeviceCaps(&caps))||FAILED(device->GetViewport(&viewport))||FAILED(device->GetScissorRect(&scissor)))return false;
        targets=std::min(4u,unsigned(caps.NumSimultaneousRTs));if(!targets)return false;
        for(unsigned i=0;i<targets;++i){const auto r=device->GetRenderTarget(i,&target[i]);if(FAILED(r)&&(i==0||r!=D3DERR_NOTFOUND))return false;}
        const auto depthResult=device->GetDepthStencilSurface(&depth);if(FAILED(depthResult)&&depthResult!=D3DERR_NOTFOUND)return false;
        for(unsigned i=0;i<std::size(markerStates);++i)if(FAILED(device->GetRenderState(markerStates[i],&states[i])))return false;
        for(unsigned i=0;i<std::size(markerStages);++i)if(FAILED(device->GetTextureStageState(0,markerStages[i],&stages[i])))return false;
        if(restoreSamplers)for(unsigned i=0;i<std::size(legendSamplers);++i)if(FAILED(device->GetSamplerState(0,legendSamplers[i],&samplers[i])))return false;
        if(FAILED(device->GetTextureStageState(1,D3DTSS_COLOROP,&stage1))||FAILED(device->GetTexture(0,&texture))||
           FAILED(device->GetVertexDeclaration(&declaration))||FAILED(device->GetVertexShader(&vertex))||FAILED(device->GetPixelShader(&pixel))||
           FAILED(device->GetFVF(&fvf))||FAILED(device->GetStreamSourceFreq(0,&frequency))||
           FAILED(device->GetStreamSource(0,&stream,&offset,&stride))||!block.Capture(device))return false;
        saved=true;return true;
    }
    bool Restore(){
        if(!saved)return true;bool okay=true;const auto check=[&](HRESULT r){if(FAILED(r))okay=false;};
        for(unsigned i=1;i<targets;++i)check(device->SetRenderTarget(i,nullptr));
        check(device->SetDepthStencilSurface(nullptr));check(device->SetRenderTarget(0,target[0]));
        for(unsigned i=1;i<targets;++i)check(device->SetRenderTarget(i,target[i]));
        check(device->SetDepthStencilSurface(depth));check(block->Apply());
        for(unsigned i=0;i<std::size(markerStates);++i)check(device->SetRenderState(markerStates[i],states[i]));
        for(unsigned i=0;i<std::size(markerStages);++i)check(device->SetTextureStageState(0,markerStages[i],stages[i]));
        if(restoreSamplers)for(unsigned i=0;i<std::size(legendSamplers);++i)check(device->SetSamplerState(0,legendSamplers[i],samplers[i]));
        check(device->SetTextureStageState(1,D3DTSS_COLOROP,stage1));check(device->SetTexture(0,texture));
        if(fvf)check(device->SetFVF(fvf));else check(device->SetVertexDeclaration(declaration));
        check(device->SetVertexShader(vertex));check(device->SetPixelShader(pixel));
        check(device->SetStreamSource(0,stream,offset,stride));check(device->SetStreamSourceFreq(0,frequency));check(device->SetViewport(&viewport));check(device->SetScissorRect(&scissor));
        if(ownScene)check(device->EndScene());saved=false;return okay;
    }
    ~MarkerState(){Restore();for(auto& p:target)ReleaseMarker(p);ReleaseMarker(depth);ReleaseMarker(stream);
        ReleaseMarker(declaration);ReleaseMarker(vertex);ReleaseMarker(pixel);ReleaseMarker(texture);}
};

// KL2 dynamic allocators own native resource wrappers, not COM interfaces:
// vertex wrapper+18 and index wrapper+24 are the actual D3D9 resources.
void RegisterWrite(void* control,void* mapped,UINT count,UINT stride,UINT* first,
                   NativeHudKL2Shadow::Kind kind,std::uintptr_t caller) {
    ++nativeLocks;
    const auto at=reinterpret_cast<std::uintptr_t>(control);
    const std::uint64_t bytes=std::uint64_t(count)*stride;
    std::uint32_t resourceAt=0,firstIndex=0;
    const auto reject=[](){++shadowRejected;AcquireSRWLockExclusive(&shadowLock);shadow.Clear();pending={};ReleaseSRWLockExclusive(&shadowLock);};
    if(!mapped||!count||!stride||bytes>NativeHudKL2Shadow::Cache::MaximumResourceBytes)return reject();
    NativeHudKL2Shadow::ControlHeader controlFields;bool fullWindow=false;
    const bool controlKnown=NativeHudKL2Shadow::ReadControlHeader(at,ReadSpan,controlFields,&fullWindow);
    if(fullWindow)++shadowControlWindows;else ++shadowControlFallbacks;
    if(!controlKnown||!controlFields.wrapper||!Read(controlFields.wrapper+(kind==NativeHudKL2Shadow::Kind::Vertex?0x18:0x24),resourceAt)||!resourceAt||
       controlFields.mapped!=reinterpret_cast<std::uintptr_t>(mapped)||!Read(reinterpret_cast<std::uintptr_t>(first),firstIndex))return reject();
    const auto capacity=controlFields.capacity,end=controlFields.end;
    const std::uint64_t offset=std::uint64_t(firstIndex)*stride;
    if(offset+bytes!=end||end>capacity)return reject();
    // These native writers bind and draw locally. Suppressed packets
    // retire previous coverage through the normal negative write path.
    const bool capture=NativeHudKL2Shadow::CaptureWriter(kind,stride,UINT(caller-image),
        reticleDrawScope.shadowVeto!=ReticleDrawScope::ShadowVeto::None);
    if(!capture){
        AcquireSRWLockExclusive(&shadowLock);
        const bool cached=shadow.RetirePendingWrite(resourceAt);
        // Retire copied pending tokens too, before any potentially slow COM
        // validation. The native allocator has not returned to its CPU writer.
        for(auto& old:pending)if(old.allocation.identity.control==at||old.allocation.identity.resource==resourceAt){
            shadow.RetirePendingWrite(old.allocation.identity.resource);old={};
        }
        ReleaseSRWLockExclusive(&shadowLock);
        if(!cached){++shadowIgnoredFastWrites;return;}
        // A formerly captured UI resource can be reused by another device.
        // Keep the complete original COM proof before preserving any span.
    }
    auto* resource=reinterpret_cast<IDirect3DResource9*>(resourceAt);
    IDirect3DDevice9* device=nullptr;
    ++shadowDeviceQueries;
    if(FAILED(resource->GetDevice(&device))||!device)return reject();
    const auto deviceAt=reinterpret_cast<std::uintptr_t>(device);device->Release();
    bool descriptor=false;
    ++shadowDescriptorQueries;
    if(kind==NativeHudKL2Shadow::Kind::Vertex) {
        D3DVERTEXBUFFER_DESC desc{};
        descriptor=SUCCEEDED(reinterpret_cast<IDirect3DVertexBuffer9*>(resource)->GetDesc(&desc))&&desc.Size==capacity;
    } else {
        D3DINDEXBUFFER_DESC desc{};
        descriptor=SUCCEEDED(reinterpret_cast<IDirect3DIndexBuffer9*>(resource)->GetDesc(&desc))&&
            desc.Size==capacity&&desc.Format==D3DFMT_INDEX16;
    }
    if(!descriptor)return reject();
    PendingWrite write;
    write.allocation={{resourceAt,deviceAt,at,capacity,kind},UINT(offset),UINT(bytes),firstIndex==0,UINT(caller-image),GetTickCount()};
    write.writer=GetCurrentThreadId();write.mapped=controlFields.mapped;write.wrapper=controlFields.wrapper;write.capture=capture;
    AcquireSRWLockExclusive(&shadowLock);
    if(!capture){
        shadow.InvalidateWrite(write.allocation);
        for(auto& old:pending)if(old.allocation.identity.control==at||old.allocation.identity.resource==resourceAt)old={};
        ReleaseSRWLockExclusive(&shadowLock);++shadowIgnoredQualifiedWrites;return;
    }
    write.token=shadow.Begin(write.allocation);
    PendingWrite* slot=nullptr;
    for(auto& candidate:pending)if(candidate.allocation.identity.control==at){slot=&candidate;break;}
    if(!slot)for(auto& candidate:pending)if(!candidate.token){slot=&candidate;break;}
    if(slot&&write.token)*slot=write;else ++shadowRejected;
    ReleaseSRWLockExclusive(&shadowLock);
}
void* __fastcall VertexAllocateHook(void* control,void*,UINT count,UINT stride,UINT* first) {
    void* mapped=originalVertexAllocate(control,count,stride,first);
    RegisterWrite(control,mapped,count,stride,first,NativeHudKL2Shadow::Kind::Vertex,
                  reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));return mapped;
}
void* __fastcall IndexAllocateHook(void* control,void*,UINT count,UINT* first) {
    void* mapped=originalIndexAllocate(control,count,first);
    RegisterWrite(control,mapped,count,2,first,NativeHudKL2Shadow::Kind::Index16,
                  reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));return mapped;
}
void CaptureBeforeUnlock(void* control) {
    ++nativeUnlocks;PendingWrite write;const auto at=reinterpret_cast<std::uintptr_t>(control);
    AcquireSRWLockExclusive(&shadowLock);
    for(auto& candidate:pending)if(candidate.token&&candidate.allocation.identity.control==at){write=candidate;candidate={};break;}
    ReleaseSRWLockExclusive(&shadowLock);
    if(!write.token||!write.capture)return;
    NativeHudKL2Shadow::ControlHeader current;
    std::uint32_t resource=0;
    const auto& allocation=write.allocation;
    const auto resourceOffset=allocation.identity.kind==NativeHudKL2Shadow::Kind::Vertex?0x18:0x24;
    const bool valid=NativeHudKL2Shadow::ReadControlHeader(at,ReadSpan,current)&&
        current.wrapper==write.wrapper&&current.mapped==write.mapped&&
        current.capacity==allocation.identity.capacity&&current.end==allocation.offset+allocation.bytes&&
        Read(current.wrapper+resourceOffset,resource)&&resource==allocation.identity.resource;
    bool committed=false;
    if(valid){
        AcquireSRWLockExclusive(&shadowLock);
        // Read directly into the bounded mirror after token/identity checks.
        // Keep the native mapping locked through the copy. Reset and
        // other writers cannot retire the mirror inside Capture.
        committed=shadow.Capture(write.allocation,write.token,[&](unsigned char* destination,std::size_t bytes){
            return RenderDispatchKL2::MappedCopy(write.mapped,write.writer,destination,bytes,[&](){
                SIZE_T got=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(write.mapped),
                                                     destination,bytes,&got)&&got==bytes;
            });
        });
        ReleaseSRWLockExclusive(&shadowLock);
    }
    if(committed)++shadowCaptured;else ++shadowRejected;
}
void __fastcall VertexUnlockHook(void* control,void*){CaptureBeforeUnlock(control);originalVertexUnlock(control);}
void __fastcall IndexUnlockHook(void* control,void*){CaptureBeforeUnlock(control);originalIndexUnlock(control);}
bool ReadShadow(std::uintptr_t resource,IDirect3DDevice9* device,NativeHudKL2Shadow::Kind kind,
                UINT capacity,UINT offset,UINT bytes,std::vector<unsigned char>& output,UINT* writer=nullptr) {
    UINT provenance=0,tick=0;bool found=false;
    AcquireSRWLockShared(&shadowLock);
    found=shadow.Read(resource,reinterpret_cast<std::uintptr_t>(device),kind,capacity,offset,bytes,output,&provenance,&tick);
    ReleaseSRWLockShared(&shadowLock);
    if(!found||GetTickCount()-tick>250){++shadowMisses;return false;}
    if(writer)*writer=provenance;return true;
}

bool __fastcall DrawHook(void* manager,void*,void* state) {
    ProfileTiming::Scope profile(ProfileTiming::HudDraw);
    ++calls;
    const auto saved=scope;scope={};
    struct Restore {Scope previous;~Restore(){scope=previous;}} restore{saved};
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    std::uint32_t vt=0;
    float projection[16]{};
    Frame frame;
    if(caller!=image+0x3C2EDE){++callerRejected;return originalDraw(manager,state);}
    if(!saved.active&&caller==image+0x3C2EDE&&manager&&state&&provide&&
       Read(reinterpret_cast<std::uintptr_t>(manager),vt)&&vt==image+0x799DA8&&
       Read(reinterpret_cast<std::uintptr_t>(state)+0x414,projection)) {
        AcquireSRWLockExclusive(&diagnosticLock);
        std::memcpy(lastProjection,projection,sizeof(projection));
        ReleaseSRWLockExclusive(&diagnosticLock);

        // Fog range is animated independently of the UI. Authorize at the
        // actual indexed boundary using current constants, depth and geometry.
        if(provide(frame)) {
            std::uint32_t stride=0,count=0,data=0,sortedCount=0,sortedData=0;SIZE_T got=0;
            const auto address=reinterpret_cast<std::uintptr_t>(manager);
            if(Read(address+8,stride)&&stride==32&&Read(address+0x10,count)&&count&&count<=8192&&
               Read(address+0x1C,data)&&data&&Read(address+0x14,sortedCount)&&sortedCount&&sortedCount<=count&&
               Read(address+0x24,sortedData)&&sortedData&&frame.width&&frame.height&&
               NativeHudKL2Math::Build(frame.fov,frame.eyeOffset,frame.eye,frame.aspect,
                                    frame.distanceMetres,frame.coverage,scope.plane)) {
                vertices.resize(count*4*stride);
                const auto bytes=vertices.size()*sizeof(vertices[0]);
                if(ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(data),
                                     vertices.data(),bytes,&got)&&got==bytes) {
                    sorted.resize(sortedCount);const auto sortedBytes=sorted.size()*sizeof(sorted[0]);
                    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(sortedData),
                                          sorted.data(),sortedBytes,&got)||got!=sortedBytes) {
                        ++rejected;return originalDraw(manager,state);
                    }
                    for(const auto& quad:sorted)if((quad.flags&0xFFFFu)>=count) {
                        ++rejected;return originalDraw(manager,state);
                    }
                    scope.active=true;
                    scope.frame=frame;
                    scope.width=frame.width;scope.height=frame.height;scope.vertexCount=count*4;
                    ++scopes;threadId=GetCurrentThreadId();
                } else ++rejected;
            } else ++rejected;
        } else ++cameraRejected;
    }
    return originalDraw(manager,state);
}

using HudViewport=HudElements::Viewport;
bool MainViewport(IDirect3DDevice9* device,unsigned mainWidth,unsigned mainHeight,unsigned& width,unsigned& height,bool owned=false,HudViewport* rectangle=nullptr) {
    D3DVIEWPORT9 viewport{};
    if(FAILED(device->GetViewport(&viewport)))return false;
    lastViewportWidth=viewport.Width;lastViewportHeight=viewport.Height;
    IDirect3DSurface9* target=nullptr;
    if(FAILED(device->GetRenderTarget(0,&target))||!target)return false;
    D3DSURFACE_DESC description{};const HRESULT result=target->GetDesc(&description);target->Release();
    if(FAILED(result))return false;
    lastTargetWidth=description.Width;lastTargetHeight=description.Height;
    const auto qualify=owned?NativeHudKL2Math::OwnedSceneViewport:NativeHudKL2Math::SceneViewport;
    if(!qualify(mainWidth,mainHeight,description.Width,description.Height,
                                      viewport.X,viewport.Y,viewport.Width,viewport.Height))return false;
    width=viewport.Width;height=viewport.Height;
    if(rectangle)*rectangle={float(viewport.X)/description.Width,float(viewport.Y)/description.Height,float(viewport.Width)/description.Width,float(viewport.Height)/description.Height};
    if(width!=mainWidth||height!=mainHeight)++scaledTargets;
    return true;
}

bool PositionLayout(IDirect3DDevice9* device,unsigned stride,unsigned& offset,unsigned& components) {
    IDirect3DVertexDeclaration9* declaration=nullptr;
    if(FAILED(device->GetVertexDeclaration(&declaration))||!declaration)return false;
    D3DVERTEXELEMENT9 elements[MAXD3DDECLLENGTH+1]{};UINT count=MAXD3DDECLLENGTH+1;
    const HRESULT result=declaration->GetDeclaration(elements,&count);declaration->Release();
    if(FAILED(result)||count>MAXD3DDECLLENGTH+1)return false;
    for(unsigned i=0;i<count&&elements[i].Stream!=0xFF;++i) {
        const auto& e=elements[i];
        if(e.Stream==0&&e.Method==D3DDECLMETHOD_DEFAULT&&e.Usage==D3DDECLUSAGE_POSITION&&e.UsageIndex==0&&
           (e.Type==D3DDECLTYPE_FLOAT3||e.Type==D3DDECLTYPE_FLOAT4)) {
            offset=e.Offset;components=e.Type==D3DDECLTYPE_FLOAT3?3:4;
            return stride>=components*sizeof(float)&&offset<=stride-components*sizeof(float);
        }
    }
    return false;
}
void CaptureGripAtlas(IDirect3DDevice9* device,const std::array<NativeHandHudKL2::Vertex,16>& source){
    IDirect3DBaseTexture9* texture=nullptr;
    if(FAILED(device->GetTexture(0,&texture))||!texture)return;
    if(texture->GetType()!=D3DRTYPE_TEXTURE){texture->Release();return;}
    float left=INFINITY,right=-INFINITY,bottom=INFINITY,top=-INFINITY;
    for(const auto& v:source){
        if(!std::isfinite(v.x)||!std::isfinite(v.y)||!(v.u>=0&&v.u<=1&&v.v>=0&&v.v<=1)){texture->Release();return;}
        left=std::min(left,v.x);right=std::max(right,v.x);bottom=std::min(bottom,v.y);top=std::max(top,v.y);
    }
    const float w=right-left,h=top-bottom;
    if(!(w>0&&h>0)){texture->Release();return;}
    std::array<GripGlyph,4> next{};
    for(unsigned n=0;n<4;++n){
        const auto* a=&source[4*n];const auto* b=a;
        for(unsigned k=1;k<4;++k){
            const auto* v=&source[4*n+k];
            if(v->x<=a->x&&v->y>=a->y)a=v;
            if(v->x>=b->x&&v->y<=b->y)b=v;
        }
        if(!(b->x>a->x&&a->y>b->y)||a->u==b->u||a->v==b->v){texture->Release();return;}
        next[n]={((a->x+b->x)*.5f-left)/w-.5f,((a->y+b->y)*.5f-bottom)/h-.5f,
                 (b->x-a->x)/w,(a->y-b->y)/h,a->u,a->v,b->u-a->u,b->v-a->v};
    }
    if(cardDevice!=device){ForgetCards();cardDevice=device;}
    auto& card=cardTextures[GripAtlas];
    ReleaseMarker(card.texture);card.texture=static_cast<IDirect3DTexture9*>(texture);gripGlyphs=next;
}
bool GenericQuads(IDirect3DDevice9* device,D3DPRIMITIVETYPE primitive,INT baseVertex,
                  UINT minVertex,UINT numVertices,UINT startIndex,UINT numPrimitives,
                  std::vector<NativeHudKL2Math::Vertex>& quads) {
    lastReadStage=1;
    if(primitive!=D3DPT_TRIANGLELIST||!numPrimitives||numPrimitives%2||numPrimitives>16384||
       !numVertices||numVertices>65536)return false;
    IDirect3DVertexBuffer9* vb=nullptr;IDirect3DIndexBuffer9* ib=nullptr;
    struct Release {IDirect3DVertexBuffer9*& vb;IDirect3DIndexBuffer9*& ib;
        ~Release(){if(vb)vb->Release();if(ib)ib->Release();}} release{vb,ib};
    UINT streamOffset=0,stride=0;lastReadStage=2;
    if(FAILED(device->GetStreamSource(0,&vb,&streamOffset,&stride))||!vb)return false;
    lastStride=stride;
    if(stride!=32||FAILED(device->GetIndices(&ib))||!ib)return false;
    D3DVERTEXBUFFER_DESC vd{};D3DINDEXBUFFER_DESC id{};
    if(FAILED(vb->GetDesc(&vd))||FAILED(ib->GetDesc(&id))||id.Format!=D3DFMT_INDEX16)return false;
    unsigned position=0,components=0;lastReadStage=3;
    if(!PositionLayout(device,stride,position,components))return false;
    const std::uint64_t indexStart=std::uint64_t(startIndex)*2,indexCount=std::uint64_t(numPrimitives)*3;
    if(indexStart+indexCount*2>id.Size)return false;
    static thread_local std::vector<unsigned char> indexData;
    static thread_local std::vector<std::uint16_t> indices;
    lastReadStage=4;
    if(!ReadShadow(reinterpret_cast<std::uintptr_t>(ib),device,NativeHudKL2Shadow::Kind::Index16,
                   id.Size,UINT(indexStart),UINT(indexCount*2),indexData))return false;
    indices.resize(static_cast<std::size_t>(indexCount));
    std::memcpy(indices.data(),indexData.data(),indexData.size());
    UINT lowest=UINT32_MAX,highest=0;
    for(const UINT index:indices) {
        if(index<minVertex||std::uint64_t(index)>=std::uint64_t(minVertex)+numVertices)return false;
        lowest=std::min(lowest,index);highest=std::max(highest,index);
    }
    const auto first=std::int64_t(baseVertex)+lowest,last=std::int64_t(baseVertex)+highest;
    if(first<0||last<first)return false;
    const auto vertexStart=std::uint64_t(streamOffset)+std::uint64_t(first)*stride;
    const auto vertexBytes=(std::uint64_t(highest)-lowest+1)*stride;
    if(vertexStart+vertexBytes>vd.Size||vertexBytes>NativeHudKL2Shadow::Cache::MaximumResourceBytes)return false;
    static thread_local std::vector<unsigned char> vertexData;
    UINT writer=0;lastReadStage=5;
    if(!ReadShadow(reinterpret_cast<std::uintptr_t>(vb),device,NativeHudKL2Shadow::Kind::Vertex,
                   vd.Size,UINT(vertexStart),UINT(vertexBytes),vertexData,&writer))return false;
    lastWriter=writer;
    if(!NativeHudKL2Shadow::InterfaceVertexWriter(writer)){++provenanceRejected;return false;}
    std::array<NativeHandHudKL2::Vertex,16> letters{};unsigned texcoord=UINT_MAX;
    if(reticleDrawScope.markerGroup==16&&reticleDrawScope.role==ReticlePacket::Role::PickupPart&&indices.size()==24){
        IDirect3DVertexDeclaration9* declaration=nullptr;
        if(SUCCEEDED(device->GetVertexDeclaration(&declaration))&&declaration){
            D3DVERTEXELEMENT9 fields[MAXD3DDECLLENGTH+1];UINT size=std::size(fields);
            if(SUCCEEDED(declaration->GetDeclaration(fields,&size)))
                for(UINT k=0;k<size&&k<std::size(fields);++k){
                    const auto& e=fields[k];
                    if(!e.Stream&&e.Usage==D3DDECLUSAGE_TEXCOORD&&!e.UsageIndex&&e.Type==D3DDECLTYPE_FLOAT2&&e.Offset+8u<=stride)
                        texcoord=e.Offset;
                }
            declaration->Release();
        }
    }
    quads.clear();quads.reserve(indices.size()/6*4);lastReadStage=6;
    for(std::size_t at=0;at<indices.size();at+=6) {
        UINT unique[4]{};unsigned count=0;
        for(unsigned i=0;i<6;++i) {
            const auto index=indices[at+i];bool exists=false;
            for(unsigned j=0;j<count;++j)exists=exists||unique[j]==index;
            if(!exists){if(count==4)return false;unique[count++]=index;}
        }
        if(count!=4)return false;
        for(const auto index:unique) {
            NativeHudKL2Math::Vertex v;
            std::memcpy(&v.x,vertexData.data()+std::size_t(index-lowest)*stride+position,components*sizeof(float));
            if(texcoord!=UINT_MAX&&quads.size()<letters.size()){
                auto& letter=letters[quads.size()];letter.x=v.x;letter.y=v.y;
                std::memcpy(&letter.u,vertexData.data()+std::size_t(index-lowest)*stride+texcoord,8);
            }
            quads.push_back(v);
        }
    }
    if(texcoord!=UINT_MAX&&quads.size()==letters.size())CaptureGripAtlas(device,letters);
    lastReadStage=0;return !quads.empty();
}
bool UiDepth(IDirect3DDevice9* device) {
    DWORD enabled=D3DZB_TRUE,write=TRUE,function=0;
    if(FAILED(device->GetRenderState(D3DRS_ZENABLE,&enabled))||
       FAILED(device->GetRenderState(D3DRS_ZWRITEENABLE,&write))||
       FAILED(device->GetRenderState(D3DRS_ZFUNC,&function))||
       (enabled!=D3DZB_FALSE&&(write||function!=D3DCMP_ALWAYS))) {
        ++depthRejected;return false;
    }
    return true;
}
bool UiGeometry(const std::vector<NativeHudKL2Math::Vertex>& quads,float nearDistance) {
    float minZ=std::numeric_limits<float>::infinity(),maxZ=-minZ;
    for(const auto& v:quads){minZ=std::min(minZ,v.z);maxZ=std::max(maxZ,v.z);}
    AcquireSRWLockExclusive(&diagnosticLock);
    lastQuadMinZ=minZ;lastQuadMaxZ=maxZ;ReleaseSRWLockExclusive(&diagnosticLock);
    if(!NativeHudKL2Math::InterfacePlane(quads.data(),quads.size(),nearDistance)){++geometryRejected;return false;}
    return true;
}
struct MarkerAnchor {
    std::uintptr_t display=0,subject=0;
    std::uint64_t pair=0;
    std::uint32_t scene=0;
    NativeCameraMath::Vec3 world{};
};
thread_local std::array<MarkerAnchor,32> markerAnchors{};
NativeCameraMath::Vec3 MarkerPoint(std::uint64_t pair){
    const auto& draw=reticleDrawScope;
    if(!pair||!draw.markerGroup)return draw.world;
    auto* slot=&markerAnchors[0];
    for(auto& anchor:markerAnchors){
        if(anchor.display==draw.display&&anchor.subject==draw.markerGroup&&anchor.scene==draw.scene){
            if(anchor.pair==pair)return anchor.world;
            slot=&anchor;break;
        }
        if(!anchor.display||anchor.pair<slot->pair)slot=&anchor;
    }
    *slot={draw.display,draw.markerGroup,pair,draw.scene,draw.world};
    return slot->world;
}
struct MarkerReference {std::uintptr_t display=0,group=0;std::uint32_t scene=0,tick=0;unsigned width=0,height=0;NativeInterfaceKL2Math::MarkerBounds bounds;};
SRWLOCK markerReferenceLock=SRWLOCK_INIT;std::array<MarkerReference,16> markerReferences{};
bool MarkerReferenceBounds(unsigned width,unsigned height,NativeInterfaceKL2Math::MarkerBounds& bounds,bool save=false){
    AcquireSRWLockExclusive(&markerReferenceLock);const auto now=GetTickCount();MarkerReference* oldest=&markerReferences[0];bool found=false;
    for(auto& value:markerReferences){
        if(value.display==reticleDrawScope.display&&value.group==reticleDrawScope.markerGroup&&value.scene==reticleDrawScope.scene&&value.width==width&&value.height==height){
            if(save){value.bounds=bounds;value.tick=now;found=true;}
            else if(now-value.tick<=150){bounds=value.bounds;found=true;}
            if(found)break;
        }
        if(!value.display||now-value.tick>now-oldest->tick)oldest=&value;
    }
    if(save&&!found){*oldest={reticleDrawScope.display,reticleDrawScope.markerGroup,reticleDrawScope.scene,now,width,height,bounds};found=true;}
    ReleaseSRWLockExclusive(&markerReferenceLock);return found;
}
struct WidgetReference {std::uintptr_t display=0;std::uint32_t scene=0;HudElements::Item item=HudElements::Item::Count;
    std::uint64_t pair=0;NativeWeaponIconKL2Math::Bounds collecting{},pending{},complete{};bool observed=false,ready=false;};
bool SameWidgetBounds(const NativeWeaponIconKL2Math::Bounds& a,const NativeWeaponIconKL2Math::Bounds& b){
    constexpr float tolerance=.018f;
    return std::fabs(a.loX-b.loX)<=tolerance&&std::fabs(a.hiX-b.hiX)<=tolerance&&
           std::fabs(a.loY-b.loY)<=tolerance&&std::fabs(a.hiY-b.hiY)<=tolerance;
}
SRWLOCK widgetReferenceLock=SRWLOCK_INIT;std::array<WidgetReference,64> widgetReferences{};
thread_local HudViewport handViewport;thread_local std::uint32_t handViewportScene=0;thread_local unsigned handViewportPriority=0,handViewportWidth=0,handViewportHeight=0;
NativeWeaponIconKL2Math::Bounds WidgetBounds(HudElements::Item item,std::uint64_t pair,const float* rows,const std::vector<NativeHudKL2Math::Vertex>& quads){
    NativeWeaponIconKL2Math::Bounds own{INFINITY,-INFINITY,INFINITY,-INFINITY};
    for(const auto& v:quads){const float w=v.x*rows[12]+v.y*rows[13]+v.z*rows[14]+rows[15];if(!std::isfinite(w)||w<=0)return HudElements::Source(item);
        const float x=(v.x*rows[0]+v.y*rows[1]+v.z*rows[2]+rows[3])/w,y=(v.x*rows[4]+v.y*rows[5]+v.z*rows[6]+rows[7])/w;
        if(!std::isfinite(x)||!std::isfinite(y))return HudElements::Source(item);own.loX=std::min(own.loX,x);own.hiX=std::max(own.hiX,x);own.loY=std::min(own.loY,y);own.hiY=std::max(own.hiY,y);
    }
    AcquireSRWLockExclusive(&widgetReferenceLock);auto* found=&widgetReferences[0];
    for(auto& r:widgetReferences){if(r.display==reticleDrawScope.display&&r.scene==reticleDrawScope.scene&&r.item==item){found=&r;break;}if(!r.display||r.pair<found->pair)found=&r;}
    auto& r=*found;
    if(r.display!=reticleDrawScope.display||r.scene!=reticleDrawScope.scene||r.item!=item)r={reticleDrawScope.display,reticleDrawScope.scene,item,pair,own};
    else if(r.pair<pair){
        // A transient missing layer must not change the whole widget's scale.
        if(!r.ready||(r.observed&&SameWidgetBounds(r.pending,r.collecting)&&!SameWidgetBounds(r.complete,r.collecting))){
            r.complete=r.collecting;r.ready=true;
        }
        r.pending=r.collecting;r.observed=true;r.collecting=own;r.pair=pair;
    }
    else if(r.pair>pair){const auto result=r.ready?r.complete:HudElements::Source(item);ReleaseSRWLockExclusive(&widgetReferenceLock);return result;}
    else{r.collecting.loX=std::min(r.collecting.loX,own.loX);r.collecting.hiX=std::max(r.collecting.hiX,own.hiX);r.collecting.loY=std::min(r.collecting.loY,own.loY);r.collecting.hiY=std::max(r.collecting.hiY,own.hiY);}
    const auto result=r.ready?r.complete:HudElements::Source(item);ReleaseSRWLockExclusive(&widgetReferenceLock);return result;
}
HRESULT DrawNativeReticle(void* backend,D3DPRIMITIVETYPE primitive,INT baseVertex,
                         UINT minVertex,UINT numVertices,UINT startIndex,UINT numPrimitives){
    const auto item=Element(reticleDrawScope.role,reticleDrawScope.markerVtable);
    using Veto=ReticleDrawScope::ShadowVeto;
    if(reticleDrawScope.shadowVeto==Veto::HiddenElement){HudSettings::Seen(item);return D3D_OK;}
    const auto setting=HudSettings::Get(item);HudSettings::Seen(item);
    if(!NativePacketVisible(setting))return D3D_OK;
    if(item==HudElements::Item::WeaponHint&&!ShowWeaponLesson())return D3D_OK;
    const bool pickup=reticleDrawScope.role==ReticlePacket::Role::Pickup||reticleDrawScope.role==ReticlePacket::Role::PickupPart;
    const bool text=reticleDrawScope.role==ReticlePacket::Role::WeaponText||reticleDrawScope.role==ReticlePacket::Role::PickupPart;
    const bool weapon=pickup||text||reticleDrawScope.role==ReticlePacket::Role::Weapon;
    const bool trackerArrow=reticleDrawScope.role==ReticlePacket::Role::TrackerArrow;
    const bool loot=reticleDrawScope.role==ReticlePacket::Role::Loot;
    const bool marker=reticleDrawScope.role==ReticlePacket::Role::WorldMarker||trackerArrow||loot;
    const bool panel=reticleDrawScope.role==ReticlePacket::Role::StaticPanel;
    const bool hint=reticleDrawScope.role==ReticlePacket::Role::WeaponHint||reticleDrawScope.role==ReticlePacket::Role::Vault;
    const bool direction=reticleDrawScope.role==ReticlePacket::Role::Direction;
    const bool poi=reticleDrawScope.role==ReticlePacket::Role::PoiTitle;
    const bool handPanel=panel||hint||poi||direction;
    const bool crosshair=reticleDrawScope.role==ReticlePacket::Role::Reticle;
    const auto& wrist=reticleDrawScope.wrist;
    const bool inventoryIcon=weapon&&wrist.selection<=PortablePicture;
    const bool onScreen=!inventoryIcon&&setting.placement==HudElements::Placement::Screen&&(weapon||handPanel||direction);
    const auto reject=[&](unsigned reason=0){NativeHudTraceKL2::Record(2,unsigned(reticleDrawScope.role),reason);if(weapon)++weaponIconRejected;else ++reticleRejected;return D3D_OK;};
    Frame frame;HandFrame hands;std::uintptr_t player=0;
    const auto provider=handProvide.load(std::memory_order_relaxed);
    if((pickup?!originalMarkers:weapon?!originalWeaponIcon:(marker||direction||panel)?!originalMarkers:hint?(reticleDrawScope.role==ReticlePacket::Role::Vault?!originalMarkers:!originalTutorials):poi?!originalMarkers:reticleDrawScope.shadowVeto==Veto::ReticleDisabled||!nativeReticleEnabled.load(std::memory_order_relaxed))||!MarkerScene()||
       reticleDrawScope.scene!=NativeWeaponKL2::RecoilSceneGeneration()||!provide||!provide(frame)||!frame.worldProjectionValid||
       !NativeWeaponKL2Ownership::CurrentPlayer(image,ReadSpan,player)||player!=reticleDrawScope.player)return reject(1);
    if(inventoryIcon){
        std::uint32_t deviceAt=0,currentBackend=0;
        if(backend&&Read(image+NativeRendererKL2Profile::BackendRva,currentBackend)&&
           currentBackend==reinterpret_cast<std::uintptr_t>(backend)&&Read(currentBackend+4,deviceAt)&&deviceAt)
            CacheWristPicture(reinterpret_cast<IDirect3DDevice9*>(deviceAt),wrist.selection);
        return D3D_OK;
    }
    const auto widgetHand=[&]()->unsigned{
        if(setting.placement==HudElements::Placement::LeftHand)return 0;
        return VrInventoryKL2::Enabled()&&setting.placement==HudElements::Placement::RightHand?1:hands.weaponHand;
    };
    const auto handFrame=[&](){
        return provider&&provider(hands)&&!hands.optic&&
            NativeHandHudKL2::Fresh(hands,reticleDrawScope.player,frame.pairId,GetTickCount())&&
            hands.tracked[widgetHand()];
    };
    if(!crosshair&&!onScreen&&!marker&&!handFrame())return reject(2);
    if(reticleDrawScope.role==ReticlePacket::Role::WeaponHint&&
       (onScreen?(provider&&provider(hands)):true)&&hands.suppressReloadHint)return D3D_OK;
    NativeCameraMath::Vec3 aimPoint{};
    if(crosshair){
        // Keep all native layers on the same two world contacts for the pair.
        struct AimPoint {std::uintptr_t player=0;std::uint64_t pair=0;std::uint32_t scene=0,tick=0;
            NativeCameraMath::Vec3 point{},other{};bool dual=false;
            std::uintptr_t firstGun=0,secondGun=0;};
        static thread_local AimPoint cached;
        const auto now=GetTickCount();
        if(cached.player!=player||cached.pair!=frame.pairId||cached.scene!=reticleDrawScope.scene||
           now-cached.tick>NativeAimKL2Math::RenderAgeMs){
            if(!handFrame())return reject(2);
            NativeAimKL2::Target target,other;
            if(!NativeAimKL2::ReadTarget(hands.player,hands.pairId,hands.recenterAck,hands.unitsPerMetre,hands.weaponHand,
                                        hands.dualHeld,hands.nativeLeftOnly,target,&other)){++reticleTargetRejected;return reject(3);}
            cached={player,frame.pairId,reticleDrawScope.scene,now,target.point,other.point,
                    hands.dualHeld&&hands.tracked[1-hands.weaponHand]&&other.ray.valid&&other.ray.weapon!=target.ray.weapon,
                    target.ray.weapon,other.ray.weapon};
        }
        const unsigned ray=DualReticle::TargetIndex(reticleDrawScope.reticleGun,cached.firstGun,cached.secondGun,
                                                     cached.dual,reticleDrawScope.secondary);
        if(ray>1)return D3D_OK;
        aimPoint=ray?cached.other:cached.point;
    }
    NativeHandHudKL2::Panel weaponPanel;
    float iconWidth=pickup?std::min(setting.width,.105f):setting.width;
    const unsigned panelSide=widgetHand();
    if(reticleDrawScope.markerGroup==16&&pickup){
        std::uint32_t deviceAt=0;
        if(backend&&Read(reinterpret_cast<std::uintptr_t>(backend)+4,deviceAt)&&deviceAt){
            static thread_local std::vector<NativeHudKL2Math::Vertex> letters;
            GenericQuads(reinterpret_cast<IDirect3DDevice9*>(deviceAt),primitive,baseVertex,minVertex,numVertices,startIndex,numPrimitives,letters);
        }
        return D3D_OK;
    }
    if(weapon&&!onScreen&&!NativeHandHudKL2::NearHand(hands,panelSide,iconWidth,.05f,setting.across,setting.above,weaponPanel))return reject(4);
    std::uint32_t deviceAt=0,nativeBackend=0;
    if(!backend||!Read(image+NativeRendererKL2Profile::BackendRva,nativeBackend)||nativeBackend!=reinterpret_cast<std::uintptr_t>(backend)||
       !Read(reinterpret_cast<std::uintptr_t>(backend)+4,deviceAt)||!deviceAt)return reject(5);
    auto* device=reinterpret_cast<IDirect3DDevice9*>(deviceAt);float original[16]{},corrected[16]{},nearDistance=0;
    unsigned width=0,height=0;HudViewport viewport;
    if(FAILED(device->GetVertexShaderConstantF(0,original,4))){NativeHudTraceKL2::Projection(20,original);return reject(20);}
    if(!NativeHudKL2Math::MonitorProjection(original,nearDistance)){NativeHudTraceKL2::Projection(21,original);return reject(21);}
    if(!MainViewport(device,frame.width,frame.height,width,height,true,&viewport)){NativeHudTraceKL2::Projection(22,original);return reject(22);}
    static thread_local std::vector<NativeHudKL2Math::Vertex> quads;
    if(!GenericQuads(device,primitive,baseVertex,minVertex,numVertices,startIndex,numPrimitives,quads))return reject(7);
    const auto total=static_cast<unsigned>(quads.size()/4);
    if(crosshair&&(!total||total>4||numPrimitives!=2*total))return reject(7);
    float layout[16];std::memcpy(layout,original,sizeof layout);
    if((weapon||handPanel)&&!onScreen){
        if(!NativeHudKL2Math::InterfacePlane(quads.data(),quads.size(),nearDistance))return reject(8);
        // Express every layer in the same full-target source space, including
        // native frame meshes that use a different letterbox viewport.
        HudElements::RemapViewport(layout,viewport,{});
        if(handViewportScene!=reticleDrawScope.scene||handViewportWidth!=frame.width||handViewportHeight!=frame.height){
            handViewportScene=reticleDrawScope.scene;handViewportPriority=0;handViewportWidth=frame.width;handViewportHeight=frame.height;}
        const unsigned priority=reticleDrawScope.role==ReticlePacket::Role::Weapon?2:poi?1:0;
        if(priority>=handViewportPriority){
            handViewport=viewport;handViewportScene=reticleDrawScope.scene;
            handViewportPriority=priority;
        }
    }
    const bool modal=panel&&onScreen&&(item==HudElements::Item::Intro||item==HudElements::Item::Outro||
        item==HudElements::Item::HeistOutro||item==HudElements::Item::Announcement||item==HudElements::Item::Headline);
    const auto reference=!inventoryIcon&&(weapon||handPanel)&&!onScreen?WidgetBounds(item,frame.pairId,layout,quads):NativeWeaponIconKL2Math::Bounds{};
    const auto world=marker?MarkerPoint(frame.pairId):NativeCameraMath::Vec3{};
    NativeInterfaceKL2Math::MarkerBounds markerReference;
    const bool grouped=marker&&reticleDrawScope.markerVtable==0x7BE950&&reticleDrawScope.markerGroup&&!trackerArrow;
    if(grouped&&!reticleDrawScope.markerBase&&!MarkerReferenceBounds(width,height,markerReference))return reject(13);
    const auto project=[&](const Frame& eye,float* rows,bool primary)->unsigned{
        if(onScreen){NativeHudKL2Math::Plane plane;std::memcpy(rows,original,sizeof original);
            if(modal&&!HudElements::RemapViewport(rows,viewport,{}))return 12;
            if(!NativeHudKL2Math::Build(eye.fov,eye.eyeOffset,eye.eye,eye.aspect,eye.distanceMetres,eye.coverage,plane))return 11;
            NativeHudKL2Math::ReadableLayout(plane);
            // Compose every layer with the same world-level orientation, including
            // the round intro and results. The native screen centre stays fixed.
            if(!NativeHudKL2Math::PatchRows(rows,plane))return 12;
            if(modal&&reticleDrawScope.material==6&&
               NativeHudKL2Math::WidenThinRule(rows,quads.data(),quads.size(),eye.width,eye.height)&&primary)
                NativeHudTraceKL2::Record(4,unsigned(reticleDrawScope.role),0,6,1);
            if(!NativeHudKL2Math::LevelRows(rows,eye.actualEye,eye.projection,plane.offsetX,plane.offsetY)||
               (modal&&!HudElements::RemapViewport(rows,{},viewport)))return 12;
        }else if(weapon){NativeWeaponIconKL2Math::Bounds captured;
            // Native UseAction can emit only text (no weapon pictogram). Anchor
            // that label at the free hand too; ammo still shares its weapon icon.
            if(!NativeWeaponIconKL2Math::PlacePanel(layout,quads.data(),quads.size(),eye.actualEye,eye.projection,weaponPanel.centre,weaponPanel.right,weaponPanel.up,iconWidth,hands.unitsPerMetre,eye.width,eye.height,rows,&reference,&captured,true,0,pickup?.014f:0))return 9;
            if(primary)NativeHudTraceKL2::Layout(unsigned(item),reticleDrawScope.display,&captured.loX,&reference.loX,&weaponPanel.centre.x,iconWidth);
        }else if(handPanel){
            // One source rectangle and one scale for every native table layer.
            // Fonts, decorations, score and timer retain the authored spacing.
            NativeHandHudKL2::Panel board;
            const bool physical=VrInventoryKL2::Enabled();
            const auto size=HudElements::WristPanel(item,setting.width,physical);
            const float metres=size.width;
            float across=setting.across,above=setting.above;
            if(physical&&(item==HudElements::Item::Roster||item==HudElements::Item::Timer||item==HudElements::Item::Poi)){
                // One column. Retain user offsets relative to each widget's
                // original default and reserve room for both weapon rows.
                const auto gun=HudSettings::Get(HudElements::Item::Weapon);
                const auto base=HudElements::Default(item);
                const float width=std::clamp(gun.width*1.14f,.10f,.25f);
                const float centre=std::min(.38f,std::fabs(gun.across)+width*.52f);
                const float gap=width*.325f;
                across=std::clamp((panelSide?centre:-centre)+setting.across-base.across,-.38f,.38f);
                const float offset=item==HudElements::Item::Roster?gap+.041f:
                    item==HudElements::Item::Timer?-gap-.018f:-gap-.058f;
                above=std::clamp(gun.above-.09f+offset+setting.above-base.above,-.38f,.38f);
            }
            NativeWeaponIconKL2Math::Bounds captured;
            if(!NativeHandHudKL2::NearHand(hands,panelSide,metres,.30f,across,above,board)||
               !NativeWeaponIconKL2Math::PlacePanel(layout,quads.data(),quads.size(),eye.actualEye,eye.projection,board.centre,board.right,board.up,metres,hands.unitsPerMetre,eye.width,eye.height,rows,&reference,&captured,true,0,size.maxHeight))return 10;
            if(primary)NativeHudTraceKL2::Layout(unsigned(item),reticleDrawScope.display,&captured.loX,&reference.loX,&board.centre.x,metres);
        }else if(direction){NativeHudKL2Math::Plane plane;std::memcpy(rows,original,sizeof original);
            if(!NativeHudKL2Math::Build(eye.fov,eye.eyeOffset,eye.eye,eye.aspect,eye.distanceMetres,eye.coverage,plane))return 11;
            NativeHudKL2Math::ReadableLayout(plane);
            if(!NativeHudKL2Math::PatchRows(rows,plane)||!NativeHudKL2Math::LevelRows(rows,eye.actualEye,eye.projection,plane.offsetX,plane.offsetY))return 12;
        }else if(marker){NativeInterfaceKL2Math::MarkerBounds captured;
            using namespace NativeCameraMath;
            const Vec3 offset{eye.eyeOffset[0],eye.eyeOffset[1],eye.eyeOffset[2]};
            const auto centre=Subtract(eye.actualEye.position,Scale(MapTracking(eye.actualEye.basis,offset),eye.worldUnitsPerMetre));
            const bool radial=!trackerArrow&&Finite(centre)&&eye.worldUnitsPerMetre>0;
            if(!NativeInterfaceKL2Math::Marker(original,quads.data(),quads.size(),eye.actualEye,eye.projection,world,width,height,rows,
               reticleDrawScope.anchorValid?&reticleDrawScope.nativeAnchor:nullptr,false,trackerArrow,grouped&&!reticleDrawScope.markerBase?&markerReference:nullptr,
               &captured,loot,loot&&!radial,radial?&centre:nullptr,reticleDrawScope.lootRemoved))return 14;
            if(radial)HudElements::RemapViewport(rows,{},viewport);
            if(grouped&&reticleDrawScope.markerBase&&primary)MarkerReferenceBounds(width,height,captured,true);
        }
        else if(!NativeReticleKL2Math::Translate(original,quads.data(),quads.size(),eye.actualEye,eye.projection,aimPoint,rows,.5f,float(width)/height))return 15;
        if((weapon||handPanel||trackerArrow||(marker&&eye.worldUnitsPerMetre<=0))&&!onScreen&&viewport.w>0&&viewport.h>0){
            const auto sourceViewport=handViewportScene==reticleDrawScope.scene?handViewport:viewport;
            HudElements::RemapViewport(rows,sourceViewport,viewport);
        }
        return 0;
    };
    if(const auto error=project(frame,corrected,true))return reject(error);
    NativeStereoOutputsKL2::HudProjection paired;
    Frame left;
    const bool pairedEyes=PairedHudLeft(frame,left);
    if(pairedEyes&&!project(left,paired.leftRows,false))paired.rightRows=corrected;
    DWORD scissor=FALSE;if(FAILED(device->GetRenderState(D3DRS_SCISSORTESTENABLE,&scissor)))return reject(16);
    // This native batch already owns its atlas/material/blend/geometry. Change
    // only clip position and the requested half size, without a fixed HUD plane.
    // Its old centre scissor must not clip a crosshair moved to a world target.
    struct Restore {IDirect3DDevice9* device;const float* rows;DWORD scissor;
        ~Restore(){if(FAILED(device->SetRenderState(D3DRS_SCISSORTESTENABLE,scissor)))++restoreFailures;
            if(FAILED(device->SetVertexShaderConstantF(0,rows,4)))++restoreFailures;}} restore{device,original,scissor};
    if(FAILED(device->SetVertexShaderConstantF(0,corrected,4)))return reject(17);
    if(scissor&&FAILED(device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE)))return reject(18);
    const NativeStereoOutputsKL2::HudProjectionScope stereo(paired.rightRows?&paired:nullptr);
    const auto result=originalIndexed(backend,primitive,baseVertex,minVertex,numVertices,startIndex,numPrimitives);
    if(SUCCEEDED(result)&&crosshair&&reticleDrawScope.secondary)++reticleSecondaryDraws;
    if(SUCCEEDED(result)){if(pickup)++pickupNativeDrawn;else if(text)++weaponTextDrawn;else if(weapon)++weaponIconDrawn;else if(marker)++markerWorldDrawn;else ++reticleDrawn;}return result;
}
HRESULT __fastcall IndexedHook(void* backend,void*,D3DPRIMITIVETYPE primitive,INT baseVertex,
                                UINT minVertex,UINT numVertices,UINT startIndex,UINT numPrimitives) {
    const auto pass=[&](){return originalIndexed(backend,primitive,baseVertex,minVertex,numVertices,startIndex,numPrimitives);};
    RenderCountersKL2::Increment(RenderCountersKL2::Indexed);
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const bool manager=scope.active&&caller==image+0x118AF0;
    const bool generic=caller==image+0x6CD2;
    if(scope.insideDraw||(!manager&&!generic))return pass();
    if(generic&&worldSpriteDraw){++worldSpritePreserved;return pass();}
    if(generic&&reticleDrawScope.active){
        scope.insideDraw=true;struct Leave {~Leave(){scope.insideDraw=false;}} leave;
        if(reticleDrawScope.role==ReticlePacket::Role::HiddenWeapon)return D3D_OK;
        return DrawNativeReticle(backend,primitive,baseVertex,minVertex,numVertices,startIndex,numPrimitives);
    }
    Frame frame=manager?scope.frame:Frame{};
    if(!manager&&(!provide||!provide(frame))){++cameraRejected;return pass();}
    if(manager&&!scope.haveFirstIndex){scope.firstIndex=startIndex;scope.haveFirstIndex=true;}
    scope.insideDraw=true;struct Leave {~Leave(){scope.insideDraw=false;}} leave;
    lastCaller=UINT(caller-image);
    std::uint32_t deviceAt=0;
    // Install qualified this fixed main-EXE DWORD and its process lifetime.
    // Read its current value, not a cached backend; arbitrary heap data below
    // still uses the original bounded self-RPM ownership check.
    if(!backend||!image){++rejected;return pass();}
    ++backendModuleReads;
    const auto nativeBackend=*reinterpret_cast<const volatile std::uint32_t*>(image+NativeRendererKL2Profile::BackendRva);
    if(nativeBackend!=reinterpret_cast<std::uintptr_t>(backend)||
       !Read(reinterpret_cast<std::uintptr_t>(backend)+4,deviceAt)||!deviceAt){++rejected;return pass();}
    auto* device=reinterpret_cast<IDirect3DDevice9*>(deviceAt);
    float original[16]{},nearDistance=0;
    if(FAILED(device->GetVertexShaderConstantF(0,original,4))){++constantsRejected;return pass();}
    AcquireSRWLockExclusive(&diagnosticLock);std::memcpy(lastConstants,original,sizeof(original));ReleaseSRWLockExclusive(&diagnosticLock);
    if(!NativeHudKL2Math::MonitorProjection(original,nearDistance)){++constantsRejected;return pass();}
    unsigned width=0,height=0;
    if(!MainViewport(device,manager?scope.width:frame.width,manager?scope.height:frame.height,width,height)) {
        ++viewportRejected;return pass();
    }
    NativeHudKL2Math::Plane plane=scope.plane;
    // GetStream/GetDecl/CPU shadow reads below never mutate render states.
    // Reject a world/depth-tested batch before allocating/copying its buffers.
    if(!UiDepth(device))return pass();
    std::vector<NativeHudKL2Math::Vertex> quads;
    if(manager) {
        std::size_t from=0,to=0;unsigned position=0,components=0;
        if(baseVertex||minVertex||numVertices!=scope.vertexCount||
           !NativeHudKL2Math::BatchRange(scope.firstIndex,startIndex,numPrimitives,sorted.size(),from,to)||
           !PositionLayout(device,32,position,components)){++bufferRejected;return pass();}
        quads.reserve((to-from)*4);
        for(std::size_t i=from;i<to;++i)for(unsigned j=0;j<4;++j) {
            NativeHudKL2Math::Vertex v;const auto first=std::size_t(sorted[i].flags&0xFFFFu)*4;
            std::memcpy(&v.x,vertices.data()+(first+j)*32+position,components*sizeof(float));quads.push_back(v);
        }
    } else {
        ++genericCandidates;
        if(!NativeHudKL2Math::Build(frame.fov,frame.eyeOffset,frame.eye,frame.aspect,frame.distanceMetres,frame.coverage,plane)||
           !GenericQuads(device,primitive,baseVertex,minVertex,numVertices,startIndex,numPrimitives,quads)) {
            ++bufferRejected;return pass();
        }
    }
    if(!UiGeometry(quads,nearDistance))return pass();
    for(std::size_t i=0;i<quads.size();i+=4)
        if(NativeHudKL2Math::FullScreenQuad(quads.data()+i,original)){++fullScreenPreserved;return pass();}
    DWORD scissor=FALSE;RECT oldRect{},newRect{};
    if(FAILED(device->GetRenderState(D3DRS_SCISSORTESTENABLE,&scissor))){++rejected;return pass();}
    NativeHudKL2Math::Rect clipped{};
    if(scissor) {
        if(FAILED(device->GetScissorRect(&oldRect))) {++rejected;return pass();}
        // A full-target scissor can include the raster rounding pixel omitted
        // by the native viewport. Intersect the source with the actual viewport
        // before applying its clip transform; restore the original RECT later.
        clipped={std::max<LONG>(0,oldRect.left),std::max<LONG>(0,oldRect.top),
            std::min<LONG>(LONG(width),oldRect.right),std::min<LONG>(LONG(height),oldRect.bottom)};
    }
    const auto project=[&](const Frame& eye,NativeHudKL2Math::Plane layout,float* rows,RECT& rect){
        NativeHudKL2Math::ReadableLayout(layout);
        std::memcpy(rows,original,sizeof original);
        if(!NativeHudKL2Math::PatchRows(rows,layout)||
           (eye.worldProjectionValid&&!NativeHudKL2Math::LevelRows(rows,eye.actualEye,eye.projection,layout.offsetX,layout.offsetY)))return false;
        if(scissor){
            NativeHudKL2Math::Rect next;
            if(!NativeHudKL2Math::PatchScissor(clipped,width,height,layout,next)||
               (eye.worldProjectionValid&&!NativeHudKL2Math::LevelScissor(next,width,height,eye.actualEye,eye.projection,layout.offsetX,layout.offsetY)))return false;
            rect={next.left,next.top,next.right,next.bottom};
        }
        return true;
    };
    float corrected[16];
    if(!project(frame,plane,corrected,newRect)){++rejected;return pass();}
    Frame left;NativeHudKL2Math::Plane leftPlane;RECT leftRect{};
    NativeStereoOutputsKL2::HudProjection paired;
    if(PairedHudLeft(frame,left)&&NativeHudKL2Math::Build(left.fov,left.eyeOffset,left.eye,left.aspect,left.distanceMetres,left.coverage,leftPlane)&&
       project(left,leftPlane,paired.leftRows,leftRect)){
        paired.rightRows=corrected;
        if(scissor)paired.leftScissor=&leftRect;
    }
    if(FAILED(device->SetVertexShaderConstantF(0,corrected,4))){++rejected;return pass();}
    struct Restore {
        IDirect3DDevice9* device;const float* rows;const RECT* rect;bool active=true;
        void Now(){if(!active)return;active=false;
            if(rect&&FAILED(device->SetScissorRect(rect)))++restoreFailures;
            if(FAILED(device->SetVertexShaderConstantF(0,rows,4)))++restoreFailures;
        }
        ~Restore(){Now();}
    } restore{device,original,scissor?&oldRect:nullptr};
    if(scissor) {
        if(FAILED(device->SetScissorRect(&newRect))){++rejected;restore.Now();return pass();}
        ++scissorAdjusted;
    }
    const NativeStereoOutputsKL2::HudProjectionScope stereo(paired.rightRows?&paired:nullptr);
    ++uploads;if(!manager)++genericUploads;threadId=GetCurrentThreadId();return pass();
}

}

bool Install(ProvideFrame provider,LogCallback log,HideHitMarkers hideMarkers,WorldMarkerScene markerScene,unsigned diagnosticGroups) {
    hideHitMarkers=hideMarkers;
    worldMarkerScene=markerScene;
    if(installed.load())return true;
    if(!provider)return false;
    wchar_t path[MAX_PATH]{};char digest[65]{};
    const DWORD length=GetModuleFileNameW(nullptr,path,MAX_PATH);
    if(!length||length>=MAX_PATH||!HashSupportedGameFile(path,digest))return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if(diagnosticGroups&2u)InstallHitMarkers(log);
    if((diagnosticGroups&8u)&&markerScene&&!InstallLegacyHud(log)&&log)log("KL2 legacy HUD catalog unavailable; native output retained.");
    if(markerScene&&(diagnosticGroups&16u)){const bool poi=InstallPoi();if(log)log(poi?"KL2 native POI prompt: original title/shadow, Hold Y, bounded read-only target capture.":"KL2 native POI prompt profile unavailable; original UI retained.");
        if(InstallUseActionLabel()){
            if(log)log("KL2 native UseAction: original local title and shadow use VR buttons.");
            if(legacyInstalled&&InstallEscapeActions()&&log)log("KL2 getaway vehicle: native share (X) and hold (A) actions qualified.");
        }}
    if(markerScene){if(diagnosticGroups&4u)InstallDirections(log);if((diagnosticGroups&16u)&&!InstallGameplayHud(log)&&log)log("KL2 exact gameplay HUD hook transaction/signatures unavailable; native gameplay HUD retained.");}
    if(!(diagnosticGroups&1u)){installed=true;return true;}
    // Each address/offset is independently derived from this KL2 executable.
    const unsigned char entry[]={0xB8,0x2C,0x00,0x01,0x00,0xE8,0x46,0x4F,0x57,0x00,
                                  0x53,0x8B,0xD9,0x8B,0x43,0x10};
    const unsigned char call[]={0x8B,0x06,0x8B,0x50,0x04,0x57,0x8B,0xCE,0xFF,0xD2};
    const unsigned char exit[]={0xC2,0x04,0x00};
    const unsigned char indexedEntry[]={0x8B,0x54,0x24,0x18,0x8B,0x41,0x04,0x8B,0x08,0x52,0x8B,0x54,0x24,0x18,0x52};
    const unsigned char indexedDispatch[]={0x8B,0x81,0x48,0x01,0x00,0x00,0xFF,0xD0,0xC2,0x18,0x00};
    const unsigned char indexedCall[]={0xE8,0xA0,0x7E,0x32,0x00};
    const unsigned char verticesSource[]={0x8B,0x53,0x08,0x0F,0xAF,0x54,0x24,0x20,0x8B,0x4B,0x1C};
    const unsigned char spriteInitialise[]={0x68,0x00,0x80,0x00,0x00,0x6A,0x20,0x8D,0x8E,0x30,0x84,0x0A,0x00};
    const unsigned char vertexAllocate[]={0x53,0x8B,0x5C,0x24,0x0C,0x55,0x56,0x57,0x8B,0x7C,0x24,0x14,0x0F,0xAF,0xFB};
    const unsigned char indexAllocate[]={0x53,0x56,0x57,0x8B,0x7C,0x24,0x10,0x8B,0xF1,0x03,0xFF};
    const unsigned char vertexUnlock[]={0x56,0x8B,0xF1,0x8B,0x0E,0xE8,0x26,0xAE,0x0B,0x00};
    const unsigned char indexUnlock[]={0x56,0x8B,0xF1,0x8B,0x0E,0xE8,0x46,0xC5,0xED,0xFF};
    std::uint32_t slot=0;
    if(!Match(0x118610,entry,sizeof(entry))||!Match(0x3C2ED4,call,sizeof(call))||
       !Match(0x118B40,exit,sizeof(exit))||!Read(image+0x799DAC,slot)||slot!=image+0x118610||
       !Match(0x440990,indexedEntry,sizeof(indexedEntry))||!Match(0x4409B4,indexedDispatch,sizeof(indexedDispatch))||
       !Match(0x118AEB,indexedCall,sizeof(indexedCall))||!Match(0x118684,verticesSource,sizeof(verticesSource))||
       !Match(0x3275A9,spriteInitialise,sizeof(spriteInitialise))||
       !Match(0x3DA800,vertexAllocate,sizeof(vertexAllocate))||!Match(0x3B0AC0,indexAllocate,sizeof(indexAllocate))||
       !Match(0xE5870,vertexUnlock,sizeof(vertexUnlock))||!Match(0x1ABB60,indexUnlock,sizeof(indexUnlock))) {
        if(log)log("KL2 native HUD draw signatures differ; native UI retained.");return false;
    }
    const auto fingerprint=[](std::uintptr_t rva,std::size_t length,std::uint64_t expected){
        std::array<unsigned char,0x181> bytes{};
        if(!ReadSpan(image+rva,bytes.data(),length))return false;
        std::uint64_t hash=14695981039346656037ull;
        for(std::size_t i=0;i<length;++i)hash=(hash^bytes[i])*1099511628211ull;
        return hash==expected;
    };
    // Verify complete allocation-to-bind/draw bodies for both vertex
    // writers and the generic routine that writes and binds its own indices.
    immediateQuadWritersQualified=fingerprint(0x43C7CC,0x105,0x20082a0306f69875ull)&&
        fingerprint(0x43C934,0x181,0xf6cb9b64cd2de4b3ull)&&
        fingerprint(0x6C00,0xD7,0x4c6af709a785bbd0ull);
    provide=provider;
    void* targets[]={reinterpret_cast<void*>(image+0x118610),reinterpret_cast<void*>(image+0x440990),
        reinterpret_cast<void*>(image+0x3DA800),reinterpret_cast<void*>(image+0x3B0AC0),
        reinterpret_cast<void*>(image+0xE5870),reinterpret_cast<void*>(image+0x1ABB60)};
    void* detours[]={reinterpret_cast<void*>(&DrawHook),reinterpret_cast<void*>(&IndexedHook),
        reinterpret_cast<void*>(&VertexAllocateHook),reinterpret_cast<void*>(&IndexAllocateHook),
        reinterpret_cast<void*>(&VertexUnlockHook),reinterpret_cast<void*>(&IndexUnlockHook)};
    void** originals[]={reinterpret_cast<void**>(&originalDraw),reinterpret_cast<void**>(&originalIndexed),
        reinterpret_cast<void**>(&originalVertexAllocate),reinterpret_cast<void**>(&originalIndexAllocate),
        reinterpret_cast<void**>(&originalVertexUnlock),reinterpret_cast<void**>(&originalIndexUnlock)};
    constexpr unsigned hookCount=sizeof(targets)/sizeof(targets[0]);
    unsigned created=0;bool okay=true;
    for(;created<hookCount;++created)if(MH_CreateHook(targets[created],detours[created],originals[created])!=MH_OK){okay=false;break;}
    if(okay)for(unsigned i=0;i<hookCount;++i)if(MH_QueueEnableHook(targets[i])!=MH_OK){okay=false;break;}
    if(okay)okay=MH_ApplyQueued()==MH_OK;
    if(!okay) {
        for(unsigned i=0;i<created;++i){MH_QueueDisableHook(targets[i]);MH_DisableHook(targets[i]);}
        MH_ApplyQueued();
        for(unsigned i=0;i<created;++i)MH_RemoveHook(targets[i]);
        provide=nullptr;if(log)log("Native HUD draw hook transaction failed; native UI retained.");return false;
    }
    installed=true;
    if(log)log("Native HUD: verified KL2 glyph/image writers, pre-Unlock shadow, actual monitor/UI plane and depth gates; binocular constants/scissor restored per draw.");
    return true;
}
void ForgetDevice() {
    AcquireSRWLockExclusive(&markerReferenceLock);markerReferences={};ReleaseSRWLockExclusive(&markerReferenceLock);
    AcquireSRWLockExclusive(&widgetReferenceLock);widgetReferences={};ReleaseSRWLockExclusive(&widgetReferenceLock);
    ForgetStateBlock();ForgetCards();helpDwell={};handHudReady=false;
    AcquireSRWLockExclusive(&handDataLock);ammoSnapshot={};actionSnapshot={};coverSnapshot={};ReleaseSRWLockExclusive(&handDataLock);
    AcquireSRWLockExclusive(&shadowLock);shadow.Clear();pending={};ReleaseSRWLockExclusive(&shadowLock);
    AcquireSRWLockExclusive(&reticlePacketLock);reticlePackets={};ReleaseSRWLockExclusive(&reticlePacketLock);reticleDrawScope={};
    scope={};vertices.clear();sorted.clear();
    gameplayHudVisible=false;gameplayHudHumanShield=false;worldMarkerRendererReady=false;AcquireSRWLockExclusive(&worldMarkerLock);hitSnapshot={};directionSnapshot={};ReleaseSRWLockExclusive(&worldMarkerLock);
}
void SetGameplayHudVisible(bool visible){gameplayHudVisible.store(visible,std::memory_order_relaxed);HudSettings::yHeld=visible;}
void SetGameplayHudHumanShield(bool active){gameplayHudHumanShield.store(active,std::memory_order_relaxed);}
void SetHandHudProvider(ProvideHandFrame provider){handProvide.store(provider,std::memory_order_relaxed);}
void SetHandHudOptions(bool controls,bool gameInterface){handControlsEnabled=controls;handInterfaceEnabled=gameInterface;handHudEnabled=controls||gameInterface;HudSettings::Refresh();}
bool PointOfInterestYaw(float& yaw){return PointOfInterestYawInternal(yaw);}
void SetOriginalInterface(bool markers,bool tutorials,bool weaponIcon){originalMarkers=markers;originalTutorials=tutorials;originalWeaponIcon=weaponIcon;}
void SetCaptionScene(WorldMarkerScene scene,WorldMarkerScene cutscene){captionScene=scene;captionCutscene=cutscene;}
void SetPairedFrameProvider(ProvidePairedFrame provider){providePairedFrame.store(provider,std::memory_order_release);}
void SetNavigationProvider(ProvideNavigationHead provider){navigationProvide=provider;}
void SetHandHudEnabled(bool enabled){SetHandHudOptions(enabled,enabled);}
void SetNativeReticleEnabled(bool enabled){nativeReticleEnabled.store(enabled,std::memory_order_relaxed);}
bool WeaponPickupAvailable(std::uintptr_t player){
    ActionSnapshot action;AcquireSRWLockShared(&handDataLock);action=actionSnapshot;ReleaseSRWLockShared(&handDataLock);
    return player&&action.player==player&&action.id==16&&action.family==3&&GetTickCount()-action.tick<=120&&
        action.scene==NativeWeaponKL2::RecoilSceneGeneration()&&NativeWeaponKL2::RecoilSceneActive();
}
unsigned EscapePrompts(){return CurrentEscapePrompts(0);}
unsigned RecoveryKey(std::uintptr_t player){
    std::uintptr_t current=0;std::uint32_t id=0,family=0,after=0,familyAfter=0;
    if(!NativeWeaponKL2::RecoilSceneActive()||!NativeWeaponKL2Ownership::CurrentPlayer(image,ReadSpan,current)||(player&&current!=player))return 0;
    player=current;
    if(Read(player+0xCFC,id)&&Read(player+0xD04,family)&&Read(player+0xCFC,after)&&id==after&&
       Read(player+0xD04,familyAfter)&&family==familyAfter){
        const auto key=NativeHandHudKL2::RecoveryKey(id,family);
        if(key)return key;
    }
    static const bool woundedProfile=NativeRecoveryKL2::WoundedProfile(image,ReadSpan);
    return woundedProfile&&NativeRecoveryKL2::Wounded(player,ReadSpan)?'C':0;
}
bool ActionAvailable(std::uintptr_t player){
    ActionSnapshot action;AcquireSRWLockShared(&handDataLock);action=actionSnapshot;ReleaseSRWLockShared(&handDataLock);
    return player&&action.player==player&&GetTickCount()-action.tick<=120&&
        action.scene==NativeWeaponKL2::RecoilSceneGeneration()&&NativeWeaponKL2::RecoilSceneActive()&&
        NativeHandHudKL2::ActionPrompt(action.id,action.family,gameplayHudHumanShield.load(std::memory_order_relaxed));
}
bool DrawWorldMarkers(IDirect3DDevice9* device,IDirect3DSurface9* target,
                      const NativeCameraMath::CameraPose& eye,const float* projection) {
    ProfileTiming::Scope overlayProfile(ProfileTiming::HudOverlay);
    const auto fail=[](){worldMarkerRendererReady=false;handHudReady=false;++worldMarkerFailures;return false;};
    if(!image||!hitMarkerInstalled||!MarkerScene()){worldMarkerRendererReady=false;handHudReady=false;helpDwell={};return false;}
    D3DSURFACE_DESC desc{};
    if(!device||!target||!projection||!NativeCameraMath::ValidatePose(eye)||
       FAILED(target->GetDesc(&desc))||!desc.Width||!desc.Height||desc.Width>16384||desc.Height>16384)return fail();
    for(unsigned i=0;i<16;++i)if(!std::isfinite(projection[i]))return fail();
    WorldSnapshot hits;
    AcquireSRWLockShared(&worldMarkerLock);hits=hitSnapshot;ReleaseSRWLockShared(&worldMarkerLock);
    const DWORD now=GetTickCount();const auto sceneGeneration=NativeWeaponKL2::RecoilSceneGeneration();
    const bool showHits=!(hideHitMarkers&&hideHitMarkers());
    const bool haveHits=showHits&&hits.count&&NativeWorldMarkersKL2::Fresh(hits,hits.player,sceneGeneration,now,10);
    const bool wantHands=gameplayHudInstalled&&handHudEnabled.load(std::memory_order_relaxed);
    if(!haveHits&&!wantHands){worldMarkerRendererReady=true;handHudReady=false;helpDwell={};lastWorldMarkerCount=0;return true;}
    std::uintptr_t player=0;
    if(!NativeWeaponKL2Ownership::CurrentPlayer(image,ReadSpan,player))return fail();
    std::array<CardDraw,24> cards{};unsigned cardCount=0;HandFrame hands;Frame ui;
    const auto handProvider=handProvide.load(std::memory_order_relaxed);
    const bool validHands=wantHands&&provide&&provide(ui)&&handProvider&&handProvider(hands)&&
        NativeHandHudKL2::Fresh(hands,player,ui.pairId,now);
    handHudReady=validHands;
    if(validHands&&handHudEnabled.load(std::memory_order_relaxed))
        cardCount=BuildHandCards(device,hands,sceneGeneration,now,eye,projection,desc.Width,desc.Height,cards);
    else {helpDwell={};if(wantHands)++handHudRejected;}
    if(!haveHits&&!cardCount){worldMarkerRendererReady=true;lastWorldMarkerCount=0;return true;}
    std::vector<NativeWorldMarkersKL2::Vertex> glyphs;if(haveHits)glyphs.reserve(150);unsigned count=0;
    const auto append=[&](const WorldSnapshot& snapshot){
        if(!NativeWorldMarkersKL2::Fresh(snapshot,player,NativeWeaponKL2::RecoilSceneGeneration(),GetTickCount(),static_cast<unsigned>(snapshot.markers.size()))){++worldMarkerRejected;return;}
        for(unsigned i=0;i<snapshot.count;++i)if(NativeWorldMarkersKL2::Glyph(eye,projection,desc.Width,desc.Height,snapshot.markers[i],glyphs))++count;
    };
    if(haveHits)append(hits);
    lastWorldMarkerCount=count;
    if(glyphs.empty()&&!cardCount){worldMarkerRendererReady=true;return true;}
    MarkerState saved{device};saved.restoreSamplers=cardCount!=0;if(!saved.Save())return fail();
    const auto scene=device->BeginScene();if(FAILED(scene)&&scene!=D3DERR_INVALIDCALL)return fail();saved.ownScene=SUCCEEDED(scene);
    bool okay=true;const auto check=[&](HRESULT result){if(FAILED(result))okay=false;};
    for(unsigned i=1;i<saved.targets;++i)check(device->SetRenderTarget(i,nullptr));
    check(device->SetDepthStencilSurface(nullptr));check(device->SetRenderTarget(0,target));
    const D3DVIEWPORT9 viewport{0,0,desc.Width,desc.Height,0,1};check(device->SetViewport(&viewport));
    check(device->SetVertexShader(nullptr));check(device->SetPixelShader(nullptr));
    check(device->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE));check(device->SetStreamSourceFreq(0,1));check(device->SetTexture(0,nullptr));
    check(device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));
    check(device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE));
    check(device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));
    check(device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE));
    check(device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    constexpr DWORD values[]={FALSE,FALSE,TRUE,FALSE,D3DBLEND_SRCALPHA,D3DBLEND_INVSRCALPHA,D3DBLENDOP_ADD,FALSE,
        D3DCULL_NONE,D3DZB_FALSE,FALSE,FALSE,FALSE,FALSE,0xFu,D3DVBF_DISABLE,FALSE,0,TRUE,0xFFFFFFFFu,D3DFILL_SOLID};
    static_assert(std::size(values)==std::size(markerStates),"all marker states restored");
    for(unsigned i=0;i<std::size(markerStates);++i)check(device->SetRenderState(markerStates[i],values[i]));
    if(okay&&!glyphs.empty())check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,static_cast<UINT>(glyphs.size()/3),glyphs.data(),sizeof(glyphs[0])));
    if(okay&&cardCount){
        check(device->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1));
        check(device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE));check(device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));
        check(device->SetTextureStageState(0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE));
        check(device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
        constexpr DWORD samplers[]={D3DTEXF_LINEAR,D3DTEXF_LINEAR,D3DTEXF_NONE,D3DTADDRESS_CLAMP,D3DTADDRESS_CLAMP,FALSE};
        for(unsigned i=0;i<std::size(legendSamplers);++i)check(device->SetSamplerState(0,legendSamplers[i],samplers[i]));
        for(unsigned i=0;i<cardCount&&okay;++i){const auto& card=cards[i];check(device->SetTexture(0,cardTextures[card.slot].texture));
            // The Throw sprite has an opaque black background, unlike the
            // alpha-cut weapon artwork. Screen blend keeps the black clear.
            const bool explosive=card.slot==PictureBase+PortablePicture;
            if(explosive)check(device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCCOLOR));
            if(card.slot==GripAtlas)check(device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE));
            check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,card.vertices.data(),sizeof(card.vertices[0])));
            if(explosive)check(device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
            if(card.slot==GripAtlas)check(device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE));}
    }
    if(!saved.Restore())okay=false;
    if(!okay)return fail();
    worldMarkerRendererReady=true;worldMarkerDrawn+=count;
    if(cardCount){++vrLegendDrawn;handHudDrawn+=cardCount;
        for(unsigned i=0;i<cardCount;++i)switch(cards[i].kind){
            case CardKind::Picture:++weaponIconDrawn;break;case CardKind::Ammo:++weaponAmmoDrawn;break;case CardKind::Action:++actionHintDrawn;break;
            case CardKind::Cover:++coverHintDrawn;break;case CardKind::Empty:++emptyReloadDrawn;break;
            case CardKind::Prompt:++palmPromptDrawn;break;default:break;
        }}return true;
}
Stats Snapshot() {
    Stats result;result.installed=installed;result.calls=calls;result.scopes=scopes;
    result.billboardLevelled=billboardLevelled;result.billboardRejected=billboardRejected;result.worldSpritePreserved=worldSpritePreserved;
    result.emptyFontPackets=KL2FontHeaderEmpty;result.emptyFontEntry=KL2FontHeaderEntry;result.emptyFontSlot=2;
    result.originalMarkers=originalMarkers;result.originalTutorials=originalTutorials;result.originalWeaponIcon=originalWeaponIcon;result.weaponFontsInstalled=weaponFontsInstalled;
    result.originalWeaponCaptured=weaponIconCaptured;result.originalWeaponDrawn=weaponIconDrawn;result.originalWeaponRejected=weaponIconRejected;
    result.markerAdaptersInstalled=markerAdaptersInstalled;result.nativeAmmoDrawn=weaponTextDrawn;
    result.nativeMarkerCaptured=markerWorldCaptured;result.nativeMarkerDrawn=markerWorldDrawn;result.navigationProjected=navigationProjected;
    result.coverRowsSuppressed=coverRowsSuppressed;result.coverMessagesSuppressed=coverMessagesSuppressed;
    result.ammoPackets=ammoPacketsCaptured;result.markerPackets=worldPacketsCaptured;result.compactPackets=compactPacketsCaptured;result.pickupDrawn=pickupNativeDrawn;
    result.captionPositionInstalled=captionPositionInstalled.load(std::memory_order_acquire);
    result.captionPositionCandidates=captionPositionCandidates.load();result.captionPositionShifted=captionPositionShifted.load();
    result.captionPositionRejected=captionPositionRejected.load();result.captionLastDelta=captionLastDelta.load();
    result.captionCinematicRaised=captionCinematicRaised.load();
    result.captionLastInputX=captionLastInputX.load();result.captionLastOutputX=captionLastOutputX.load();
    result.hitMarkerInstalled=hitMarkerInstalled;result.hitMarkerCalls=hitMarkerCalls;
    result.hitMarkerSuppressed=hitMarkerSuppressed;result.hitMarkerRejected=hitMarkerRejected;
    result.hitMarkerItems=hitMarkerItems;result.lastHitMarkerCount=lastHitMarkerCount;
    result.worldMarkerInstalled=hitMarkerInstalled&&directionInstalled;result.worldMarkerRendererReady=worldMarkerRendererReady;
    result.worldMarkerCaptured=worldMarkerCaptured;result.worldMarkerDrawn=worldMarkerDrawn;
    result.worldMarkerRejected=worldMarkerRejected;result.worldMarkerFailures=worldMarkerFailures;
    result.directionCalls=directionCalls;result.directionSuppressed=directionSuppressed;result.directionCaptured=directionCaptured;
    result.lastWorldMarkerCount=lastWorldMarkerCount;result.lastDirectionCount=lastDirectionCount;
    result.gameplayHudInstalled=gameplayHudInstalled;result.gameplayHudVisible=gameplayHudVisible;
    result.legacyHudInstalled=legacyInstalled;result.legacyHudSuppressed=legacySuppressed;
    result.gameplayHudHumanShield=gameplayHudHumanShield;
    result.gameplayHudSuppressed=gameplayHudSuppressed;result.keyboardGlyphSuppressed=keyboardGlyphSuppressed;
    result.actionDirectionSuppressed=actionDirectionSuppressed;result.vrLegendDrawn=vrLegendDrawn;result.vrLegendFailures=vrLegendFailures;
    result.handControlsEnabled=handControlsEnabled;result.handInterfaceEnabled=handInterfaceEnabled;result.handHudEnabled=handHudEnabled;result.handHudReady=handHudReady;result.nativeReticleEnabled=nativeReticleEnabled;
    result.ammoCaptured=ammoCaptured;result.ammoRejected=ammoRejected;result.actionCaptured=actionCaptured;
    result.handHudDrawn=handHudDrawn;result.handHudRejected=handHudRejected;result.palmPromptDrawn=palmPromptDrawn;
    result.weaponAmmoDrawn=weaponAmmoDrawn;result.actionHintDrawn=actionHintDrawn;result.coverHintDrawn=coverHintDrawn;
    result.emptyReloadDrawn=emptyReloadDrawn;result.reticleSuppressed=reticleSuppressed;result.reticleDrawn=reticleDrawn;result.reticleRejected=reticleRejected;
    result.reticleBatches=reticleBatches;result.reticleSecondaryDraws=reticleSecondaryDraws;result.reticleSecondaryFallbacks=reticleSecondaryFallbacks;
    result.reticleNativeCaptured=reticleNativeCaptured;result.reticleNativeRouted=reticleNativeRouted;result.reticleTargetRejected=reticleTargetRejected;
    result.reticleUpdateCalls=reticleUpdateCalls;result.reticleLocalUpdates=reticleLocalUpdates;
    result.reticleDrawCalls=reticleDrawCalls;result.reticleLocalDraws=reticleLocalDraws;
    result.reticleEligibilityCalls=reticleEligibilityCalls;result.reticleEligibilityOverrides=reticleEligibilityOverrides;result.reticleEligibilityRejected=reticleEligibilityRejected;
    result.reloadPromptSuppressed=reloadPromptSuppressed;
    result.weaponSearchSuppressed=weaponSearchSuppressed;
    result.stateBlocksCreated=stateBlocksCreated;result.stateBlocksReused=stateBlocksReused;
    result.stateBlockFallbacks=stateBlockFallbacks;result.stateBlockCaptureFailed=stateBlockCaptureFailed;
    result.uploads=uploads;result.rejected=rejected;result.threadId=threadId;
    result.fullScreenPreserved=fullScreenPreserved;
    result.indexedCalls=RenderCountersKL2::Total(RenderCountersKL2::Indexed);result.genericCandidates=genericCandidates;result.genericUploads=genericUploads;
    result.callerRejected=callerRejected;result.cameraRejected=cameraRejected;result.constantsRejected=constantsRejected;result.viewportRejected=viewportRejected;
    result.bufferRejected=bufferRejected;result.provenanceRejected=provenanceRejected;result.depthRejected=depthRejected;result.geometryRejected=geometryRejected;
    result.nativeLocks=nativeLocks;result.nativeUnlocks=nativeUnlocks;result.shadowCaptured=shadowCaptured;
    result.shadowIgnoredFastWrites=shadowIgnoredFastWrites;result.shadowIgnoredQualifiedWrites=shadowIgnoredQualifiedWrites;
    result.shadowControlWindows=shadowControlWindows;result.shadowControlFallbacks=shadowControlFallbacks;
    result.shadowDeviceQueries=shadowDeviceQueries;result.shadowDescriptorQueries=shadowDescriptorQueries;result.backendModuleReads=backendModuleReads;
    result.shadowRejected=shadowRejected;result.shadowMisses=shadowMisses;result.scissorAdjusted=scissorAdjusted;result.restoreFailures=restoreFailures;
    result.lastCaller=lastCaller;result.lastWriter=lastWriter;result.lastStride=lastStride;result.lastReadStage=lastReadStage;
    result.lastViewportWidth=lastViewportWidth;result.lastViewportHeight=lastViewportHeight;
    result.lastTargetWidth=lastTargetWidth;result.lastTargetHeight=lastTargetHeight;result.scaledTargets=scaledTargets;
    AcquireSRWLockShared(&diagnosticLock);std::memcpy(result.lastProjection,lastProjection,sizeof(lastProjection));
    result.reticleEligibilityItem=reticleEligibilitySnapshot.item;result.reticleEligibilityModel=reticleEligibilitySnapshot.model;
    result.reticleEligibilityMask=reticleEligibilitySnapshot.mask;result.reticleEligibilityShape=reticleEligibilitySnapshot.shape;
    result.reticleEligibilityTick=reticleEligibilityTick;result.reticleEligibilityReason=NativeReticleKL2Eligibility::Name(reticleEligibilityReason);
    std::memcpy(result.reticleResourcesBefore,reticleResourcesBefore,sizeof(reticleResourcesBefore));
    std::memcpy(result.reticleResourcesAfter,reticleResourcesAfter,sizeof(reticleResourcesAfter));
    std::memcpy(result.lastHitMarkerWorld,lastHitMarkerWorld,sizeof(lastHitMarkerWorld));
    std::memcpy(result.lastConstants,lastConstants,sizeof(lastConstants));
    result.lastQuadMinZ=std::isfinite(lastQuadMinZ)?lastQuadMinZ:0.f;result.lastQuadMaxZ=std::isfinite(lastQuadMaxZ)?lastQuadMaxZ:0.f;
    ReleaseSRWLockShared(&diagnosticLock);
    for(float& value:result.lastProjection)if(!std::isfinite(value))value=0.f;
    for(float& value:result.lastConstants)if(!std::isfinite(value))value=0.f;
    return result;
}
}
