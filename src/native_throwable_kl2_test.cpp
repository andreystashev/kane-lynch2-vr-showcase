#include "native_throwable_kl2_ownership.hpp"
#include "native_throwable_kl2_math.hpp"
#include "throwable_grip_kl2.hpp"
#include "weapon_hands/throw_motion.hpp"
#include <unordered_map>
#include <cstdio>
#include <cstdlib>
#include <limits>
namespace O=NativeThrowableKL2Ownership;
namespace W=NativeWeaponKL2Ownership;
using namespace NativeCameraMath;
struct Memory {
    std::unordered_map<std::uintptr_t,unsigned char> bytes;
    template<class T>void Put(std::uintptr_t at,T value){const auto* p=reinterpret_cast<const unsigned char*>(&value);for(unsigned i=0;i<sizeof(T);++i)bytes[at+i]=p[i];}
    bool Read(std::uintptr_t at,void* out,std::size_t n){auto* p=static_cast<unsigned char*>(out);for(std::size_t i=0;i<n;++i){auto q=bytes.find(at+i);if(q==bytes.end())return false;p[i]=q->second;}return true;}
};
int main(){unsigned checks=0;const auto check=[&](bool okay){if(!okay){std::printf("throwable check %u failed\n",checks+1);std::exit(1);}++checks;};
    for(unsigned side:{0u,1u}){
        const auto centre=NativeThrowableKL2Math::HandleCentre(side,{9,0,0},nullptr,100);
        CameraPose test;
        namespace T=NativeThrowableKL2Math;
        const CameraPose identity{{{0,0,1},{0,1,0},{1,0,0}},{}};
        check(!T::SeatPortable(test,centre,T::Model({},{}),identity));
        const auto model=T::Model({-10.25f,0,-7.5f},{11.98f,51.4f,7.5f});
        test.position=Subtract(centre,NativeWeaponKL2Math::Transform(test.basis,{-3,41,0}));
        test=NativeThrowableKL2Math::HandleCarry(test,100,&centre,&centre);
        check(T::SeatPortable(test,centre,model,identity));
        const auto err=Subtract(Add(test.position,NativeWeaponKL2Math::Transform(test.basis,{-5.9f,47.7f,0})),centre);
        check(Dot(err,err)<1e-7f);
        CameraPose child=identity;child.position={0,-22,3};
        test=identity;test.position=Subtract(centre,{7,22,14});
        check(T::SeatPortable(test,centre,T::Model({-17.29f,.45f,-16.98f},{18.83f,54.14f,19.15f}),child));
        const auto miss=Subtract(Add(test.position,{7.11f,22,13.94f}),centre);
        check(Dot(miss,miss)<1e-7f);
        const auto can=T::Model({-17.2661f,0,-7.4916f},{17.9178f,40,7.625f});
        check(can==T::Portable::FuelCan);
        test=T::HandleCarry(identity,100,&centre,&centre);
        child.basis={{1,0,0},{0,1,0},{0,0,-1}};
        check(T::SeatPortable(test,centre,can,child));
        const auto gap=Subtract(Add(test.position,NativeWeaponKL2Math::Transform(test.basis,{.07f,17.1f,7.15f})),centre);
        check(Dot(gap,gap)<1e-7f);
    }
    for(float scale:{1.f,100.f,250.f}){
        CameraPose socket;socket.position={.092f*scale,-.18f*scale,0};
        const Vec3 source{.17f*scale,.06f*scale,0},palm{.10f*scale,0,0};
        for(unsigned h:{0u,1u}){
            Vec3 centre=Add(palm,Scale({.008f,0,.028f},scale));
            auto canonical=NativeThrowableKL2Math::HandleCentre(h,palm,&centre,scale);
            if(!h)canonical={canonical.x,-canonical.y,-canonical.z};
            const auto miss=Subtract(canonical,centre);
            check(Dot(miss,miss)<1.e-8f*scale*scale);
        }
        auto carried=socket;carried.position=Subtract(source,{0,.18f*scale,0});
        carried=NativeThrowableKL2Math::HandleCarry(carried,scale,&source,&palm);
        const auto error=Subtract(Add(carried.position,Scale(carried.basis.up,.18f*scale)),palm);
        check(Dot(error,error)<1.e-8f*scale*scale);
        NativeThrowableKL2Math::PhysicsPose pose{};
        check(NativeThrowableKL2Math::ReleasePose(carried,pose)&&pose.rotation[0]==carried.basis.right.x&&
              pose.rotation[5]==carried.basis.up.y&&pose.rotation[9]==carried.basis.forward.y);
        const auto tilted=NativeThrowableKL2Math::HandleCarry(socket,scale);
        check(ValidatePose(tilted,.05f)&&tilted.position.x>.25f*scale&&tilted.position.y>-.08f*scale);
        const auto handle=Add(tilted.position,Scale(tilted.basis.up,.18f*scale));
        check(std::fabs(handle.x-.092f*scale)<1e-4f*scale&&std::fabs(handle.y)<1e-4f*scale);
    }
    constexpr std::uint32_t image=0x400000,data=0x2000000,player=0x2100000,item=0x2200000,root=0x2300000,component=0x2400000,vt=image+0x7C0100,manager=0x2500000,action=0x2600000;
    for(unsigned h:{0u,1u}){
        using namespace ThrowableGripKL2;
        Input in;State state;
        in.now=1000;in.player=player;in.scene=3;in.ack=7;in.offer=true;in.free=1u<<h;in.tracked[h]=true;
        check(!state.Step(in));in.grip[h]=1;in.now+=10;
        check(state.Step(in)&&state.hand==h);
        in.offer=false;in.now+=50;in.item=item;
        check(!state.Step(in)&&state.Matches(player,item,3,7,in.now));
        check(!state.Matches(player,item,4,7,in.now)&&!state.Matches(player,item+4,3,7,in.now));
        auto held=state;
        in.wrist[h].position={4,5,6};in.velocity[h]={-3,2,1};in.moving[h]=true;
        in.now+=40;in.grip[h]=0;
        check(!state.Step(in)&&state.released);
        in.now+=75;in.canThrow=true;in.wrist[h].position={};in.velocity[h]={};
        check(state.Step(in)&&state.wrist.position.x==4&&state.velocity.x==-3);
        in.now+=100;check(!state.Step(in));
        in.throwing=true;check(!state.Step(in));in.throwing=false;
        state=held;in.now-=100;check(state.Step(in)&&Dot(state.velocity,state.velocity)==0);
        state=held;in.velocity[h]={0,0,28};check(state.Step(in)&&std::fabs(state.velocity.z-12)<.001f);
        state=held;in.tracked[h]=false;check(!state.Step(in));
        in.tracked[h]=true;in.now+=10;check(!state.Step(in)&&!state.released);
        state=held;in.scene++;check(!state.Step(in)&&!state.released);
        in.item=0;in.offer=true;in.free=0;in.grip[h]=1;check(!state.Step(in));
    }
    for (const double hz : {36., 45., 72., 90., 120., 500.}) {
        ThrowMotion::History motion;
        const double step = 1. / hz;
        Vec3 v{};
        // No runtime velocity. Constant forward motion at 4 m/s.
        for (int i = 0; i * step < .14; ++i)
            v = motion.Sample(i * step, {0, 0, float(-4 * i * step)}, {}, false);
        check(std::fabs(ThrowMotion::Launch(v).z + 5.08f) < .001f);
        motion = {};
        for (int i = 0; i < 5; ++i)
            motion.Sample(i * step, {}, {0, 0, -5}, true);
        v = motion.Sample(5 * step, {}, {}, true);
        check(v.z <= -4.f); // release while braking
        v = motion.Sample(6 * step, {}, {0, 0, 1.5f}, true);
        check(v.z == 1.5f); // reversed before opening
        for (int i = 7; i * step < 6 * step + .12; ++i)
            v = motion.Sample(i * step, {}, {}, true);
        check(Dot(v, v) == 0); // quiet drop after a pause
        for (auto dir : {Vec3{0,0,-1}, Vec3{0,0,1}, Vec3{1,0,0}, Vec3{-1,0,0}}) {
            motion = {};
            Vec3 end{};
            for (int i = 0; i * step < .14; ++i) {
                end = Scale(dir, float(4 * i * step));
                motion.Sample(i * step, end, Scale(dir,4), true);
            }
            const Vec3 glitch{4 * dir.z, 1, -4 * dir.x};
            const auto straight = motion.Opening(glitch,end);
            check(std::fabs(Dot(dir,straight) - 4) < .001f && straight.y == 1);
            check(Dot(dir,motion.Opening(Scale(dir,-2),end)) == -2);
            check(motion.Opening({},end).x == 0);
            motion.Sample(.24,end,glitch,true);
            check(Dot(glitch,motion.Opening(glitch,end)) == 17);
        }
    }
    {
        ThrowMotion::History motion;
        motion.Sample(1, {}, {4,0,0}, true);
        check(motion.Sample(1.2, {}, {}, true).x == 0);
        motion.Sample(2, {}, {5,0,0}, true);
        check(motion.Sample(2.01, {2,0,0}, {}, false).x == 0);
        check(ThrowMotion::Launch({0,.22f,0}).y == 0);
        check(ThrowMotion::Launch({.85f,0,0}).x == .85f);
        check(ThrowMotion::Launch({6,0,0}).x > 8.69f);
        check(ThrowMotion::Launch({0,0,-14}).z == -16.f);
        check(ThrowMotion::Launch({NAN,0,0}).x == 0);
        check(ThrowMotion::Launch({0,0,100}).z == 0);
    }
    {
        using NativeThrowableKL2Math::PortableLaunch;
        check(PortableLaunch({0,0,0}).y==0 && PortableLaunch({.8f,0,0}).x==.8f);
        check(PortableLaunch({0,-4,0}).y < -4 && PortableLaunch({2,-4,0}).y < -4);
        const auto level=PortableLaunch({-3,-.6f,4});
        check(level.x < -4.6f && level.z > 6.f && level.y>0 && std::fabs(level.x*4+level.z*3)<.001f);
        const auto sample=PortableLaunch(ThrowMotion::Launch({0,1.5f,-3.5f}));
        check(sample.z < -6.7f && sample.y>3.09f && sample.y<3.12f);
        const auto fast=PortableLaunch({10,0,-12});
        check(std::fabs(Dot(fast,fast)-256.f)<.01f);
        check(PortableLaunch({0,NAN,0}).y==0);
    }
    Memory m;const auto read=[&](auto at,auto out,auto n){return m.Read(at,out,n);};
    const auto seed=[&](){m.bytes.clear();m.Put(image+W::kLocalGameDataRva,data);m.Put(data,image+W::kGameDataVtableRva);m.Put(data+0x898,std::int8_t(0));m.Put(data+0x828,player);m.Put(player,image+W::kPlayerVtableRva);
        m.Put(player+0x2D48,item);m.Put(item,vt);m.Put(vt+0x90,image+0x12340u);m.Put(item+4,root);m.Put(root+0x60,item);m.Put(item+0x64,component);m.Put(component,image+O::ComponentVtable);m.Put(component+0x24,item);m.Put(component+0x9C,player);
        m.Put(player+0x19C,manager);m.Put(manager+4,action);m.Put(action,image+O::ThrowActionVtable);m.Put(action+8,player);m.Put(action+0x14,item);};
    O::Snapshot s;
    const auto offer=[&](){
        seed();m.Put(player+0x2d48,0u);m.Put(player+0x2d50,item);m.Put(player+0xcfc,17u);m.Put(player+0xd04,3u);
        m.Put(component+0x9c,0u);m.Put(root+0x3c,0u);
    };
    offer();check(O::Offered(image,player,read,s)&&s.item==item&&s.component==component);
    for(auto address:{player+0xcfc,player+0xd04,player+0x2d50,root+0x60,item+0x64,component,component+0x24}){
        offer();m.Put(address,0u);check(!O::Offered(image,player,read,s));
    }
    offer();m.Put(player+0xcfc,16u);m.Put(player+0x2d50,0u);
    const auto scan=[&](){
        unsigned matches=0;
        O::Nearby(image,player,read,[&](const O::Snapshot& candidate){
            if(candidate.item==item&&candidate.component==component)++matches;
        });
        return matches;
    };
    m.Put(image+0x9d2640,0x200000u);m.Put(0x2000ac,0x300000u);m.Put(0x200048,120u);
    m.Put(0x3052cc,0x400000u);m.Put(0x411068,1u);m.Put(0x41106c,0x500000u);
    m.Put(0x500010,item);m.Put(component+0xfc,119u);
    check(scan()==1);m.Put(component+0xfc,120u);check(scan()==0);
    m.Put(component+0xfc,0u);m.Put(component+0x9c,player);check(scan()==0);
    m.Put(component+0x9c,0u);m.Put(0x411068,513u);check(scan()==0);
    offer();m.Put(root+0x3c,0x400u);check(!O::Offered(image,player,read,s));
    offer();m.Put(player+0x2d48,item);check(!O::Offered(image,player,read,s));
    offer();m.Put(component+0x9c,player+4);check(!O::Offered(image,player,read,s));
    offer();check(!O::Offered(image,player+4,read,s));
    check(ThrowableGripKL2::ReleaseVelocity({0,.12f,0}).y==0);
    check(ThrowableGripKL2::ReleaseVelocity({3,-2,1}).y==-2);
    check(ThrowableGripKL2::ReleaseVelocity({0,0,-25}).z==-12);
    check(ThrowableGripKL2::ReleaseVelocity({0,NAN,0}).y==0);
    seed();check(O::Capture(image,player,read,s));check(s.item==item&&s.component==component&&s.held);check(!O::Capture(image,player+4,read,s));
    seed();m.Put(player+0x2d48,0u);
    check(O::Capture(image,player,read,s,false,Kl2NativeStartLayout::Standard,item)&&s.item==item&&!s.held);
    m.Put(component+0x9c,player+8);
    check(!O::Capture(image,player,read,s,false,Kl2NativeStartLayout::Standard,item));
    for(const auto offset:{0x2D48u}){seed();m.Put(player+offset,0u);check(!O::Capture(image,player,read,s));}
    for(const auto address:{root+0x60,component,component+0x24,component+0x9C,vt+0x90}){seed();m.Put(address,0u);check(!O::Capture(image,player,read,s));}
    seed();m.Put(player+0x2D48,0u);m.Put(component+0x9C,0u);check(O::Capture(image,player,read,s,true));check(!s.held&&s.action==action);check(!O::Capture(image,player,read,s));
    for(const auto address:{action,action+8,action+0x14,manager+4}){seed();m.Put(address,0u);check(!O::Capture(image,player,read,s,true));}
    seed();check(O::Capture(image,player,read,s));m.Put(0x2700000+0x50,root);check(O::Child(0x2700000,s,read));m.Put(0x2700000+0x50,0x2700000u);check(!O::Child(0x2700000,s,read));
    unsigned reads=0;seed();const auto racing=[&](auto at,auto out,auto n){if(at==component+0x9C&&++reads==2)m.Put(player+0x2D48,0u);return m.Read(at,out,n);};
    // A changed item is refused by a subsequent fresh capture, never reused by
    // the draw/launch path without its mandatory second proof.
    check(O::Capture(image,player,racing,s));check(!O::Capture(image,player,read,s));
    const auto& regional=Kl2NativeStartLayout::LowViolence;
    seed();
    m.Put(image+regional.player.data,data);m.Put(data,image+regional.player.dataType);
    m.Put(player,image+regional.player.playerType);
    m.Put(component,image+regional.throwable.componentType);m.Put(action,image+regional.throwable.actionType);
    check(O::Capture(image,player,read,s,true,regional)&&s.held&&s.action==action);
    check(!O::Capture(image,player,read,s,true));
    m.Put(component,image+O::ComponentVtable);
    check(!O::Capture(image,player,read,s,true,regional));
    CameraPose wrist;Vec3 direction{};
    check(NativeThrowableKL2Math::ThrowFromHand({0,3,4},wrist,{15,38,3},100,direction));
    check(Dot(direction,wrist.basis.forward)>4.9f&&direction.y>0&&std::fabs(Dot(direction,direction)-25)<1e-4f);
    check(!NativeThrowableKL2Math::ThrowFromHand({},wrist,{},100,direction));
    check(!NativeThrowableKL2Math::ThrowFromHand({std::numeric_limits<float>::quiet_NaN(),0,0},wrist,{},100,direction));
    // Native third-person direction supplies magnitude only. All horizontal
    // view headings and pitches retain native launch speed, including turns
    // across the heading discontinuity and directions opposite the actor.
    for(unsigned turn=0;turn<72;++turn)for(int pitch=-4;pitch<=4;++pitch){
        const float yaw=turn*6.283185307f/72,tilt=pitch*.15f;
        CameraPose aimed;aimed.position={130,61,-421};
        aimed.basis.forward={std::sin(yaw)*std::cos(tilt),std::sin(tilt),std::cos(yaw)*std::cos(tilt)};
        aimed.basis.right={std::cos(yaw),0,-std::sin(yaw)};aimed.basis.up=Cross(aimed.basis.forward,aimed.basis.right);
        const Vec3 grip=Add(aimed.position,Add(Scale(aimed.basis.right,38),Vec3{0,24,0}));
        check(NativeThrowableKL2Math::ThrowFromHand({-3,0,-4},aimed,grip,100,direction));
        check(Dot(direction,aimed.basis.forward)>4.9f&&std::fabs(Dot(direction,direction)-25)<1e-4f);
        check(Dot(direction,aimed.basis.right)<0);
    }
    CameraPose attachment,authored,socket;attachment.position={5,12,8};authored.position={0,-18,0};
    check(NativeThrowableKL2Math::AuthoredSocket(wrist,attachment,authored,100,socket));
    const auto rebuilt=NativeWeaponKL2Math::ToWorld(wrist,socket);
    const auto expected=NativeWeaponKL2Math::ToWorld(attachment,authored);
    check(Dot(Subtract(rebuilt.position,expected.position),Subtract(rebuilt.position,expected.position))<1e-4f);
    // Physics/TPS body position is not an input: carry remains at the authored
    // attacher even if an old WORLD item centre was metres away from a wrist.
    attachment.position={0,0,300};check(NativeThrowableKL2Math::AuthoredSocket(wrist,attachment,authored,100,socket));
    attachment.basis.right=attachment.basis.forward;check(!NativeThrowableKL2Math::AuthoredSocket(wrist,attachment,authored,100,socket));
    seed();m.Put(action+0x30,std::uint8_t(1));check(O::Capture(image,player,read,s,true)&&O::PreRelease(s,read));
    m.Put(action+0x30,std::uint8_t(0));check(!O::PreRelease(s,read));m.Put(action+0x30,std::uint8_t(2));check(!O::PreRelease(s,read));
    for(float units:{1.f,100.f,300.f}){
        using namespace NativeThrowableKL2Math;Motion motion;const MotionKey key{1,2,3,4,5};
        const Basis identity{{0,0,1},{0,1,0},{1,0,0}};
        const CameraPose centre{identity,{}};
        CameraPose controller{identity,{2*units,1.4f*units,-3*units}},out;
        const auto near=[&](Vec3 a,Vec3 b){return NativeArmMath::Length(Subtract(a,b))<.001f*units;};
        check(!ArmMotion(motion,key,true,true,centre,controller,units,1000,1,out)&&near(out.position,controller.position));
        check(ArmMotion(motion,key,true,true,centre,controller,units,1105,2,out)&&
            near(out.position,Add(controller.position,Scale({.025f,.045f,-.12f},units))));
        const auto wind=out;
        check(ArmMotion(motion,key,true,false,centre,controller,units,1115,2,out)&&near(out.position,wind.position));
        check(ArmMotion(motion,key,true,false,centre,controller,units,1116,3,out)&&near(out.position,wind.position));
        auto last=out.position;
        for(unsigned frame=1;frame<=14;++frame){
            controller.position.x+=.01f*units;
            ArmMotion(motion,key,true,false,centre,controller,units,1116+frame*16,3+frame,out);
            check(out.position.y>=controller.position.y&&NativeArmMath::Length(Subtract(out.position,last))<.053f*units);
            last=out.position;
        }
        check(near(out.position,controller.position)&&near(out.basis.forward,controller.basis.forward));
        auto other=key;other.scene++;check(!ArmMotion(motion,other,false,false,centre,controller,units,1345,18,out)&&!motion.valid);
        const CameraPose vertical{{{0,1,0},{-1,0,0},{0,0,-1}},{}};
        check(!ArmMotion(motion,key,true,true,vertical,controller,units,1350,19,out));
        check(ArmMotion(motion,key,true,true,vertical,controller,units,1455,20,out)&&out.position.y>controller.position.y);
    }
    {
        using namespace NativeThrowableKL2Math;
        Torso torso;const BodyKey key{1,2,3,4,8,5};const Basis normal{{0,0,1},{0,1,0},{1,0,0}};
        const std::uint32_t parents[]={0,0,1,2,3,3,4,1}; // pelvis, spine, chest, shoulders, elbow, leg
        const std::uint8_t recovered[]={1,1,1,1,1,1,1,1};
        std::uint8_t changed[8]{};
        Bone pose[]={{normal,{}},{normal,{0,90,0}},{normal,{0,100,0}},{normal,{0,125,0}},
            {normal,{20,125,0}},{normal,{-20,125,0}},{normal,{30,100,0}},{normal,{-10,55,0}}};
        const auto apply=[&](bool carried,bool throwing,unsigned stance,unsigned tick){
            return HoldTorso(torso,key,7,stance,100,tick,carried,throwing,2,4,5,parents,pose,recovered,changed);};
        check(!apply(true,false,0,10));
        pose[1].position.y+=8;
        for(unsigned i=2;i<=6;++i)pose[i].position.x+=12;
        pose[6].position.z=16;pose[7].position.z=21;
        const auto nativeElbow=Subtract(pose[6].position,pose[4].position);
        check(apply(true,true,0,30)&&pose[2].position.x==0&&pose[2].position.y==108&&pose[3].position.y==133);
        const auto heldElbow=Subtract(pose[6].position,pose[4].position);
        check(pose[7].position.z==21&&changed[7]==0&&Dot(nativeElbow,heldElbow)==Dot(nativeElbow,nativeElbow));
        pose[3].position.x=20;check(apply(false,false,0,46)&&pose[3].position.x==0);
        pose[3].position.x=20;check(apply(false,false,0,131)&&std::fabs(pose[3].position.x-10.f)<.01f);
        pose[3].position.x=20;check(!apply(false,false,0,216)&&pose[3].position.x==20);
        check(!apply(true,false,0,230));
        check(!apply(true,true,1,246)&&!torso.retention.valid);
    }
    std::printf("KL2 throwable: %u checks passed.\n",checks);
}
