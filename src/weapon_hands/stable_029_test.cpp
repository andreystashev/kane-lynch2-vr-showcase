// Regression tests for hand transfer, foregrip control and arm reach.
#include "stable_029.hpp"

#include <cstdio>
#include <cstdlib>
using namespace Stable029Support;
namespace {unsigned checks=0;void Check(bool ok,const char* text){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
CameraPose Pose(Vec3 p={}){return {{{0,0,1},{0,1,0},{1,0,0}},p};}
bool Near(Vec3 a,Vec3 b){const auto d=Subtract(a,b);return Dot(d,d)<1e-5f;}}
namespace {
void ArmAnchorChecks(float units){
    using NativeRigMath::Bone;
    const std::uint32_t parents[8]={UINT32_MAX,0,1,2,3,4,1,0};
    std::array<Bone,8> original{},ordinary{},anchored{};
    for(auto& bone:original)bone.basis=Pose().basis;
    original[1].position={0,1.5f*units,0};original[2].position={.25f*units,1.3f*units,0};
    original[3].position={.5f*units,1.5f*units,0};
    original[4].position=Add(original[3].position,{.03f*units,0,.01f*units});
    original[5].position=Add(original[4].position,{.02f*units,-.005f*units,0});
    original[6].position={.05f*units,1.45f*units,0};original[7].position={5*units,2*units,units};
    const auto untouched=original;
    Vec3 nativePole;
    const NativeArmMath::Joints reference{original[1].position,original[2].position,original[3].position};
    Check(AuthoredPole(reference,reference.shoulder,reference.wrist,nativePole)&&nativePole.y<-.99f,"authored foregrip retains native downward elbow plane");
    NativeArmMath::Joints reproduced;Check(NativeArmMath::Solve(reference,reference.wrist,nativePole,reproduced)&&Near(reproduced.elbow,reference.elbow),"unchanged foregrip reproduces the native elbow, not an outward bend");
    for(unsigned step=0;step<48;++step){const float angle=float(step)*.10f;
        const Vec3 goal=Add(reference.shoulder,{std::cos(angle)*.5f*units,0,std::sin(angle)*.5f*units});
        Check(AuthoredPole(reference,reference.shoulder,goal,nativePole)&&nativePole.y<-.99f,"swept foregrip preserves native elbow side around the shoulder");}
    CameraPose rolled=Pose(reference.wrist);const Quat roll{1,0,0,0};
    rolled.basis={Rotate(roll,rolled.basis.forward),Rotate(roll,rolled.basis.up),Rotate(roll,rolled.basis.right)};
    Check(AuthoredWristPole(reference,Pose().basis,rolled,reference.shoulder,nativePole)&&nativePole.y>.99f,
        "elbow plane follows a rolled supporting wrist instead of imposing a full forearm twist");
    auto held=original,seeded=original;held[2].position.y+=.2f*units;held[1].position.x+=.05f*units;
    NativeRigMath::ArmHelpers noHelpers;
    Check(SeedAuthoredArm(held.data(),original.data(),parents,8,1,noHelpers,seeded.data())&&Near(seeded[1].position,held[1].position)&&
        Near(Subtract(seeded[2].position,seeded[1].position),Subtract(original[2].position,original[1].position)),"held foregrip replaces stale idle arm with translated native two-hand pose");
    Check(std::memcmp(&seeded[7],&held[7],sizeof(held[7]))==0,"seeding does not move unrelated body bones");
    const auto socket=Pose({.3f*units,0,0}),itemSocket=Pose({.06f*units,-.02f*units,0});
    auto gun=Pose({.6f*units,1.5f*units,0});
    auto target=NativeWeaponKL2Math::ToWorld(gun,socket);
    NativeRigMath::Result result;NativeRigMath::ArmOptions options;ArmAnchor observation;
    Check(NativeRigMath::SolveArm(original.data(),parents,8,1,2,3,target,{0,-1,1},ordinary.data(),result,options)&&result.clamped,
        "ordinary supporting arm clamps a correctly frozen foregrip target");
    Check(NativeArmMath::Length(Subtract(ordinary[3].position,target.position))>.2f*units,
        "ordinary arm reach creates visible hand-to-foregrip separation despite a held socket");
    Check(SolveAnchoredArm(original.data(),parents,8,1,2,3,target,{0,-1,1},anchored.data(),result,options,units,observation)&&
        observation.adjusted&&Near(anchored[3].position,target.position),"held end-effector remains on the foregrip beyond native arm reach");
    Check(Near(anchored[1].position,original[1].position)&&std::memcmp(&anchored[7],&original[7],sizeof(Bone))==0,
        "support reach adjustment preserves the shoulder and unrelated body/scene bones");
    const auto expectedLocal=NativeWeaponKL2Math::ToLocal(itemSocket,socket);
    for(unsigned step=0;step<4;++step){
        const float angle=step*.2f;const Quat rotation{0,std::sin(angle*.5f),0,std::cos(angle*.5f)};
        gun.position.x=(.5f+.03f*step)*units;
        gun.basis={Rotate(rotation,Pose().basis.forward),Rotate(rotation,Pose().basis.up),Rotate(rotation,Pose().basis.right)};
        target=NativeWeaponKL2Math::ToWorld(gun,socket);
        Check(SolveAnchoredArm(original.data(),parents,8,1,2,3,target,{0,-1,1},anchored.data(),result,options,units,observation),
            "bounded moving/rotating held gun can solve its supporting arm");
        const auto item=NativeWeaponKL2Math::ToWorld(gun,itemSocket);
        const auto actualLocal=NativeWeaponKL2Math::ToLocal(item,{anchored[3].basis,anchored[3].position});
        Check(Near(actualLocal.position,expectedLocal.position)&&Near(actualLocal.basis.up,expectedLocal.basis.up)&&
            Near(actualLocal.basis.right,expectedLocal.basis.right),"rendered support wrist retains one exact item-local foregrip pose while gun moves");
        const auto handLocal=NativeRigMath::Inverse(anchored[3].basis,Subtract(anchored[4].position,anchored[3].position));
        Check(Near(handLocal,NativeRigMath::Inverse(original[3].basis,Subtract(original[4].position,original[3].position)))&&
            std::fabs(NativeArmMath::Length(Subtract(anchored[5].position,anchored[4].position))-
                      NativeArmMath::Length(Subtract(original[5].position,original[4].position)))<1e-4f,
            "reach adjustment preserves wrist-local MCP placement and finger segment lengths");
        bool valid=true;for(const auto& bone:anchored)valid=valid&&ValidatePose({bone.basis,bone.position},.05f);
        Check(valid,"draw-local adjusted arm keeps orthonormal proper native bases");
    }
    target=Pose({.4f*units,1.4f*units,0});
    NativeRigMath::SolveArm(original.data(),parents,8,1,2,3,target,{0,-1,1},ordinary.data(),result,options);
    Check(SolveAnchoredArm(original.data(),parents,8,1,2,3,target,{0,-1,1},anchored.data(),result,options,units,observation)&&
        !observation.adjusted&&std::memcmp(ordinary.data(),anchored.data(),sizeof(ordinary))==0,
        "already reachable held wrist is bitwise ordinary IK");
    const auto before=anchored;target.position={2*units,1.5f*units,0};
    Check(!SolveAnchoredArm(original.data(),parents,8,1,2,3,target,{0,-1,1},anchored.data(),result,options,units,observation)&&
        observation.boundsRejected&&std::memcmp(before.data(),anchored.data(),sizeof(before))==0,
        "extreme reach fails atomically instead of unbounded stretching or body translation");
    Check(std::memcmp(untouched.data(),original.data(),sizeof(original))==0,"native input pose remains read-only throughout foregrip solving");
}
void PrimaryWristPreservedChecks(float units){
    // Original qualified Lynch rig parent tree used by native hands fixtures:
    // left upper/lower/wrist18/19/20, right10/11/12, left twists22/23.
    const std::uint32_t parents[]={255,0,1,2,3,4,5,6,7,4,9,10,11,12,10,14,9,4,17,18,19,20,18,22,17,3,1,1,27,28,29,1,31,32,33,0,7,36,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,52,7,7,7,7,7,7,7,7,12,62,63,12,65,66,12,68,69,12,71,72,12,74,75,20,77,78,20,80,81,20,83,84,20,86,87,20,89,90,4,4,4,1,1,1,1,1,1,28,32};
    constexpr unsigned count=sizeof(parents)/sizeof(parents[0]);
    std::array<NativeRigMath::Bone,count> source{},output{};
    for(auto& bone:source)bone.basis=Pose().basis;
    source[18].position={0,1.5f*units,0};source[19].position={.25f*units,1.3f*units,0};
    source[20].position={.5f*units,1.5f*units,0};source[21].position={.53f*units,1.5f*units,.01f*units};
    source[22].position=source[19].position;source[23].position={.4f*units,1.4f*units,0};
    source[10].position={-.35f*units,1.5f*units,0};source[11].position={-.4f*units,1.2f*units,.2f*units};
    source[12].position={-.35f*units,1.2f*units,.45f*units};
    const Quat rotation{0,std::sin(.2f),0,std::cos(.2f)};
    source[12].basis={Rotate(rotation,Pose().basis.forward),Rotate(rotation,Pose().basis.up),Rotate(rotation,Pose().basis.right)};
    NativeRigMath::ArmOptions options;options.helpers.foreTwist=22;options.helpers.foreTwist1=23;
    NativeRigMath::Result result;ArmAnchor observation;const auto untouched=source;
    Check(SolveAnchoredArm(source.data(),parents,count,18,19,20,Pose({.9f*units,1.5f*units,0}),
        {0,-1,1},output.data(),result,options,units,observation)&&observation.adjusted,
        "both-arm Lynch rig exercises held left reach adjustment with native forearm helpers");
    bool unrelated=true;for(unsigned i=0;i<count;++i)if(!NativeRigMath::AffectedByArm(i,18,parents,options.helpers))
        unrelated=unrelated&&!std::memcmp(&source[i],&output[i],sizeof(source[i]));
    Check(unrelated&&!std::memcmp(&source[12],&output[12],sizeof(source[12])),
        "held left reach adjustment never changes primary right wrist orientation, position or other-arm bones");
    Check(!std::memcmp(source.data(),untouched.data(),sizeof(source)),"both-arm reach solve leaves native source skeleton unchanged");
}
void TwoHandAimChecks(float units){
    const Key key{1,2,3,4,5,6,7,8,9};
    const auto socket=Pose({.34f*units,.055f*units,-.04f*units});
    for(float roll:{-.8f,0.f,.7f})for(float yaw:{-.6f,0.f,.6f})for(float pitch:{-.45f,0.f,.45f}){
        auto gun=Pose({1.2f*units,1.4f*units,-2.3f*units});
        const Quat twist{std::sin(roll*.5f),0,0,std::cos(roll*.5f)};
        gun.basis={Rotate(twist,gun.basis.forward),Rotate(twist,gun.basis.up),Rotate(twist,gun.basis.right)};
        const Quat y{0,std::sin(yaw*.5f),0,std::cos(yaw*.5f)},p{0,0,std::sin(pitch*.5f),std::cos(pitch*.5f)};
        const auto turn=Multiply(y,p);
        const auto line=Rotate(turn,NativeWeaponKL2Math::Transform(gun.basis,socket.position));
        const auto physical=Pose(Add(gun.position,Scale(line,1.3f)));
        CameraPose aimed;float quality=0;
        Check(AimSupport(gun,socket.position,line,units,aimed,quality)&&quality==1,"qualified physical hand line defines a full two-hand steering swing");
        const auto fitted=NativeWeaponKL2Math::ToWorld(aimed,socket);
        const auto fitDelta=Subtract(fitted.position,aimed.position);
        Check(Dot(Scale(fitDelta,1.f/std::sqrt(Dot(fitDelta,fitDelta))),Scale(line,1.f/std::sqrt(Dot(line,line))))>.99999f,
            "authored off-axis support vector, not wrist +X, follows yaw and pitch of physical hands");
        Check(!std::memcmp(&aimed.position,&gun.position,sizeof(Vec3)),"two-hand aiming preserves primary physical grip position exactly");
        Check(std::fabs(std::sqrt(Dot(fitDelta,fitDelta))-std::sqrt(Dot(socket.position,socket.position)))<.0001f*units,
            "physical hand spacing never scales the authored foregrip length");
        // Rodrigues' minimal swing has no rotation about its own source/dest
        // line beyond that needed to map them; it transports every basis row.
        const auto sourceLine=NativeWeaponKL2Math::Transform(gun.basis,socket.position);
        const auto axis=Cross(Scale(sourceLine,1.f/std::sqrt(Dot(sourceLine,sourceLine))),Scale(line,1.f/std::sqrt(Dot(line,line))));
        const float axisLength=std::sqrt(Dot(axis,axis));
        if(axisLength>.001f)Check(std::fabs(Dot(aimed.basis.up,Scale(axis,1.f/axisLength))-Dot(gun.basis.up,Scale(axis,1.f/axisLength)))<.0001f,
            "minimal swing retains controller roll instead of replacing it with world-up");
        State state;state.key=key;state.valid=state.pressed=state.held=true;state.units=units;state.tick=1000;
        state.socket=socket;state.weight=1;CameraPose outputGun,outputSupport;
        Check(AimedTargets(state,key,socket,gun,physical,units,1016,1,1,true,false,outputGun,outputSupport),"held foregrip produces coupled primary/support targets");
        Check(Near(outputGun.basis.right,aimed.basis.right)&&Near(outputSupport.position,fitted.position),"full held target uses one authored two-hand transform for both wrists");
        const auto frozenGun=outputGun,frozenSupport=outputSupport;auto changedNative=socket;changedNative.position.y+=.05f*units;
        auto nextController=physical;nextController.position.z+=.03f*units;
        Check(AimedTargets(state,key,changedNative,gun,nextController,units,1020,1,1,true,false,outputGun,outputSupport)&&
            !std::memcmp(&frozenGun,&outputGun,sizeof(CameraPose))&&!std::memcmp(&frozenSupport,&outputSupport,sizeof(CameraPose)),
            "second eye of the same stereo pair reuses bitwise identical steering and support targets");
        Check(Near(state.socket.position,socket.position),"a steered frame or changed animation candidate cannot feed back into the frozen authored socket");
        Check(AimedTargets(state,key,changedNative,gun,nextController,units,1032,2,1,true,false,outputGun,outputSupport,false)&&state.held,
            "new pair follows physical offhand motion and retains a same-source grip through a transient invalid candidate");
        const auto heldGun=outputGun;
        Check(AimedTargets(state,key,socket,gun,nextController,units,1032,3,0,true,false,outputGun,outputSupport)&&!state.held&&
            Near(outputGun.basis.right,heldGun.basis.right),"release at the same physical instant does not jump the gun orientation");
        Check(AimedTargets(state,key,socket,gun,nextController,units,1092,4,0,true,false,outputGun,outputSupport)&&state.weight>.49f&&state.weight<.51f,
            "release blends both hand targets back over120ms");
        auto movingPrimary=gun;movingPrimary.position.z+=.12f*units;
        const Quat shift{0,std::sin(.05f),0,std::cos(.05f)};
        movingPrimary.basis={Rotate(shift,gun.basis.forward),Rotate(shift,gun.basis.up),Rotate(shift,gun.basis.right)};
        Check(AimedTargets(state,key,socket,movingPrimary,nextController,units,1108,5,0,true,false,outputGun,outputSupport)&&
            !std::memcmp(&outputGun.position,&movingPrimary.position,sizeof(Vec3)),
            "release correction stays controller-local and follows new primary motion instead of freezing a world pose");
        Check(!AimedTargets(state,key,socket,gun,nextController,units,1152,6,0,true,false,outputGun,outputSupport)&&
            !std::memcmp(&outputGun,&gun,sizeof(gun)),"completed release restores exact independent primary-controller pose");
    }
    auto gun=Pose({0,1.5f*units,0});const auto physical=NativeWeaponKL2Math::ToWorld(gun,socket);
    State state;CameraPose a,b;
    Check(!AimedTargets(state,key,socket,gun,physical,units,1000,1,1,true,false,a,b)&&!state.held,"startup held button cannot acquire two-hand steering");
    AimedTargets(state,key,socket,gun,physical,units,1016,2,0,true,false,a,b);
    Check(AimedTargets(state,key,socket,gun,physical,units,1032,3,1,true,false,a,b)&&state.held,"fresh near authored grip edge starts blended steering");
    for(unsigned i=0;i<9;++i){
        auto changed=key;switch(i){case 0:++changed.player;break;case 1:++changed.model;break;case 2:++changed.weapon;break;
            case 3:++changed.reference;break;case 4:++changed.scene;break;case 5:++changed.root;break;case 6:++changed.weaponModel;break;
            case 7:++changed.marker;break;default:++changed.markerGeometry;}
        auto copy=state;
        Check(!AimedTargets(copy,changed,socket,gun,physical,units,1032,3,1,true,false,a,b)&&!copy.held&&Near(a.basis.right,gun.basis.right),
            "every actor/model/item/recenter/scene/root/template/marker change invalidates even a same-pair aim cache");
    }
    auto copy=state;Check(!AimedTargets(copy,key,socket,gun,physical,units,1032,3,1,true,true,a,b)&&!copy.held,
        "reload immediately cancels held steering including a same stereo pair");
    copy=state;Check(!AimedTargets(copy,key,socket,gun,physical,units,1032,3,1,false,false,a,b)&&!copy.held,
        "ownership/transfer/authored eligibility loss cancels held steering including pair cache");
    copy=state;Check(!AimedTargets(copy,key,socket,gun,physical,units,1400,4,1,true,false,a,b)&&!copy.held,"tracking gap cannot resurrect a previous two-hand aim");
    const auto hold=[&](){State s;s.key=key;s.valid=s.pressed=s.held=true;s.units=units;s.tick=1000;s.socket=socket;s.weight=1;return s;};
    for(float x:{.35f,.12f,.08f,.041f,.04f,.01f,0.f,-.01f,-.08f,-.12f,-.35f}){
        copy=hold();auto close=Pose(Add(gun.position,{x*units,0,0}));
        Check(AimedTargets(copy,key,socket,gun,close,units,1016,1,1,true,false,a,b)&&copy.held&&ValidatePose(a,.05f)&&ValidatePose(b,.05f),
            "close, coincident and crossed physical hands keep finite proper poses without dropping the grip latch");
        if(x<=.04f)Check(Near(a.basis.right,gun.basis.right),"vanishing/backward hand line safely removes steering before a180-degree flip");
    }
    for(float x:{.04f,.040001f,.039999f}){CameraPose out;float quality=99;
        Check(AimSupport(gun,socket.position,{x*units,0,0},units,out,quality)&&quality>=0&&quality<.00001f,"close-hand fade is continuous across its zero-length safety boundary");}
    auto invalid=physical;invalid.position.x=std::numeric_limits<float>::quiet_NaN();copy=hold();
    Check(!AimedTargets(copy,key,socket,gun,invalid,units,1016,1,1,true,false,a,b)&&!copy.valid&&ValidatePose(a,.05f),"invalid offhand tracking clears the aim latch and preserves a finite primary pose");
}
}
void LiveReplayChecks(){
    // Recorded wrist poses at the reach limit of the supporting arm.
    struct Replay {CameraPose gun,socket,controller,requested;float oldError;};
    const Replay samples[]={
        {{{{-0.96313f,-0.2669f,-0.03392f},{-0.26153f,0.95834f,-0.11485f},{-0.06316f,0.10174f,0.9928f}},{2318.1543f,140.465f,4621.4165f}},{{{0.22805f,0.60021f,-0.76665f},{-0.92995f,-0.09899f,-0.35412f},{0.28843f,-0.7937f,-0.53558f}},{37.8061f,7.8814f,7.2962f}},{{{0.3884f,0.63487f,-0.66789f},{0.2934f,-0.77228f,-0.56347f},{0.87353f,-0.02289f,0.48623f}},{2329.9204f,138.3404f,4657.8027f}},{{{0.567f,0.80302f,0.18348f},{0.42569f,-0.09496f,-0.89987f},{0.70519f,-0.58834f,0.39568f}},{2306.678f,149.9171f,4657.7979f}},0.f},
        {{{{-0.98677f,0.16082f,0.02057f},{0.16045f,0.98688f,-0.0182f},{0.02323f,0.01466f,0.99962f}},{2317.7229f,144.6644f,4633.0527f}},{{{0.22805f,0.60021f,-0.76665f},{-0.92995f,-0.09899f,-0.35412f},{0.28843f,-0.7937f,-0.53558f}},{37.8061f,7.8814f,7.2962f}},{{{0.41697f,0.73822f,-0.53025f},{0.45632f,-0.67456f,-0.5803f},{0.78608f,0.f,0.61813f}},{2330.1064f,140.2556f,4662.5718f}},{{{0.85811f,0.47238f,0.20127f},{0.31196f,-0.16827f,-0.93508f},{0.40784f,-0.86519f,0.29175f}},{2312.666f,154.1698f,4670.8511f}},0.1315f},
        {{{{-0.70155f,0.271f,0.65908f},{0.1995f,0.96258f,-0.18344f},{0.68412f,-0.00279f,0.72936f}},{2318.3057f,145.797f,4638.9663f}},{{{0.22805f,0.60021f,-0.76665f},{-0.92995f,-0.09899f,-0.35412f},{0.28843f,-0.7937f,-0.53558f}},{37.8061f,7.8814f,7.2962f}},{{{0.37968f,0.71092f,-0.59197f},{0.39034f,-0.70325f,-0.5942f},{0.83873f,0.00546f,0.54451f}},{2326.7864f,138.7418f,4665.1504f}},{{{0.8136f,0.36934f,-0.44905f},{-0.40751f,-0.18865f,-0.8935f},{0.41472f,-0.90995f,0.00298f}},{2340.6233f,155.2551f,4669.9038f}},0.2985f},
        {{{{-0.73524f,0.15003f,0.66099f},{-0.16151f,0.90833f,-0.38582f},{0.65828f,0.39043f,0.64361f}},{2344.1152f,134.4815f,4642.9229f}},{{{0.22805f,0.60021f,-0.76665f},{-0.92994f,-0.09899f,-0.35412f},{0.28844f,-0.7937f,-0.53558f}},{37.8063f,7.8815f,7.2964f}},{{{0.33211f,0.6676f,-0.66634f},{0.3344f,-0.74389f,-0.57862f},{0.88198f,0.03066f,0.4703f}},{2344.4138f,135.4284f,4672.5684f}},{{{0.61685f,0.5192f,-0.59155f},{-0.33581f,-0.50612f,-0.7944f},{0.71185f,-0.68867f,0.13785f}},{2362.3647f,157.4958f,4669.0376f}},0.3696f},
        {{{{0.07747f,-0.24808f,0.96564f},{-0.54343f,0.80151f,0.24951f},{0.83587f,0.54409f,0.07272f}},{2326.2634f,140.9937f,4625.6323f}},{{{0.22806f,0.6002f,-0.76665f},{-0.92994f,-0.09898f,-0.35413f},{0.28843f,-0.7937f,-0.53558f}},{37.8062f,7.8812f,7.2965f}},{{{0.22525f,0.62244f,-0.74955f},{0.31183f,-0.77492f,-0.54979f},{0.92305f,0.10989f,0.36864f}},{2326.1509f,137.3134f,4660.7251f}},{{{-0.19494f,0.79534f,-0.57396f},{-0.75096f,-0.49746f,-0.43428f},{0.63092f,-0.34636f,-0.69424f}},{2354.147f,166.0704f,4637.394f}},0.4259f}
    };
    const Key key{1,2,3,4,5,6,7,8,9};
    State held;held.key=key;held.valid=held.pressed=held.held=true;held.tick=1000;
    held.weight=1;held.socket=samples[0].socket;CameraPose target;
    const std::uint32_t parents[6]={UINT32_MAX,0,1,2,3,0};unsigned index=0;
    for(const auto& sample:samples){
        CameraPose aimed;float quality=0;
        const auto physicalLine=Subtract(sample.controller.position,sample.gun.position);
        Check(AimSupport(sample.gun,sample.socket.position,physicalLine,100,aimed,quality)&&quality>0&&quality<=1,
            "recorded native gun/socket/physical offhand replay qualifies a bounded two-hand swing");
        const auto steeredSocket=NativeWeaponKL2Math::Transform(aimed.basis,sample.socket.position);
        Check(Dot(Scale(steeredSocket,1.f/std::sqrt(Dot(steeredSocket,steeredSocket))),
                  Scale(physicalLine,1.f/std::sqrt(Dot(physicalLine,physicalLine))))>.99999f,
            "actual retained physical hand line steers the authored foregrip rather than merely stretching the cosmetic hand");
        Check(!std::memcmp(&sample.gun.position,&aimed.position,sizeof(Vec3)),"actual-pose steering preserves the recorded primary grip position exactly");
        Check(Target(held,key,sample.socket,sample.gun,sample.controller,100,1016+16*index++,1,true,false,target)&&held.held,
            "live held replay remains latched with the fresh same source");
        Check(NativeArmMath::Length(Subtract(target.position,sample.requested.position))<.02f,
            "recorded rotating gun/frozen socket reproduces the requested foregrip world position");
        Check(Near(held.socket.position,samples[0].socket.position),"live incoming native candidate cannot move the already frozen socket");
        if(sample.oldError<=0)continue;
        std::array<NativeRigMath::Bone,6> input{},old{},next{};
        for(auto& bone:input)bone.basis=Pose().basis;
        const float segment=std::sqrt(25.f*25.f+20.f*20.f),sum=2*segment;
        const float margin=std::min(segment*.01f,std::max(sum*1e-5f,1e-6f));
        // The recording lacks shoulder bones: construct a qualified arm with
        // exactly the recorded clamp shortfall, rather than inventing native poses.
        const auto shoulder=Subtract(target.position,{sum-margin+100*sample.oldError,0,0});
        input[1].position=shoulder;input[2].position=Add(shoulder,{25,-20,0});input[3].position=Add(shoulder,{50,0,0});
        input[4].position=Add(input[3].position,{3,0,1});
        NativeRigMath::Result result;NativeRigMath::ArmOptions options;ArmAnchor anchor;
        Check(NativeRigMath::SolveArm(input.data(),parents,6,1,2,3,target,{0,-1,1},old.data(),result,options)&&
            std::fabs(NativeArmMath::Length(Subtract(old[3].position,target.position))/100-sample.oldError)<.001f,
            "ordinary arm reproduces the measured held socket shortfall");
        Check(SolveAnchoredArm(input.data(),parents,6,1,2,3,target,{0,-1,1},next.data(),result,options,100,anchor)&&
            NativeArmMath::Length(Subtract(next[3].position,target.position))<.001f,
            "bounded supporting-arm adjustment removes the measured shortfall through 0.4259 metres");
    }
}

int main(){
    {
        Stable029Transfer::State transfer;const Stable029Transfer::Key transferKey{1,2,3,4};
        Vec3 positions[2]={{.1f,.025f,0},{0,0,0}};float grips[2]{};
        Check(transfer.Step(transferKey,positions,grips,Stable029Transfer::OneHanded(true,17),false,1000)==1,
            "long gun starts on its native right controller");
        grips[0]=1;
        Check(transfer.Step(transferKey,positions,grips,Stable029Transfer::OneHanded(true,17),false,1016)==1,
            "near offhand grip cannot transfer a long gun and steal the foregrip gesture");
        const Key key{1,2,3,4,5,6,7,8,9};const auto gun=Pose(),socket=Pose({20,0,0});
        const auto offhand=Pose({10,2.5f,0});State state;CameraPose outputGun,outputSupport;
        AimedTargets(state,key,socket,gun,offhand,100,1000,1,0,transfer.hand==1,false,outputGun,outputSupport);
        Check(AimedTargets(state,key,socket,gun,offhand,100,1016,2,1,transfer.hand==1,false,outputGun,outputSupport)&&state.held,
            "same near-grip edge remains eligible for its authored support socket");
        Check(AimedTargets(state,key,socket,gun,offhand,100,1140,3,1,true,false,outputGun,outputSupport)&&state.held&&
            !Near(outputGun.basis.right,gun.basis.right),"held supporting hand still controls long-gun tilt after transfer arbitration");
    }
    LiveReplayChecks();
    for(float units:{50.f,100.f,200.f}) {
        TwoHandAimChecks(units);
        ArmAnchorChecks(units);
        PrimaryWristPreservedChecks(units);
        const Key key{1,2,3,4,5,6,7,8,9};const auto native=Pose({0,1.5f*units,0});
        const auto support=Pose(Add(native.position,{.3f*units,0,0}));
        const auto nativeItem=Pose(Add(native.position,{.06f*units,-.02f*units,0}));
        const auto stableGrip=NativeWeaponKL2Math::ToLocal(native,nativeItem);
        CameraPose socket;
        Check(AuthoredSocket(native,support,nativeItem,stableGrip,units,socket),"same-draw authored foregrip socket is accepted");
        auto stance=Pose({-units,-.5f*units,2*units});
        stance.basis={{1,0,0},{0,1,0},{0,0,-1}};
        auto crouchedGun=NativeWeaponKL2Math::ToWorld(stance,native);
        const auto crouchedItem=NativeWeaponKL2Math::ToWorld(stance,nativeItem);
        const auto crouchedSupport=NativeWeaponKL2Math::ToWorld(stance,support);
        crouchedGun.position.y-=.12f*units;
        crouchedGun.basis=Pose().basis;
        CameraPose crouchedSocket;
        Check(AuthoredSocket(crouchedGun,crouchedSupport,crouchedItem,stableGrip,units,crouchedSocket)&&
            Near(crouchedSocket.position,socket.position)&&Near(crouchedSocket.basis.forward,socket.basis.forward)&&
            Near(crouchedSocket.basis.up,socket.basis.up)&&Near(crouchedSocket.basis.right,socket.basis.right),
            "native crouch wrist changes do not displace support from the stabilized item");
        Check(!Near(NativeWeaponKL2Math::ToLocal(crouchedGun,crouchedSupport).position,socket.position),
            "crouch fixture exposes the old raw wrist-pair mismatch");
        auto tracked=Pose({2*units,1.4f*units,-units});
        auto controller=Pose(Add(tracked.position,{.3f*units,0,0}));State state;CameraPose out;
        Target(state,key,socket,tracked,controller,units,1000,0,true,false,out);
        Check(Target(state,key,socket,tracked,controller,units,1016,1,true,false,out)&&state.held,"fresh near grip acquires native support socket");
        Target(state,key,socket,tracked,controller,units,1136,1,true,false,out);
        Check(state.weight==1&&Near(out.position,controller.position),"support blend reaches authored socket");
        tracked.position.x+=.1f*units;
        Check(Target(state,key,socket,tracked,controller,units,1152,1,true,false,out)&&
            Near(out.position,Add(tracked.position,{.3f*units,0,0})),"held support follows moving gun hand");
        Check(Target(state,key,socket,tracked,controller,units,1168,.5f,true,false,out)&&state.held,"grip hysteresis tolerates threshold noise");
        Target(state,key,socket,tracked,controller,units,1184,0,true,false,out);
        Check(!state.held&&state.weight<1,"release returns the hand smoothly");
        Check(!Target(state,key,socket,tracked,controller,units,1304,0,true,false,out)&&state.weight==0,"release fully restores controller tracking");
        Target(state,key,socket,tracked,controller,units,1320,1,true,false,out);
        Check(state.held,"release and repress can acquire again");
        Check(!Target(state,key,socket,tracked,controller,units,1336,1,true,true,out)&&!state.held,"reload takes priority and drops support grip");
        Check(!Target(state,key,socket,tracked,controller,units,1352,1,true,false,out),"holding grip through reload cannot reacquire automatically");
        State joining;Target(joining,key,socket,tracked,controller,units,1400,1,true,false,out);
        Check(!joining.held,"held grip on new weapon or new scene is blocked until release");
        State far;auto away=controller;away.position.y+=units;
        Target(far,key,socket,tracked,away,units,1500,0,true,false,out);
        Check(!Target(far,key,socket,tracked,away,units,1516,1,true,false,out)&&!far.held,"remote controller cannot snap to a weapon");
        State pistol;auto close=support;close.position=Add(native.position,{.04f*units,0,0});
        const auto closeSocket=NativeWeaponKL2Math::ToLocal(native,close);
        Check(!AuthoredSocket(native,close,nativeItem,stableGrip,units,crouchedSocket),
            "pistol support cannot become a foregrip through item conversion");
        Target(pistol,key,closeSocket,tracked,controller,units,1600,0,true,false,out);
        Check(!Target(pistol,key,closeSocket,tracked,controller,units,1616,1,true,false,out),"close pistol-style wrist pair is not a separated foregrip");
        State owned;Target(owned,key,socket,tracked,controller,units,1700,0,true,false,out);
        Target(owned,key,socket,tracked,controller,units,1716,1,true,false,out);
        Check(!Target(owned,key,socket,tracked,controller,units,1732,1,false,false,out)&&owned.weight==0,"ownership loss never keeps stale support pose");
        Target(owned,key,socket,tracked,controller,units,1748,0,true,false,out);
        Target(owned,key,socket,tracked,controller,units,1764,1,true,false,out);
        auto changed=key;++changed.weapon;
        Check(!Target(owned,changed,socket,tracked,controller,units,1780,1,true,false,out)&&owned.weight==0,"weapon switch retires grip");
        State stretch;Target(stretch,key,socket,tracked,controller,units,1900,0,true,false,out);
        Target(stretch,key,socket,tracked,controller,units,1916,1,true,false,out);
        away=controller;away.position.y+=units;
        Target(stretch,key,socket,tracked,away,units,2036,1,true,false,out);
        Check(stretch.held&&stretch.weight==1&&Near(out.position,NativeWeaponKL2Math::ToWorld(tracked,socket).position),
            "held grip stays attached when physical hand leaves capture radius");
        auto movingPose=socket;movingPose.position.y+=.15f*units;
        Check(Target(stretch,key,movingPose,tracked,away,units,2052,1,true,false,out)&&
            Near(out.position,NativeWeaponKL2Math::ToWorld(tracked,socket).position),
            "native animation cannot replace an already held support socket");
        Target(stretch,key,socket,tracked,away,units,2068,0,true,false,out);
        Check(!stretch.held&&stretch.weight<1,"grip release still detaches a distant physical hand");
        State gap;Target(gap,key,socket,tracked,controller,units,2200,0,true,false,out);
        Target(gap,key,socket,tracked,controller,units,2216,1,true,false,out);
        Check(!Target(gap,key,socket,tracked,controller,units,2500,1,true,false,out)&&!gap.held,
            "tracking gap cannot keep or automatically recapture a stale grip");
        State reference;Target(reference,key,socket,tracked,controller,units,2600,0,true,false,out);
        Target(reference,key,socket,tracked,controller,units,2616,1,true,false,out);
        changed=key;++changed.reference;
        Check(!Target(reference,changed,socket,tracked,controller,units,2632,1,true,false,out)&&!reference.held,
            "VR calibration retires the old wrist socket");
        for(unsigned field=0;field<4;++field){
            State asset;Target(asset,key,socket,tracked,controller,units,2700,0,true,false,out);
            Target(asset,key,socket,tracked,controller,units,2716,1,true,false,out);
            changed=key;
            auto* token=field==0?&changed.root:field==1?&changed.weaponModel:field==2?&changed.marker:&changed.markerGeometry;
            ++*token;
            Check(!Target(asset,changed,socket,tracked,controller,units,2732,1,true,false,out)&&!asset.held,
                "a changed exact weapon source retires a frozen support socket");
            *token=0;
            Check(!Target(asset,changed,socket,tracked,controller,units,2748,0,true,false,out)&&!asset.valid,
                "a missing exact weapon source cannot arm support grip");
        }
        auto invalid=socket;invalid.basis.up={};
        Check(!AuthoredSocket(native,support,nativeItem,invalid,units,crouchedSocket),"invalid item socket fails closed");
        Check(!Target(reference,key,invalid,tracked,controller,units,2648,1,true,false,out)&&!reference.held&&reference.weight==0,
            "invalid support data cannot move the hand");
        State transient;Target(transient,key,socket,tracked,controller,units,2800,0,true,false,out);
        Target(transient,key,socket,tracked,controller,units,2816,1,true,false,out);
        Target(transient,key,socket,tracked,controller,units,2936,1,true,false,out);
        Check(Target(transient,key,invalid,tracked,controller,units,2952,1,true,false,out,false)&&transient.held&&
            Near(out.position,NativeWeaponKL2Math::ToWorld(tracked,socket).position),
            "missing animated foregrip candidate does not release a fresh same-source held socket");
        Check(Target(transient,key,invalid,tracked,controller,units,2968,1,true,false,out)&&transient.held&&
            Near(out.position,NativeWeaponKL2Math::ToWorld(tracked,socket).position),
            "invalid candidate pose is ignored while the verified socket is already held");
        Target(transient,key,invalid,tracked,controller,units,2984,0,true,false,out,false);
        Check(!transient.held&&transient.weight<1,"release wins even when native candidate is absent");
        State unavailable;Target(unavailable,key,invalid,tracked,controller,units,3000,0,true,false,out,false);
        Check(!Target(unavailable,key,invalid,tracked,controller,units,3016,1,true,false,out,false)&&!unavailable.held,
            "a new grip cannot acquire without an authored candidate");
        Check(!Target(unavailable,key,socket,tracked,controller,units,3032,1,true,false,out)&&!unavailable.held,
            "candidate returning after a blocked press cannot acquire automatically");
        Target(unavailable,key,socket,tracked,controller,units,3048,0,true,false,out);
        Target(unavailable,key,socket,tracked,controller,units,3064,1,true,false,out);
        Check(unavailable.held,"release and fresh press can acquire after a missing candidate");
        Check(!Target(unavailable,key,invalid,tracked,controller,units,3080,1,false,false,out,false)&&
            !unavailable.held&&unavailable.weight==0,"actual source loss releases through a missing candidate");
        State replaced;Target(replaced,key,socket,tracked,controller,units,3100,0,true,false,out);
        Target(replaced,key,socket,tracked,controller,units,3116,1,true,false,out);
        changed=key;++changed.marker;
        Check(!Target(replaced,changed,invalid,tracked,controller,units,3132,1,true,false,out,false)&&!replaced.held,
            "source replacement cannot retain a missing-candidate socket from the old item");
    }
    std::printf("KL2 stable029 production grip: %u checks PASS\n",checks);
}
