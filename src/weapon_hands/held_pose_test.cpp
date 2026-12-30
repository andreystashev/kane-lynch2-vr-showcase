#include "held_pose.hpp"
#include "../reload_slide_capture_kl2.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace NativeCameraMath;
namespace P=HeldWeaponPose;
namespace W=NativeWeaponKL2Math;
namespace {
unsigned checks=0;
void Check(bool ok,const char* why){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
CameraPose Pose(Vec3 p={}){return {{{0,0,1},{0,1,0},{1,0,0}},p};}
CameraPose Yaw(CameraPose p,float a){const Quat q{0,std::sin(a/2),0,std::cos(a/2)};
    p.basis={Rotate(q,p.basis.forward),Rotate(q,p.basis.up),Rotate(q,p.basis.right)};return p;}
bool Near(Vec3 a,Vec3 b,float e){const auto d=Subtract(a,b);return Dot(d,d)<e*e;}
bool Near(CameraPose a,CameraPose b,float e){return Near(a.position,b.position,e)&&Near(a.basis.right,b.basis.right,.0002f)&&
    Near(a.basis.forward,b.basis.forward,.0002f)&&Near(a.basis.up,b.basis.up,.0002f);}

void CloseSupportReplay(){
    // Steam AK74. Both controllers, the native support socket and the
    // rendered trigger contact came from the same stereo pair.
    const CameraPose pointer{{{.87908f,-.45754f,-.13371f},{.44421f,.88806f,-.11843f},{-.17293f,-.04472f,-.98392f}},
                             {9817.1494f,1316.9443f,1338.8287f}};
    const CameraPose offhand{{{-.5458f,-.0133f,.83781f},{-.18764f,-.97254f,-.13768f},{-.81663f,.23235f,-.52832f}},
                             {9831.248f,1320.6113f,1337.5918f}};
    P::Definition d;
    d.key={1,2,3,4,5,6,7,8,9};d.category=4;d.canonical=true;d.supportCandidate=true;
    d.support={{{-.00252f,.63651f,-.77127f},{-.98104f,-.15103f,-.12144f},{.19378f,-.75634f,-.62482f}},
               {32.5946f,11.0615f,3.4955f}};
    d.grip={{{.9764872f,-.0117718f,-.2152579f},{.003488406f,.9992427f,-.03882138f},{-.2155512f,-.03715745f,-.9757876f}},
            {11.41547f,7.206345f,2.145172f}};
    d.marker={{{1,0,0},{0,1,0},{0,0,-1}},{-.08974f,.49555f,62.79574f}};
    Stable029Support::State state;
    state.valid=state.pressed=state.held=true;state.weight=1;state.socket=d.support;state.key=d.key;state.tick=1000;
    auto pose=P::Prepare(state,d,pointer,offhand,100,1016,22812,1,true,false);
    Check(pose.aligned&&pose.supportActive&&state.held,"compressed hands retain the same AK and foregrip contact");
    Vec3 ray;
    Check(PrimaryGripAlignment::Ray(pose.primary,pose.grip,d.marker,100,ray),"visible AK barrel also qualifies for Fire");
    const float error=std::acos(std::clamp(Dot(ray,pointer.basis.right)/NativeArmMath::Length(pointer.basis.right),-1.f,1.f))*57.2957795f;
    std::printf("AK close support replay: %.3f degrees\n",error);
    Check(error<.1f,"a 14.6 cm hand span cannot turn the AK sideways");
    const auto second=P::Prepare(state,d,pointer,pointer,100,1017,22812,1,true,false);
    Check(Near(second.primary,pose.primary,.001f)&&Near(second.support,pose.support,.001f),"same replay pose in both eyes");
    const auto full=W::ToWorld(pose.primary,d.support);
    const auto returned=P::Prepare(state,d,pointer,full,100,1032,22813,1,true,false);
    Check(returned.supportActive&&state.aimQuality>.999f,"normal foregrip leverage returns without a new grip press");
}
void EquipAimChecks(float units){
    // Align before an immediate trigger press can postpone acquisition.
    // Test both physical hands, both attachment slots and independent yaw.
    for(unsigned hand:{0u,1u})for(unsigned slot:{0u,1u})for(float yaw:{-1.9f,0.f,1.9f}){
        P::Definition d;d.category=4;d.authoredHand=slot;d.preview=true;
        d.key={1,2,3,4,5,6,7,8,9};d.grip=Yaw(Pose(Scale({.11f,.02f,.01f},units)),.216f);
        d.marker=Yaw(Pose(Scale({.61f,0,0},units)),3.14159265f);
        d.supportCandidate=true;d.support=Pose(Scale({.31f,0,0},units));
        const auto pointer=Yaw(Pose(Scale({1.f,1.3f,-2.f},units)),yaw);
        Stable029Support::State s;
        const auto preview=P::Prepare(s,d,pointer,Pose(),units,1000,1,1,true,false,nullptr,hand);
        Vec3 ray;
        Check(preview.aligned&&!preview.gripKnown&&!preview.supportActive&&!preview.candidateValid&&
              PrimaryGripAlignment::Ray(preview.primary,preview.grip,d.marker,units,ray)&&Dot(ray,pointer.basis.right)>.99999f,
              "fresh attachment aligns the mesh and shot without creating a persistent grip or foregrip");
        auto settled=d;settled.canonical=true;settled.preview=false;
        const auto ready=P::Prepare(s,settled,pointer,Pose(),units,1300,2,0,false,false,nullptr,hand);
        Check(ready.aligned&&ready.gripKnown&&Near(preview.primary,ready.primary,.0001f*units),
              "settling the same gun cannot change aim");
        d.preview=false;
        const auto missing=P::Prepare(s,d,pointer,Pose(),units,1316,3,1,false,false,nullptr,hand);
        Check(!missing.aligned&&Near(missing.primary,pointer,.0001f*units),"no preview persists without a verified attachment");
    }
}
void Run(float units,unsigned category){
    const W::GripKey key{1,2,3,4,5,6,7,8,1,9,10};
    const auto socket=Yaw(Pose({.08f*units,-.03f*units,.02f*units}),category<=1?0.f:.18f);
    const auto marker=Yaw(Pose({.3f*units,0,0}),3.14159265359f);
    W::SocketState retained;retained.valid=true;retained.key=key;retained.units=units;retained.socket=socket;
    retained.sourcePalm=Pose({.07f*units,-.02f*units,.025f*units});retained.palmKnown=true;
    const auto original=retained;
    CameraPose targetPalm[2]={Yaw(Pose({.07f*units,.01f*units,.025f*units}),0),retained.sourcePalm};
    targetPalm[0].basis.forward=Scale(targetPalm[0].basis.forward,-1);
    targetPalm[0].basis.up=Scale(targetPalm[0].basis.up,-1);
    {
        auto contact=retained;contact.oppositePalm=targetPalm[0];contact.oppositePalmKnown=true;
        P::Definition def;
        Check(P::Define(contact,key,9,category,Pose(),units,true,def),"opposite grip definition");
        auto moving=targetPalm[0];moving.position.x+=.014f*units;
        Stable029Support::State state;
        const auto first=P::Prepare(state,def,Pose(),Pose(),units,100,9,0,false,false,&targetPalm[0],0);
        const auto second=P::Prepare(state,def,Pose(),Pose(),units,116,10,0,false,false,&moving,0);
        Check(first.gripKnown&&second.gripKnown&&Near(first.grip,second.grip,.00001f*units)&&
              Near(first.primary,second.primary,.00001f*units),"eject finger animation cannot displace the mirrored gun or aiming wrist");
    }
    // Native item-to-attacher binding wins over an animated GPU item's WORLD.
    const auto wrist=Yaw(Pose({2*units,1.3f*units,-4*units}),.7f);
    const auto attacher=W::ToWorld(wrist,Pose({.02f*units,0,0}));
    const auto binding=W::ToLocal(attacher,W::ToWorld(wrist,socket));
    CameraPose item,authored;
    Check(P::AuthoredGrip(wrist,attacher,binding,item,authored)&&Near(authored,socket,.0001f*units),
          "native binding reproduces the authored handle independently of GPU WORLD");
    auto transient=item;transient.position.y+=.12f*units;transient=Yaw(transient,.22f);
    Check(!Near(W::ToLocal(wrist,transient),authored,.01f*units),"equip/cover WORLD is a distinguishable wrong calibration");
    for(unsigned hand=0;hand<2;++hand)for(unsigned turn=0;turn<180;++turn){
        const auto finalWrist=Yaw(Pose({2*units,1.2f*units,3*units}),float(turn)*.031f);
        CameraPose mapped;
        Check(P::MapGrip(socket,retained.sourcePalm,true,targetPalm[hand],true,hand,1,mapped),"both hands get one proved rigid palm contact");
        const auto gun=W::ToWorld(finalWrist,mapped);
        const auto palm=W::ToWorld(finalWrist,targetPalm[hand]);
        auto expectedContact=W::ToLocal(retained.sourcePalm,socket);
        if(hand!=1)expectedContact.position.z=-expectedContact.position.z;
        Check(Near(W::ToLocal(palm,gun),expectedContact,.0002f*units),
              "same-hand contact and opposite anatomical depth stay stable through world/stance rotation");
        if(hand==0&&turn==0){const auto legacy=Stable029Transfer::Item(finalWrist,socket,hand,1);
            Check(NativeArmMath::Length(Subtract(legacy.position,gun.position))>.005f*units,
                  "legacy Y-only translation misses the real left palm by centimetres");}
    }
    P::Definition definition;
    Check(P::Define(retained,key,9,category,marker,units,true,definition)&&definition.canonical,"same live asset retains canonical contact");
    {
        auto fixed=retained;fixed.targetPalm=targetPalm[1];fixed.targetPalmKnown=true;
        P::Definition stable;Check(P::Define(fixed,key,9,category,marker,units,true,stable)&&stable.targetPalmKnown,"same acquisition stores the source and visual primary palm together");
        Stable029Support::State firstState,changedState;
        const auto first=P::Prepare(firstState,stable,wrist,Pose(),units,1000,10,0,false,false,&targetPalm[1]);
        const auto crouchPalm=Yaw(Pose({.11f*units,-.05f*units,.06f*units}),.23f);
        const auto after=P::Prepare(changedState,stable,wrist,Pose(),units,1100,11,0,false,false,&crouchPalm);
        Check(Near(first.primary,after.primary,.0001f*units),"animated equip/crouch MCP pose cannot move the retained primary contact");
        W::SocketArchive archive;archive.Remember(fixed);W::SocketState restored;
        Check(archive.Restore(key,units,1200,restored)&&restored.targetPalmKnown&&Near(restored.targetPalm,fixed.targetPalm,.0001f*units),"switch-back restores both sides of the same authored hand contact");
    }
    definition.support=Pose({.32f*units,.02f*units,-.04f*units});definition.supportCandidate=true;
    Stable029Support::State support;
    bool wasHeld=false;
    for(unsigned frame=0;frame<240;++frame){
        const auto physical=Yaw(Pose({.42f*units,1.3f*units,0}),std::sin(float(frame)*.02f)*.6f);
        Stable029Support::State single;
        auto base=P::Prepare(single,definition,physical,Pose(),units,1000+frame*16,frame+1,0,false,false,&targetPalm[1]);
        auto secondary=W::ToWorld(base.primary,definition.support);
        if(frame>=30&&frame<160)secondary.position.z+=std::sin(float(frame-30)*.04f)*.08f*units;
        const float grip=frame>=8&&frame<180?1.f:0.f;
        if(frame==40){definition.drawAgeMs=5000;definition.supportCandidate=false;}
        const auto result=P::Prepare(support,definition,physical,secondary,units,1000+frame*16,frame+1,grip,
            category>1,false,&targetPalm[1]);
        Check(result.aligned==(category>1),"pistols preserve pointing; long-gun correction never expires with the last render");
        if(category>1){Check(result.alignment.afterDegrees<.05f,"canonical correction is unchanged while a second hand steers");
            if(frame>=20&&frame<180){Check(support.held&&result.supportActive,"missing new draw candidate does not drop an owned foregrip");wasHeld=true;}}
        CameraPose mapped;Check(P::MapGrip(socket,retained.sourcePalm,true,targetPalm[1],true,1,1,mapped),"final arm contact resolves");
        const auto gun=W::ToWorld(result.primary,mapped);
        Check(Near(W::ToLocal(W::ToWorld(result.primary,targetPalm[1]),gun),W::ToLocal(retained.sourcePalm,socket),.0002f*units),
              "support steering/release cannot change the primary hand-to-handle transform");
        if(frame>190)Check(Near(result.primary,base.primary,.0001f*units),"release returns to calibrated one-hand wrist, never the uncorrected joint");
        // Actual IK and Shot consumers use the same final wrist/item; no
        // separate gun-only correction or different firing transform exists.
        const std::uint32_t parents[5]={UINT32_MAX,0,1,2,0};
        std::array<NativeRigMath::Bone,5> bones{},solved{};
        for(auto& b:bones)b.basis=Pose().basis;
        bones[1].position={0,1.4f*units,0};bones[2].position={.22f*units,1.15f*units,0};
        bones[3].position=physical.position;bones[4].position={9*units,8*units,7*units};
        NativeRigMath::Result ik;
        Check(NativeRigMath::SolveArm(bones.data(),parents,5,1,2,3,result.primary,{0,-1,1},solved.data(),ik),"actual native arm IK accepts ordered contact/steering target");
        const CameraPose final{solved[3].basis,solved[3].position};CameraPose attachment;Vec3 muzzle,aim;
        Check(W::Shot(final,final,W::ToWorld(final,mapped),marker,units,attachment,muzzle,aim,true),"actual Fire muzzle uses the exact same mapped item");
        Check(!std::memcmp(&bones[4],&solved[4],sizeof(bones[4])),"unrelated body bone is untouched");
    }
    Check(category<=1||wasHeld,"long-gun sequence exercised a real latched foregrip");
    Check(!std::memcmp(&retained,&original,sizeof(retained)),"poses never replace canonical calibration with a steered/rendered wrist");
    auto other=key;++other.item;P::Definition changed;
    Check(P::Define(retained,other,9,category,marker,units,true,changed)&&!changed.canonical,"different item cannot inherit the old socket");
    other=key;other.root=0;
    Check(!P::Define(retained,other,9,category,marker,units,true,changed),"missing live source never becomes a contact definition");
}
void NewItemBeforeSettling(float units){
    const W::GripKey oldKey{1,2,3,4,5,6,7,8,1,9,10};
    W::SocketState retained;retained.valid=true;retained.key=oldKey;retained.units=units;
    retained.socket=Pose(Scale({.1f,.02f,.03f},units));
    retained.sourcePalm=Yaw(Pose(Scale({.07f,-.02f,.025f},units)),.35f);retained.palmKnown=true;
    const auto original=retained;
    auto newKey=oldKey;++newKey.item;++newKey.root;
    const auto rawGrip=Yaw(Pose(Scale({.11f,.01f,-.02f},units)),.06f);
    const auto nativePalm=Pose(Scale({.08f,-.01f,.015f},units));
    CameraPose stable,source,mapped,legacy;W::GripObservation observation;
    Check(W::StabilizeTrackedGrip(retained,newKey,rawGrip,units,1000,1,stable,observation,false,false)&&
          observation.bypassed&&Near(stable,rawGrip,.0001f*units),
          "new mission/equipping firearm keeps its live grip while its socket is unqualified");
    Check(P::MapGrip(stable,retained.sourcePalm,true,nativePalm,true,1,1,legacy)&&
          !Near(legacy,rawGrip,.01f*units),
          "legacy reuse of the previous item palm rotates or shifts the new pistol before settling");
    Check(P::ContactPalm(retained,newKey,units,nativePalm,true,source)&&
          !std::memcmp(&source,&nativePalm,sizeof(source)),
          "unqualified new item gets only its same-frame native palm, never archived MCP correction");
    Check(P::MapGrip(stable,source,true,nativePalm,true,1,1,mapped)&&Near(mapped,rawGrip,.0001f*units),
          "new pistol direction and placement survive the transition before canonical acquisition");
    Check(!std::memcmp(&retained,&original,sizeof(retained)),
          "previewing a new unqualified grip leaves the old socket intact for switch-back");
    CameraPose accepted,before;
    Check(P::ContactPalm(retained,oldKey,units,nativePalm,true,source)&&
          !std::memcmp(&source,&retained.sourcePalm,sizeof(source)),
          "exact retained item still uses the original accepted palm");
    Check(P::MapGrip(retained.socket,source,true,nativePalm,true,1,1,accepted)&&
          P::MapGrip(retained.socket,original.sourcePalm,true,nativePalm,true,1,1,before)&&
          !std::memcmp(&accepted,&before,sizeof(accepted)),
          "accepted same-item contact remains bit-for-bit unchanged");
    for(unsigned changed=0;changed<2;++changed){
        auto changedRig=oldKey;if(changed==0)++changedRig.rigModel;else ++changedRig.rigRest;
        Check(P::ContactPalm(retained,changedRig,units,nativePalm,true,source)&&
              !std::memcmp(&source,&nativePalm,sizeof(source)),
              "replaced character rig cannot reuse the old skeleton's MCP correction");
        P::Definition definition;
        Check(P::Define(retained,changedRig,changedRig.rigModel,0,Pose(),units,true,definition)&&!definition.canonical,
              "different rig model or rest revokes the old weapon socket definition");
    }
    Check(!P::ContactPalm(retained,newKey,units,nativePalm,false,source),
          "missing current palm cannot authorize a foreign retained correction");
    auto unknown=oldKey;unknown.rigRest=0;
    Check(!W::Known(unknown),"unknown skeleton identity cannot acquire a canonical grip");
}
void ShoulderBrace(float units){
    for(unsigned side:{0u,1u})for(unsigned category:{2u,4u,16u}){
        const CameraPose eye{{},Scale({3,1.7f,-5},units)};
        const auto frame=ShoulderStock::FromHead(eye,{},side,category);
        const Vec3 rear=Add(eye.position,Scale({frame.length-.04f,-.14f,side?-.115f:.115f},units));
        const Vec3 line=Scale({.31f,0,0},units),noise=Scale({0,.004f,0},units);
        ShoulderStock::Contact contact;
        Check(Near(ShoulderStock::Steer(contact,&frame,rear,line,units,1000),line,.00001f*units)&&contact.valid,
            "raising a supported long gun into either shoulder introduces no initial aiming bias");
        const auto original=contact;
        const auto quick=Scale({0,.018f,0},units);
        Check(Near(ShoulderStock::Steer(contact,&frame,Add(rear,quick),Subtract(line,quick),units,1010),
              Subtract(line,quick),.00001f*units)&&contact.strength==0,"rapid movement immediately releases stock smoothing");
        contact=original;
        const auto movingRear=ShoulderStock::Steer(contact,&frame,Add(rear,noise),Subtract(line,noise),units,1012);
        Check(std::fabs(movingRear.y)<.3f*noise.y&&std::fabs(NativeArmMath::Length(movingRear)-NativeArmMath::Length(Subtract(line,noise)))<.00001f*units,
            "a small rear-hand tremor with the front hand fixed is damped without changing the hand span");
        contact=original;
        const auto movingFront=ShoulderStock::Steer(contact,&frame,rear,Add(line,noise),units,1012);
        Check(movingFront.y>.45f*noise.y&&movingFront.y<.8f*noise.y,
            "front-hand movement still steers immediately at the longer shoulder-to-front lever");
        contact=original;
        const auto sweep=Add(line,Scale({0,.11f,0},units));
        Check(Near(ShoulderStock::Steer(contact,&frame,rear,sweep,units,1012),sweep,.00001f*units),
            "a deliberate large sweep is not filtered");
        contact=original;
        const Vec3 step=Scale({1.2f,-.25f,.6f},units);
        auto walked=frame;walked.eye.position=Add(eye.position,step);
        Check(Near(ShoulderStock::Steer(contact,&walked,Add(rear,step),line,units,1012),line,.00001f*units),
            "locomotion and crouch cannot pin the stock to an old world position");
        contact=original;
        const auto wrong=ShoulderStock::FromHead(eye,{},1-side,category);
        Check(Near(ShoulderStock::Steer(contact,&wrong,rear,line,units,1012),line,.00001f*units)&&!contact.valid,
            "cross-body aiming leaves the opposite shoulder free");
        contact=original;
        Check(Near(ShoulderStock::Steer(contact,&frame,Subtract(rear,Scale({0,.35f,0},units)),line,units,1012),line,.00001f*units)&&!contact.valid,
            "a hip-held gun bypasses stock steering");
        contact=original;
        Check(Near(ShoulderStock::Steer(contact,&frame,Add(rear,noise),Subtract(line,noise),units,1200),Subtract(line,noise),.00001f*units),
            "a tracking gap discards the previous shoulder contact");
        Check(Near(ShoulderStock::Steer(contact,nullptr,rear,line,units,1212),line,.00001f*units)&&!contact.valid,
            "disabling the stock bypasses the correction and releases the contact");
        const Stable029Support::Key key{1,2,3,4,5,6,7,8,9,side};
        const auto anchor=Pose(line),gun=Pose(rear);
        const auto front=Pose(Add(rear,line));
        Stable029Support::State support;
        CameraPose primary,other;
        const auto sample=[&](const CameraPose& wrist,unsigned tick,unsigned pair,float grip){
            return Stable029Support::AimedTargets(support,key,anchor,wrist,front,units,tick,pair,grip,true,false,primary,other,true,&frame);
        };
        Check(!sample(gun,1000,1,0)&&sample(gun,1012,2,1)&&sample(gun,1090,3,1)&&sample(gun,1135,4,1)&&
              support.stock.valid&&support.weight==1,"stock contact is integrated only on an acquired support grip");
        const auto tremor=Pose(Add(rear,noise));
        Check(sample(tremor,1147,5,1)&&Near(primary.position,tremor.position,.00001f*units)&&std::fabs(primary.basis.right.y)<.004f,
            "stabilized aim preserves the real wrist position and dampens the firing direction");
        const auto first=primary;
        Check(sample(tremor,1151,5,1)&&!std::memcmp(&first,&primary,sizeof(first)),"both eyes receive the exact same stock correction");
        sample(gun,1160,6,0);
        Check(!support.held&&!support.stock.valid,"letting go of the foregrip immediately retires shoulder contact");
    }
}
void MechanismAcquisitionPreflight(float units){
    const W::GripKey key{1,2,3,4,5,6,7,8,1,9,10};
    W::SocketState retained;retained.valid=true;retained.key=key;retained.units=units;
    retained.socket=Yaw(Pose(Scale({.08f,-.03f,.02f},units)),.35f);
    retained.sourcePalm=Pose(Scale({.07f,-.02f,.025f},units));retained.palmKnown=true;
    const auto palm=Yaw(retained.sourcePalm,.15f);
    const auto marker=Yaw(Pose(Scale({.3f,0,0},units)),3.14159265359f);
    for(unsigned category:{2u,3u,6u})for(float yaw:{0.f,1.2f,3.1f})for(bool held:{false,true}){
        P::Definition definition;
        Check(P::Define(retained,key,9,category,marker,units,true,definition),"long-gun mechanism preflight has a qualified authored socket");
        definition.support=Pose(Scale({.32f,.02f,-.04f},units));definition.supportCandidate=true;
        const auto physical=Yaw(Pose(Scale({.42f,1.3f,-.2f},units)),yaw);
        Stable029Support::State support;support.valid=true;support.held=held;support.pressed=true;support.weight=held?1.f:.4f;
        support.tick=1000;support.units=units;support.key=definition.key;support.socket=definition.support;
        const auto original=support;auto preview=support;
        const auto acquisition=P::Prepare(preview,definition,physical,Pose(),units,1016,7,1,false,false,&palm,1);
        Check(acquisition.aligned&&!acquisition.supportActive,"mechanism preflight aligns the primary wrist without capturing or steering a foregrip");
        Check(acquisition.alignment.beforeDegrees>28.f&&acquisition.alignment.beforeDegrees<29.f,"palm mapping plus authored socket supplies a real correction within the thirty-degree qualification");
        CameraPose mapped;PrimaryGripAlignment::Result expected;
        Check(P::MapGrip(definition.grip,definition.sourcePalm,true,palm,true,1,1,mapped)&&
            PrimaryGripAlignment::Align(category,physical,mapped,marker,units,expected)&&Near(acquisition.primary,expected.wrist,.0001f*units),
            "mechanism arbitration uses the same palm-mapped anatomical wrist as the primary pose solve");
        Check(!std::memcmp(&support,&original,sizeof(support)),"preflight on a copy preserves every bit of the real held or released support state");
        Check(!preview.valid&&!preview.held,"preview support state is isolated and cleared by the ineligible support path");
        const auto localBox=Pose(Scale({.25f,0,0},units));
        const auto visibleBox=W::ToWorld(acquisition.primary,localBox),rawBox=W::ToWorld(physical,localBox);
        const auto half=Scale(Vec3{.012599f,.0092226f,.0075661f},units);
        Check(ReloadSlideCaptureKL2::Contains(visibleBox.position,units,category,false,visibleBox.position,visibleBox.position,.04f,visibleBox,half,true),
            "a hand at the visible handle twenty-five centimetres from the aligned wrist captures the mechanism");
        Check(!ReloadSlideCaptureKL2::Contains(visibleBox.position,units,category,true,rawBox.position,rawBox.position,.04f,rawBox,half,true),
            "the old unaligned-controller frame misses that visible handle even with empty-chamber clearance");
    }
}
}
int main(){CloseSupportReplay();for(float units:{1.f,73.36f,100.f}){for(unsigned category:{0u,1u,2u,6u})Run(units,category);NewItemBeforeSettling(units);EquipAimChecks(units);MechanismAcquisitionPreflight(units);ShoulderBrace(units);}
    std::printf("KL2 unified held pose: %u checks PASS; both palms, native binding, foregrip/release, real IK/Shot consumers.\n",checks);}
