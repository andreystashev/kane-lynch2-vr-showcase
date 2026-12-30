#pragma once
#include "native_aim_kl2_math.hpp"
#include "native_weapon_kl2.hpp"
#include "native_weapon_obstacle_kl2_math.hpp"
namespace NativeAimKL2 {
using LogCallback=void(*)(const char*);
struct Endpoint {
    bool valid=false;
    NativeAimKL2Math::Pose pose{};
    NativeCameraMath::Vec3 point{};
    std::uint32_t tick=0,reference=0;
    std::uintptr_t world=0;
};
struct Stats {
    bool installed=false,enabled=false;
    std::uint64_t queries=0,hits=0,misses=0,rejected=0,selfRejected=0,threadRejected=0,rateLimited=0;
    std::uint32_t tick=0,thread=0;
};
// No additional hooks. Caller registers SimulationTick with the single
// NativeDual ControlWeapons hook; no GPU/worker may execute a collision query.
bool Install(LogCallback log);
void SetEnabled(bool enabled);
void SimulationTick(std::uintptr_t player);
// Rendering only: current line/owner/recenter/scene and <=50 ms certificate.
// Failure leaves output unchanged; no old projectile contact or range-dot.
bool ReadEndpoint(const NativeWeaponKL2::VisualSample& current,float units,Endpoint& output);
struct RenderRay {
    NativeCameraMath::Vec3 muzzle{},direction{},comparison{},contact{};
    float units=0,muzzlePreviewMetres=0;
    bool hasContact=false;
};
using RenderRays=std::array<RenderRay,2>;
// Snapshot the contacts once, before drawing or reading back either eye.
RenderRays SnapshotRenderRays(std::uint64_t pair,std::uint32_t ack,bool compareWrist);
struct Target {NativeWeaponKL2::VisualSample ray{};NativeCameraMath::Vec3 point{};bool hasContact=false;};
// The physical hand selects a controller; the qualified native inventory slot
// selects its source item. Use the current rendered muzzle for direction.
bool ReadTarget(std::uintptr_t player,std::uint64_t pair,std::uint32_t ack,float units,
                unsigned physicalHand,bool dualHeld,bool nativeLeftOnly,Target& output,Target* secondary=nullptr);
using WeaponRequest=NativeWeaponObstacleKL2Math::Request;
// Render publishes the unconstrained authored firearm pose, then consumes a
// simulation result. One collision result is retained for both eyes of a pair.
bool ConstrainWeapon(const WeaponRequest&,NativeCameraMath::CameraPose& target);
void SetWeaponCollisionEnabled(bool enabled);
struct WeaponCollisionStats {std::uint64_t requests=0,queries=0,contacts=0,applied=0,rejected=0,occludedSamples=0;
    std::uintptr_t item=0,model=0;unsigned hand=0,lastReject=0;float correctionMetres=0,liftDegrees=0;};
WeaponCollisionStats WeaponCollisions();
Stats Snapshot();
// Same qualified ROOM ABI, simulation callback only. Used for dropped
// magazines; the result is an actual downward collision, never HMD height.
bool TraceFloor(std::uintptr_t player,NativeCameraMath::Vec3 from,float units,float& floor);
std::uintptr_t SceneToken(std::uintptr_t player);
// First solid contact along a physical hand or a released gun's motion.
struct StrikeContact {
    bool blocked=false;
    std::uintptr_t actor=0;
    NativeCameraMath::Vec3 point{};
};
bool TraceStrike(std::uintptr_t player,NativeCameraMath::Vec3 from,NativeCameraMath::Vec3 to,
                 float units,std::uintptr_t flyingGun,StrikeContact& contact);
// Local eye clearance only; no ray from the invisible actor to the HMD.
using HeadSurface=NativeHeadClearanceKL2Math::Surface;
bool TraceHeadClearance(std::uintptr_t player,NativeCameraMath::Vec3 eye,float units,float& fade,unsigned& count,
    std::uint32_t reference=0,bool* penetrated=nullptr,HeadSurface* surface=nullptr,NativeCameraMath::Vec3 advance={});
bool TraceHeadMotion(std::uintptr_t player,NativeCameraMath::Vec3 from,NativeCameraMath::Vec3 to,float units,
    NativeCameraMath::Vec3& safe,bool& blocked,unsigned& count);
}
