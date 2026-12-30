#pragma once
#include "primary_alignment.hpp"
#include "stable_029.hpp"

// One definition of the held item's contact, consumed before either arm IK.
// A retained authored socket is asset data, not a previous rendered pose.
// Current ownership is proved by the native adapter on every call. Only a
// NEW foregrip acquisition needs a recent draw's authored supporting pose.
namespace HeldWeaponPose {
using namespace NativeCameraMath;
inline bool AuthoredGrip(const CameraPose& nativeWrist,const CameraPose& nativeAttacher,
                         const CameraPose& binding,CameraPose& item,CameraPose& grip){
    if(!ValidatePose(nativeWrist,.05f)||!ValidatePose(nativeAttacher,.05f)||!ValidatePose(binding,.05f))return false;
    const auto nextItem=NativeWeaponKL2Math::ToWorld(nativeAttacher,binding);
    const auto nextGrip=NativeWeaponKL2Math::ToLocal(nativeWrist,nextItem);
    if(!ValidatePose(nextItem,.05f)||!ValidatePose(nextGrip,.05f))return false;
    item=nextItem;grip=nextGrip;return true;
}
struct Definition {
    Stable029Support::Key key{};
    CameraPose grip{},marker{},support{},sourcePalm{},targetPalm{};
    unsigned category=UINT32_MAX;
    std::uint32_t drawAgeMs=UINT32_MAX;
    float nativeSeparationMetres=0;
    bool canonical=false,alignBarrel=true,supportCandidate=false,palmKnown=false,targetPalmKnown=false;
    unsigned authoredHand=1,selection=0;
    bool alignSidearm=false,preview=false;
    CameraPose oppositePalm{};
    bool oppositePalmKnown=false;
};
inline bool Define(const NativeWeaponKL2Math::SocketState& retained,
                   const NativeWeaponKL2Math::GripKey& current,std::uintptr_t rigModel,
                   unsigned category,const CameraPose& marker,float units,bool alignBarrel,
                   Definition& output){
    if(!NativeWeaponKL2Math::Known(current)||!rigModel||current.rigModel!=rigModel||!ValidatePose(marker,.05f)||
       !std::isfinite(units)||units<1||units>1000)return false;
    Definition next;
    next.key={current.player,rigModel,current.item,current.recenterAck,current.scene,
              current.root,current.model,current.marker,current.markerGeometry};
    next.category=category;next.marker=marker;next.alignBarrel=alignBarrel;next.authoredHand=current.hand;
    next.canonical=NativeWeaponKL2Math::RetainsSocket(retained,current,units)&&ValidatePose(retained.socket,.05f);
    if(next.canonical){next.grip=retained.socket;next.sourcePalm=retained.sourcePalm;next.palmKnown=retained.palmKnown;
        next.targetPalm=retained.targetPalm;next.targetPalmKnown=retained.targetPalmKnown;
        next.oppositePalm=retained.oppositePalm;next.oppositePalmKnown=retained.oppositePalmKnown;}
    output=next;return true;
}
// A new/equipping item can render before its canonical socket settles. The
// old retained state is intentionally preserved for switch-back, but its MCP
// frame must never correct a different item's current native grip.
inline bool ContactPalm(const NativeWeaponKL2Math::SocketState& retained,
                        const NativeWeaponKL2Math::GripKey& current,float units,
                        const CameraPose& nativePalm,bool nativeKnown,CameraPose& output){
    if(NativeWeaponKL2Math::RetainsSocket(retained,current,units)&&retained.palmKnown&&
       ValidatePose(retained.sourcePalm,.05f)){output=retained.sourcePalm;return true;}
    if(nativeKnown&&ValidatePose(nativePalm,.05f)){output=nativePalm;return true;}
    return false;
}
// Same-hand contact is the accepted rigid mapping. Opposite anatomy needs
// the grip's offset through the palm reflected as well: rotating both palm
// frames alone moves the gun to the other side of the LEFT hand. Preserve
// the proper weapon orientation; do not reflect the mesh or use a world bias.
inline bool MapGrip(const CameraPose& grip,const CameraPose& sourcePalm,bool sourceKnown,
                    const CameraPose& targetPalm,bool targetKnown,unsigned physical,unsigned authored,
                    CameraPose& output){
    if(physical>1||authored>1||!ValidatePose(grip,.05f))return false;
    if(sourceKnown&&targetKnown){
        CameraPose mapping;
        if(!ValidatePose(sourcePalm,.05f)||!ValidatePose(targetPalm,.05f)||
           !NativeWeaponKL2Math::ParentFrame(targetPalm,sourcePalm,mapping))return false;
        auto next=NativeWeaponKL2Math::ToWorld(mapping,grip);
        if(physical!=authored){
            auto offset=NativeWeaponKL2Math::Inverse(sourcePalm.basis,Subtract(grip.position,sourcePalm.position));
            offset.z=-offset.z;
            next.position=Add(targetPalm.position,NativeWeaponKL2Math::Transform(targetPalm.basis,offset));
        }
        if(!ValidatePose(next,.05f))return false;output=next;return true;
    }
    const CameraPose identity{{{0,0,1},{0,1,0},{1,0,0}},{}};
    output=Stable029Transfer::Item(identity,grip,physical,authored);return true;
}
// Standard KL2 item IDs: Zastava M85 = 29, AK74 = 32. The short
// receiver sits slightly outboard of the mirrored trigger-hand socket.
// Translate the item in its local lateral plane before IK and shot placement.
inline void FitTriggerHand(CameraPose& mapped,unsigned physical,unsigned selection,float units,unsigned category=UINT32_MAX){
    if(physical>1||!std::isfinite(units)||units<1||units>1000)return;
    if(category==1){
        // Additional 3 mm inward on either side along the rolled barrel.
        mapped.position=Add(mapped.position,Scale(mapped.basis.right,(physical?-.006f:.0135f)*units));
        return;
    }
    if(physical)return;
    // A small common clearance for the left palm skin. The receiver,
    // muzzle and support socket all derive from this same local pose.
    // M9 (Doretta) and the compact M85 predate the shared palm
    // clearance. Use their mirrored socket without that lateral bias.
    if(selection==8||selection==9||selection==29)return;
    // Type 88 needs another 4 mm toward the centre of the left palm.
    const float lateral=(selection==40||selection==43)&&category==3?.0065f:.0025f;
    if(selection)mapped.position=Add(mapped.position,Scale(mapped.basis.right,lateral*units));
    if(selection==13||selection==12||selection==14){
        // A long barrel turns a small wrist yaw into a large lateral
        // offset. Mirror the *handle plane* through the palm, not the
        // model origin. The fitted right grip sits 29 mm inside that plane.
        const auto palm=Scale(Vec3{.099723f,.002413f,-.001058f},units);
        const float depth=Dot(Subtract(mapped.position,palm),mapped.basis.right)/units;
        if(std::isfinite(depth)&&depth<.0265f&&depth>-.12f)
            mapped.position=Add(mapped.position,Scale(mapped.basis.right,(.0315f-depth)*units));
    }
}
inline bool TransferReady(const Definition& definition,const bool palms[2]){
    return definition.canonical&&definition.palmKnown&&palms[0]&&palms[1]&&
        Stable029Transfer::OneHanded(true,definition.category);
}
// The game authors a left supporting wrist relative to its right-hand
// weapon socket. Mirror that wrist across the barrel plane through the
// item origin for left carry. Mirroring its anatomical thumb axis as well
// keeps a proper rotation. Neither the gun nor either mesh is reflected.
inline bool SupportSocket(const Definition& d,const CameraPose& mapped,unsigned primary,CameraPose& out){
    if(primary>1||d.authoredHand!=1||!d.canonical||!d.supportCandidate||
       !ValidatePose(d.support,.05f)||!ValidatePose(mapped,.05f))return false;
    auto socket=d.support;
    if(primary==0){
        if(!d.palmKnown||!PrimaryGripAlignment::Applicable(d.category))return false;
        const auto axis=NativeWeaponKL2Math::ToWorld(d.grip,d.marker).basis.right;
        Vec3 normal;
        if(std::fabs(axis.x)<.8660254f||!NativeArmMath::Unit(Cross(axis,d.sourcePalm.basis.up),normal))return false;
        const auto mirror=[&](Vec3 v){return Subtract(v,Scale(normal,2.f*Dot(normal,v)));};
        socket.position=Add(d.grip.position,mirror(Subtract(socket.position,d.grip.position)));
        socket.basis={mirror(socket.basis.forward),Scale(mirror(socket.basis.up),-1.f),mirror(socket.basis.right)};
    }
    const auto next=NativeWeaponKL2Math::ToWorld(mapped,NativeWeaponKL2Math::ToLocal(d.grip,socket));
    if(!ValidatePose(next,.05f))return false;
    out=next;return true;
}
struct Targets {
    CameraPose primary{},support{},grip{},candidate{};
    PrimaryGripAlignment::Result alignment{};
    bool aligned=false,supportActive=false,gripKnown=false,candidateValid=false;
};
inline Targets Prepare(Stable029Support::State& supportState,const Definition& definition,
                       const CameraPose& physicalPrimary,const CameraPose& physicalSupport,
                       float units,std::uint32_t now,std::uint64_t pair,float grip,
                       bool supportEligible,bool reload,const CameraPose* targetPalm=nullptr,unsigned physicalHand=1,
                       const ShoulderStock::Frame* stock=nullptr){
    Targets next;next.primary=physicalPrimary;
    if(physicalHand>1||definition.authoredHand>1){supportState={};return next;}
    CameraPose mapped=definition.grip;
    // The native finger/MCP pose changes during equip and crouch. Keep both
    // sides of the acquired hand contact from one coherent pose; using
    // a retained source with a new animated palm moved the gun in the hand.
    if(definition.canonical){
        if(physicalHand==definition.authoredHand&&definition.targetPalmKnown)targetPalm=&definition.targetPalm;
        if(physicalHand!=definition.authoredHand&&definition.oppositePalmKnown)targetPalm=&definition.oppositePalm;
    }
    // During equip a verified attachment may already define the barrel
    // angle. It cannot grant a persistent grip, collision or support latch.
    const bool orient=definition.canonical||definition.preview;
    if(orient&&!MapGrip(definition.grip,definition.sourcePalm,definition.palmKnown,
        targetPalm?*targetPalm:CameraPose{},targetPalm!=nullptr,physicalHand,definition.authoredHand,mapped)){supportState={};return next;}
    if(orient)FitTriggerHand(mapped,physicalHand,definition.selection,units,definition.category);
    next.grip=mapped;next.gripKnown=definition.canonical;
    if(orient&&definition.alignBarrel&&PrimaryGripAlignment::Align(definition.category,
        physicalPrimary,mapped,definition.marker,units,next.alignment,definition.alignSidearm)){
        next.primary=next.alignment.wrist;next.aligned=true;
    }
    if(!supportEligible||definition.authoredHand!=1||
       (physicalHand==0&&(!targetPalm||!definition.palmKnown||!PrimaryGripAlignment::Applicable(definition.category)))){
        supportState={};return next;
    }
    next.candidateValid=SupportSocket(definition,mapped,physicalHand,next.candidate);
    auto key=definition.key;key.primaryHand=physicalHand;
    CameraPose aimed;
    next.supportActive=Stable029Support::AimedTargets(supportState,key,next.candidate,
        next.primary,physicalSupport,units,now,pair,grip,supportEligible,reload,aimed,next.support,
        next.candidateValid,PrimaryGripAlignment::Applicable(definition.category)?stock:nullptr);
    if(next.supportActive)next.primary=aimed;
    return next;
}
}
