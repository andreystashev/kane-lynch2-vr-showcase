#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "native_body_kl2.hpp"
#include "native_body_math.hpp"
#include "native_human_shield_kl2.hpp"
#include <atomic>

namespace NativeBodyKL2 {
namespace {
using namespace NativeCameraMath;
struct Context {
    bool valid=false;
    CameraPose eye{};Vec3 lean{};
    std::uint64_t pairId=0;
    float units=100.f;
    bool faceView=true;
    std::uint32_t recenterAck=UINT32_MAX;
    DWORD tick=0;
    NativeBodyMath::FollowState follow{};
    NativeBodyMath::LeanState leanFollow{};
    NativeHumanShieldKL2::Snapshot shield{};
    DWORD shieldTick=0;
    std::uint64_t shieldPair=0;
};
thread_local Context context;
std::atomic<std::uint64_t> frames{0},adjusted{0},rotated{0},rejected{0},lastPair{0};
std::atomic<std::uint64_t> shoulderMeasured{0},shoulderFallback{0};
std::atomic<std::uint64_t> headAligned{0},headAlignRejected{0};
std::atomic<std::uintptr_t> lastPlayer{0};
std::atomic<DWORD> lastThread{0};
std::atomic<float> lastYaw{0.f},lastCorrection{0.f};
std::atomic<float> lastRawTorsoYaw{0.f},lastAnimationYaw{0.f};
std::atomic<float> lastBindYawOffset{0.f};
std::atomic<float> lastHeadShift[2]{},lastHeadError[3]{};
std::atomic<std::uint64_t> shieldFramePreserved{0};
std::atomic<std::uintptr_t> shieldVictim{0};
bool ReadNative(std::uintptr_t at,void* out,std::size_t bytes){
    SIZE_T got=0;return NativeWeaponKL2Ownership::Address(at,bytes)&&
        ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),out,bytes,&got)&&got==bytes;
}
}

void SetFrame(const CameraPose& trackedEye,std::uint64_t pairId,float units,bool faceView,std::uint32_t recenterAck,Vec3 lean) {
    if(!ValidatePose(trackedEye)||!pairId||!std::isfinite(units)||units<1.f||units>1000.f) {
        ClearFrame();return;
    }
    const DWORD now=GetTickCount();
    if(context.recenterAck!=recenterAck||context.units!=units||context.faceView!=faceView||
       (context.tick&&now-context.tick>300)||pairId<context.pairId){context.follow={};context.leanFollow={};}
    context.valid=true;context.eye=trackedEye;context.pairId=pairId;
    context.units=units;context.tick=now;context.recenterAck=recenterAck;++frames;
    context.faceView=faceView;bool moving=false;
    for(int key:{'W','A','S','D'})if(GetAsyncKeyState(key)&0x8000)moving=true;
    context.lean={};NativeBodyMath::LeanBudget(context.leanFollow,lean,units,moving,pairId,now,context.lean);
}
void ClearFrame(){context.valid=false;}
Vec3 Lean(std::uintptr_t player){return context.valid&&context.follow.player==player&&!context.shield.active&&GetTickCount()-context.tick<=100?context.lean:Vec3{};}
bool HumanShieldFrame(std::uintptr_t player,std::uint64_t pairId){
    return context.valid&&context.shield.active&&context.shield.player==player&&context.shieldPair==pairId&&
        GetTickCount()-context.shieldTick<=100;
}
bool Adjust(std::uintptr_t player,const CameraPose& rawRoot,Vec3 rawHeadLocal,Vec3 rawShoulderLine,
            Vec3 bindShoulderLine,CameraPose& correctedRoot,const Vec3* headCentre) {
    if(!context.valid||GetTickCount()-context.tick>100)return false;
    context.shield={};context.shieldPair=context.pairId;context.shieldTick=GetTickCount();
    const auto image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    NativeHumanShieldKL2::Snapshot shield;
    if(NativeHumanShieldKL2::CaptureOwned(image,player,ReadNative,shield)){
        if(!NativeHumanShieldKL2::PreserveRoot(shield,player,rawRoot,context.follow,correctedRoot)){
            ++rejected;return false;
        }
        // Both actors are positioned by the native paired animation/mover.
        // Rotating/translating only the player's rendered root disconnects it
        // from the victim. Preserve native pair space before BOTH overrides.
        context.shield=shield;shieldVictim=shield.victim;++shieldFramePreserved;++adjusted;
        lastPlayer=player;lastPair=context.pairId;lastThread=GetCurrentThreadId();lastCorrection=0;
        float yaw=0;if(NativeBodyMath::Heading(rawRoot.basis.forward,yaw))lastYaw=yaw*180.f/NativeBodyMath::Pi;
        for(auto& value:lastHeadShift)value=0;
        if(headCentre&&Finite(rawHeadLocal)&&Finite(*headCentre)){
            const auto error=Scale(Subtract(Add(rawRoot.position,NativeBodyMath::Transform(rawRoot.basis,rawHeadLocal)),*headCentre),1.f/context.units);
            lastHeadError[0]=error.x;lastHeadError[1]=error.y;lastHeadError[2]=error.z;
        }
        return true;
    }
    auto follow=context.follow;CameraPose next,facing;
    if(!Finite(rawHeadLocal)||Dot(rawHeadLocal,rawHeadLocal)>16.f*context.units*context.units||
       !NativeBodyMath::FacingView(player,follow,rawRoot,rawShoulderLine,bindShoulderLine,context.eye,facing)||
       !NativeBodyMath::Adjust(follow,player,rawRoot,rawHeadLocal,rawShoulderLine,bindShoulderLine,facing,
                               context.pairId,context.tick,next,context.faceView)) {
        ++rejected;return false;
    }
    if(headCentre) {
        const Vec3 before=next.position;
        const auto baselineHead=Subtract(*headCentre,context.lean);
        if(!NativeBodyMath::AlignHead(next,rawHeadLocal,baselineHead,context.units,next)) {
            ++headAlignRejected;++rejected;return false;
        }
        const Vec3 error=Scale(Subtract(Add(next.position,NativeBodyMath::Transform(next.basis,rawHeadLocal)),baselineHead),1.f/context.units);
        lastHeadShift[0]=(next.position.x-before.x)/context.units;
        lastHeadShift[1]=(next.position.z-before.z)/context.units;
        lastHeadError[0]=error.x;lastHeadError[1]=error.y;lastHeadError[2]=error.z;++headAligned;
    }
    correctedRoot=next;context.follow=follow;
    const float correction=NativeBodyMath::Wrap(context.follow.yaw-context.follow.rawTorsoYaw);
    lastPlayer=player;lastPair=context.pairId;lastThread=GetCurrentThreadId();
    lastYaw=context.follow.yaw*180.f/NativeBodyMath::Pi;
    lastCorrection=correction*180.f/NativeBodyMath::Pi;
    lastRawTorsoYaw=context.follow.rawTorsoYaw*180.f/NativeBodyMath::Pi;
    lastAnimationYaw=context.follow.animationYaw*180.f/NativeBodyMath::Pi;
    lastBindYawOffset=context.follow.bindYawOffset*180.f/NativeBodyMath::Pi;
    if(context.follow.shoulderMeasured)++shoulderMeasured;else ++shoulderFallback;
    ++adjusted;if(std::fabs(correction)>1e-5f)++rotated;
    return true;
}
Stats Snapshot() {
    Stats result{};result.frames=frames;result.adjusted=adjusted;result.rotated=rotated;
    result.rejected=rejected;result.player=lastPlayer;result.pairId=lastPair;result.threadId=lastThread;
    result.yawDegrees=lastYaw;result.correctionDegrees=lastCorrection;
    result.shoulderMeasured=shoulderMeasured;result.shoulderFallback=shoulderFallback;
    result.headAligned=headAligned;result.headAlignRejected=headAlignRejected;
    for(unsigned axis=0;axis<2;++axis)result.headShiftMetres[axis]=lastHeadShift[axis];
    for(unsigned axis=0;axis<3;++axis)result.headErrorMetres[axis]=lastHeadError[axis];
    result.rawTorsoYawDegrees=lastRawTorsoYaw;result.animationYawDegrees=lastAnimationYaw;
    result.bindYawOffsetDegrees=lastBindYawOffset;
    result.shieldFramePreserved=shieldFramePreserved;result.shieldVictim=shieldVictim;return result;
}
}
