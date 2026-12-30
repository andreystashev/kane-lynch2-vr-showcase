#pragma once
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cwchar>
#include <cmath>
#include <cstring>

// Fixed-width, pointer-free ABI shared by the x86 game and x64 Meta host.
// Sequence is odd during a write; reader accepts matching even values only.
// Layout follows the proven Hitman Blood Money / Contracts VR transport; only
// the names, magic and frame-kind set differ. Keep sizeof/offsetof asserts in
// sync.
namespace VRIPC {
constexpr std::uint32_t kMagic=0x4B4C5652;
// v6 realigns the eye array after the v5 tracking block broke 16-byte
// alignment (aligned SSE stores in Publish faulted on misaligned metadata).
// v7 adds the actual LibOVR sampling clock and preserves 64-byte alignment
// of both eyes. A v6 host must not attach to the extended mapping.
// v8 adds virtual VR turning inside the tracking seqlock; eye layout stays fixed.
// v9 adds an acknowledged host->game native menu command mailbox.
// v10 selects CPU pixels or a fenced GPU side-channel token per eye.
// v12 accepts larger GPU-only images; the fixed CPU pixel arena/layout stays
// unchanged. Older hosts must not interpret a 4K GPU token as CPU pixels.
// v13 consumes reserved header words for fresh host->game HUD intent; image
// offsets and the GPU/CPU pixel contracts stay unchanged. Both binaries match.
// v14 extends the CPU arena to true3840x2160 as well. Both host and game
// must match: a v13 consumer has a different right-eye offset/mapping size.
// v15 moves optional CPU pixels into an epoch-qualified side-channel. Both
// eye headers now fit in512bytes; a v14 host must refuse this compact layout.
constexpr std::uint32_t kVersion=15;
constexpr std::uint32_t kCPU=1,kGPU=2;
// Scene frames carry a tracked stereo view (game renders alternating eyes);
// kUiFrame stays the monoscopic flat-panel fallback (StereoMode=0).
constexpr std::uint32_t kSceneFrame=1,kUiFrame=2,kScopeFrame=3,kContextFrame=4;
// Game->host input context so the Touch mapping can switch between mission
// and menu bindings; kInputUnknown lets the host infer it from frame kinds.
constexpr LONG kInputUnknown=0,kInputMenu=1,kInputGame=2,kInputSuspended=3,kInputInventory=4,kInputMap=5;
// CPU compatibility arena. GPU images live in shared textures, not this array.
constexpr std::uint32_t kMaxWidth=3840,kMaxHeight=2160;
constexpr std::size_t kMaxImageBytes=kMaxWidth*kMaxHeight*4;
constexpr std::uint32_t kMaxGPUWidth=4096,kMaxGPUHeight=4096;
inline bool ValidImageDimensions(std::uint32_t width,std::uint32_t height,std::uint32_t transport){
    return width>=16&&height>=16&&
        (transport==kGPU?(width<=kMaxGPUWidth&&height<=kMaxGPUHeight):
         transport==kCPU&&width<=kMaxWidth&&height<=kMaxHeight);
}

#pragma pack(push,8)
struct EyeMetadata {
    std::uint32_t width,height,stride,tick;
    std::uint64_t frameId;
    double sensorTime;
    // Head pose in tracking space at source rendering time: x,y,z,w then xyz.
    float headOrientation[4];
    float headPosition[3];
    // Actual rendered projection tangents: left,right,up,down. All positive.
    float fov[4];
    // 1=stereo scene, 2=mono UI, 3=full-view mono scope, 4=native context list.
    std::uint32_t poseValid;
};
struct alignas(64) EyeFrame {
    volatile LONG sequence;
    std::uint32_t transport,transportEpoch,gpuSlot;
    EyeMetadata metadata;
};
struct alignas(64) SharedFrames {
    std::uint32_t magic,version,bytes,gamePid;
    volatile LONG captureEnabled,shutdown,hostReady,hostError;
    volatile LONG hostSubmittedFrames,hostVisible,hostHmdPresent,hostHeartbeatTick;
    // Published before hostReady=1; immutable for a given host session.
    float eyeOffset[2][3];
    float eyeFov[2][4];
    std::uint32_t recommendedWidth[2],recommendedHeight[2];
    // Panel placement in millimetres; zero keeps the host defaults.
    volatile LONG panelWidthMm,panelDistanceMm;
    // Version 6: host->game live tracking for in-process stereo steering.
    // trackingTick uses GetTickCount; a reader younger than 250 ms may steer.
    volatile LONG trackingTick;
    float trackingOrientation[4]; // x,y,z,w in LibOVR space
    float trackingPosition[3];    // metres, floor-level origin
    volatile LONG recenterRequest,recenterAck;
    volatile LONG inputContext;
    // Odd during a tracking publish; readers re-check after copying.
    volatile LONG trackingSequence;
    // Game->host heading relative to the game camera axes, radians toward right.
    volatile LONG movementSequence,movementTick;
    float movementYaw;
    // Padding keeps eyes 64-byte aligned; EyeFrame stores use aligned SSE.
    std::uint32_t reservedV6[1];
    // Host sampling time, protected by the same trackingSequence as the pose.
    double trackingSensorTime;
    // pack(8) caps member alignment on x86; reserve this padding explicitly.
    float trackingTurnYaw;
    volatile LONG nativeMenuReadyTick,menuCommandSequence,menuCommandAck,menuCommandTick,menuCommand;
    // Flags: cover-known1,covered2,left-only4,shield8,optic16,
    // native-stance-known32,native-crouched64. Layout/version unchanged.
    volatile LONG gameplaySequence,gameplayTick,gameplayFlags;
    // Host->game filtered intent: bit1 HUD, bit2 secondary trigger. The
    // trigger has passed the same mapper calibration/menu/focus consumption.
    volatile LONG hudSequence,hudTick,hudFlags;
    std::uint32_t reservedV13[2];
    EyeFrame eyes[2];
};
#pragma pack(pop)
static_assert(sizeof(LONG)==4,"IPC requires 32-bit interlocked integers");
static_assert(sizeof(EyeMetadata)==80,"IPC metadata ABI changed");
static_assert(offsetof(EyeFrame,metadata)==16,"IPC metadata alignment changed");
static_assert(offsetof(SharedFrames,trackingSensorTime)==192,"IPC tracking clock alignment changed");
static_assert(offsetof(SharedFrames,trackingTurnYaw)==200,"IPC virtual turn alignment changed");
static_assert(offsetof(SharedFrames,nativeMenuReadyTick)==204,"IPC native menu readiness alignment changed");
static_assert(offsetof(SharedFrames,gameplaySequence)==224&&offsetof(SharedFrames,gameplayFlags)==232,"IPC gameplay state alignment changed");
static_assert(offsetof(SharedFrames,hudSequence)==236&&offsetof(SharedFrames,hudFlags)==244,"IPC HUD intent alignment changed");
static_assert(offsetof(SharedFrames,eyes)==256,"IPC header ABI changed");
static_assert(sizeof(EyeFrame)==128&&sizeof(SharedFrames)==512,"IPC compact metadata layout changed");
static_assert(sizeof(EyeFrame)%64==0&&sizeof(SharedFrames)%64==0,"IPC cache-line alignment changed");
constexpr unsigned kEscapePromptShift=13,kEscapeIntentShift=5;
constexpr LONG kRecoveryIntent=128,kEjectLeft=1<<9,kEjectRight=1<<10;
// Physical inventory needs a boolean for a carried prop, leaving the
// second legacy pickup bit available for the current gun's manual loader.
constexpr LONG kCarryingProp=1<<7,kManualEject=1<<8;
// Simulation -> host only. The published hand mask denotes actual, gripped
// firearms. Grip input never emits the native use/pickup key in this mode.
constexpr LONG kPhysicalInventory=1<<15,kWeaponPrompt=1<<18;
// Bits 19..30 are feedback. The high bit carries a qualified prop use
// pulse while kWeaponPrompt reserves the native action from Y.
constexpr LONG kPropUse=static_cast<LONG>(0x80000000u);
constexpr unsigned kHeldShift=16;
inline void PublishHudIntent(SharedFrames& frames,bool visible,DWORD now,bool secondaryFire=false,unsigned pickupHand=2,bool vault=false,unsigned escapeActions=0,bool recovery=false,unsigned ejectHand=2){
    InterlockedIncrement(&frames.hudSequence);
    InterlockedExchange(&frames.hudFlags,(visible?1:0)|(secondaryFire?2:0)|(pickupHand<2?(4<<pickupHand):0)|(vault?16:0)|
        ((escapeActions&3)<<kEscapeIntentShift)|(recovery?kRecoveryIntent:0)|(ejectHand==0?kEjectLeft:ejectHand==1?kEjectRight:0));
    InterlockedExchange(&frames.hudTick,static_cast<LONG>(now));
    MemoryBarrier();InterlockedIncrement(&frames.hudSequence);
}
namespace Detail {
struct HostIntent {bool valid=false;DWORD tick=0;LONG flags=0,context=0;};
inline HostIntent ReadHostIntent(const SharedFrames& frames,DWORD now){
    const auto before=frames.hudSequence;MemoryBarrier();
    const auto pid=frames.gamePid;
    if(!before||(before&1)||frames.magic!=kMagic||frames.version!=kVersion||frames.bytes!=sizeof(SharedFrames)||
       !pid||!frames.captureEnabled||!frames.hostReady||frames.shutdown)return {};
    const auto tick=static_cast<DWORD>(frames.hudTick);const auto flags=frames.hudFlags,context=frames.inputContext;
    MemoryBarrier();
    if(before!=frames.hudSequence||frames.magic!=kMagic||frames.version!=kVersion||frames.bytes!=sizeof(SharedFrames)||
       frames.gamePid!=pid||!frames.captureEnabled||!frames.hostReady||frames.shutdown||context!=frames.inputContext||
         !tick||static_cast<LONG>(now-tick)<0||now-tick>100||(flags&~(LONG(127)|kRecoveryIntent|kEjectLeft|kEjectRight))||(flags&12)==12||
         ((flags&(kEjectLeft|kEjectRight))&&(flags&(kEjectLeft|kEjectRight))==(kEjectLeft|kEjectRight)))return {};
    return {true,tick,flags,context};
}
}
inline bool ReadHudIntent(const SharedFrames& frames,DWORD now){
    const auto intent=Detail::ReadHostIntent(frames,now);return intent.valid&&(intent.flags&1);
}
inline unsigned ReadEscapeIntent(const SharedFrames& frames,DWORD now){
    const auto intent=Detail::ReadHostIntent(frames,now);
    return intent.valid&&intent.context==kInputGame?(static_cast<unsigned>(intent.flags)>>kEscapeIntentShift)&3:0;
}
struct SecondaryFireIntent {bool valid=false,pressed=false;DWORD tick=0;};
inline bool ReadRecoveryIntent(const SharedFrames& frames,DWORD now){
    const auto intent=Detail::ReadHostIntent(frames,now);
    return intent.valid&&intent.context==kInputGame&&(intent.flags&kRecoveryIntent);
}
inline SecondaryFireIntent ReadVaultIntent(const SharedFrames& frames,DWORD now){
    const auto intent=Detail::ReadHostIntent(frames,now);
    if(!intent.valid||intent.context!=kInputGame)return {};
    return {true,(intent.flags&16)!=0,intent.tick};
}
inline SecondaryFireIntent ReadSecondaryFireIntent(const SharedFrames& frames,DWORD now){
    const auto intent=Detail::ReadHostIntent(frames,now);
    if(!intent.valid||intent.context!=kInputGame)return {};
    return {true,(intent.flags&2)!=0,intent.tick};
}
  struct PickupIntent {bool valid=false;unsigned hand=2;DWORD tick=0;unsigned eject=2;};
  inline PickupIntent ReadPickupIntent(const SharedFrames& frames,DWORD now){
      const auto intent=Detail::ReadHostIntent(frames,now);
      if(!intent.valid||intent.context!=kInputGame)return {};
      return {true,(intent.flags&4)?0u:(intent.flags&8)?1u:2u,intent.tick,(intent.flags&kEjectLeft)?0u:(intent.flags&kEjectRight)?1u:2u};
  }
// Optional game->host navigation bearing in the existing reserved words.
// Written under movementSequence; older hosts ignore it, stale data is inert.
inline bool ReadPointOfInterestYaw(const SharedFrames& f,DWORD now,float& yaw){
    const LONG before=f.movementSequence;MemoryBarrier();
    if(!before||(before&1)||f.magic!=kMagic||f.version!=kVersion||f.bytes!=sizeof(SharedFrames)||
       !f.captureEnabled||!f.hostReady||f.shutdown||f.inputContext!=kInputGame)return false;
    const auto bits=f.reservedV13[0],tick=f.reservedV13[1];float value;std::memcpy(&value,&bits,sizeof value);MemoryBarrier();
    if(before!=f.movementSequence||!tick||LONG(now-tick)<0||now-tick>200||!std::isfinite(value)||std::fabs(value)>3.141593f)return false;
    yaw=value;return true;
}
inline void MappingName(wchar_t* out,std::size_t count,DWORD pid) {
    swprintf(out,count,L"Local\\KaneLynch2VR-%lu",pid);
}
}
