#include "native_helicopter_kl2.hpp"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <limits>
#include <vector>
#include <fstream>
namespace {
using namespace NativeCameraMath;
namespace H=NativeHelicopterKL2;
unsigned checks=0;
void Check(bool okay,const char* text){++checks;if(!okay){std::printf("FAIL: %s\n",text);std::exit(1);}}
bool Near(Vec3 a,Vec3 b,float tolerance=.015f){const auto d=Subtract(a,b);return Dot(d,d)<tolerance*tolerance;}
const CameraPose identity{{{0,0,1},{0,1,0},{1,0,0}},{}};
struct Memory {
    std::map<std::uintptr_t,unsigned char> bytes;
    template<class T>void Put(std::uintptr_t at,const T& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);for(unsigned i=0;i<sizeof(value);++i)bytes[at+i]=p[i];}
    bool Read(std::uintptr_t at,void* out,std::size_t n)const{auto* p=static_cast<unsigned char*>(out);for(std::size_t i=0;i<n;++i){const auto f=bytes.find(at+i);if(f==bytes.end())return false;p[i]=f->second;}return true;}
};
void Capture(){
    constexpr unsigned image=0x400000,player=0x200000,movement=0x210000,geometry=0x220000,parent=0x230000,group=0x240000,heli=0x250000,heliGeometry=0x260000,data=0x270000;
    Memory m;m.Put(image+0x9D265C,data);m.Put(data,image+0x7BEE6C);m.Put(data+0x898,std::int8_t(0));m.Put(data+0x828,player);m.Put(player,image+0x7B45F4);
    m.Put(player+0x6B4,movement);m.Put(movement,image+H::PassengerVtable);m.Put(movement+0x44,H::PassengerId);m.Put(movement+0x38,player);m.Put(movement+0x54,player);
    m.Put(player+4,geometry);NativeCameraKL2Anchor::Geometry g;g.pose=identity;g.parent=parent;m.Put(geometry,g);m.Put(geometry+0x60,player);
    g.pose.position={-24982.67f,8789.47f,-9171.21f};g.parent=0;m.Put(parent,g);m.Put(parent+0x60,group);m.Put(group,image+H::GroupVtable);m.Put(group+4,parent);
    m.Put(player+0xD50,heli+0x7F4);m.Put(player+0xD54,heli+0x7FC);m.Put(heli+0x7F4,heli);m.Put(heli+0x7F8,2u);m.Put(heli+0x7FC,heli);m.Put(heli+0x800,3u);
    m.Put(heli,image+H::HeliVtable);m.Put(heli+4,heliGeometry);m.Put(heliGeometry+0x60,heli);
    auto read=[&](std::uintptr_t at,void* out,std::size_t n){return m.Read(at,out,n);};H::Cabin c;
    Check(H::Capture(image,player,read,c)&&c.parent==parent&&c.carrier==heli&&c.bones[1]==3,"current owned passenger captures the native seat parent and two heli references");
    const auto original=m.bytes;
    m.Put(movement+0x44,3u);Check(!H::Capture(image,player,read,c),"ordinary walking cannot claim cabin movement");m.bytes=original;
    m.Put(movement+0x54,player+4);Check(!H::Capture(image,player,read,c),"passenger alternate owner must match");m.bytes=original;
    m.Put(heli,image+H::HeliVtable+4);Check(!H::Capture(image,player,read,c),"arbitrary parented props are not helicopters");m.bytes=original;
    m.Put(heliGeometry+0x60,player);Check(!H::Capture(image,player,read,c),"heli geometry backlink is required");m.bytes=original;
    m.Put(parent+0x50,parent);Check(!H::Capture(image,player,read,c),"cyclic geometry cannot form a moving reference");m.bytes=original;
    m.Put(group+4,geometry);Check(!H::Capture(image,player,read,c),"seat group geometry backlink must agree");m.bytes=original;
    m.Put(geometry+0x60,heli);Check(!H::Capture(image,player,read,c),"another character's geometry is never moved");m.bytes=original;
    m.Put(heli+0x800,6u);Check(!H::Capture(image,player,read,c),"unknown native seat role is rejected");m.bytes=original;
    m.Put(player+0x6B4,movement+4);Check(!H::Capture(image,player,read,c),"inactive registered movement is not enough");m.bytes=original;
    bool swap=false;
    auto changed=[&](std::uintptr_t at,void* out,std::size_t n){const auto ok=m.Read(at,out,n);if(at==heliGeometry+0x60&&!swap){m.Put(player+0x6B4,movement+4);swap=true;}return ok;};
    Check(!H::Capture(image,player,changed,c),"movement change during capture invalidates the snapshot");
}
void MovingPairs(){
    H::Cabin a;a.player=1;a.movement=2;a.geometry=3;a.parent=4;a.carrier=5;a.local=identity;a.frame=identity;
    const auto localEye=CameraPose{identity.basis,{12,160,-40}};const auto captured=H::World(a.frame,localEye);
    for(unsigned i=0;i<180;++i){
        auto b=a;const float angle=float(i)*.0174532925f;
        const Quat q=Multiply(Quat{0,std::sin(angle*.5f),0,std::cos(angle*.5f)},Quat{std::sin(angle*.1f),0,0,std::cos(angle*.1f)});
        b.frame={{Rotate(q,identity.basis.forward),Rotate(q,identity.basis.up),Rotate(q,identity.basis.right)},{-25000.f+float(i)*100,9000.f,5000.f}};
        b.local.position={5,0,-7};CameraPose out;
        Check(H::FollowPair(captured,a,b,nullptr,100,out),"fast scripted translation/banking is valid inside the same cabin");
        const auto local=H::Local(b.frame,out);
        Check(Near(local.position,{17,160,-47})&&Near(local.basis.forward,localEye.basis.forward),"second eye retains relative heading and the native local locomotion delta");
        const auto head=H::World(b.frame,CameraPose{identity.basis,{5,90,-7}}).position;
        Check(H::FollowPair(captured,a,b,&head,100,out)&&Near(H::Local(b.frame,out).position,{17,90,-47}),"posture height is followed along the banked cabin's up axis");
    }
    auto b=a;b.frame.position={300,0,0};CameraPose out;
    Check(!NativeCameraKL2Math::FollowPairCentre(captured,{},b.frame.position,nullptr,100,out)&&H::FollowPair(captured,a,b,nullptr,100,out),"reproduces the old half-metre world-motion rejection and accepts native carrier travel");
    b.local.position.x=51;Check(!H::FollowPair(captured,a,b,nullptr,100,out),"half-metre teleport fence remains for local cabin displacement");b=a;b.parent=99;
    Check(!H::FollowPair(captured,a,b,nullptr,100,out),"another seat parent cannot borrow the first eye");b=a;b.carrier=99;
    Check(!H::FollowPair(captured,a,b,nullptr,100,out),"another helicopter cannot borrow a stereo reference");
}
void Walking(){
    const CameraPose seatInHeli{{{1,0,0},{0,1,0},{0,0,-1}},{-115,-220.5f,-328}};
    auto eye=identity;Vec3 p{0,3,0},out;
    Check(H::Walk(p,seatInHeli,identity.basis,eye,0,1,.05f,100,false,out)&&Near(out,{0,3,3.75f}),"walking retains native local floor height");
    Check(H::Walk(p,seatInHeli,identity.basis,eye,0,1,.05f,100,true,out)&&Near(out,{0,3,2.25f}),"native crouch still slows cabin movement");
    CameraPose nativeTurned{{{1,0,0},{0,1,0},{0,0,-1}},{}};
    Check(H::Walk(p,seatInHeli,identity.basis,nativeTurned,-1,0,.05f,100,false,out)&&Near(out,{0,3,3.75f}),"host keys already rotated into native camera heading are transformed only once");
    for(float marker:{-328.0888f,-208.1346f,6.7832f,126.7374f}){
        Vec3 local;Check(H::FloorLocal(seatInHeli,-115,marker,3,local),"authored passenger marker maps onto the current seat floor");
        Check(H::Walk(local,seatInHeli,identity.basis,eye,0,0,.02f,100,false,out)&&Near(H::CabinPoint(seatInHeli,out),H::CabinPoint(seatInHeli,local)),"all four native cover/seat positions are inside the shared cabin area");
    }
    for(unsigned i=0;i<1200;++i){Check(H::Walk(p,seatInHeli,identity.basis,eye,-1,1,.05f,100,false,out),"bounded step through the passenger cabin");p=out;}
    Check(Near(H::CabinPoint(seatInHeli,p),{65,-217.5f,205})&&p.x<-400,"movement reaches the far cover beyond the old75cm seat limit");
    for(unsigned i=0;i<1200;++i){Check(H::Walk(p,seatInHeli,identity.basis,eye,1,-1,.05f,100,false,out),"bounded return through the cabin");p=out;}
    Check(Near(H::CabinPoint(seatInHeli,p),{-135,-217.5f,-355}),"side and rear limits still stop movement outside the cabin");
    Check(!H::Walk(p,seatInHeli,identity.basis,eye,0,1,.5f,100,false,out),"pause cannot integrate a catch-up jump");
    Check(!H::Walk({500,0,0},seatInHeli,identity.basis,eye,1,0,.02f,100,false,out),"foreign/scripted displacement is not teleported back into the cabin");
    const auto sentinel=out;Check(!H::Walk(p,seatInHeli,identity.basis,eye,std::nanf(""),0,.02f,100,false,out)&&Near(out,sentinel),"invalid input leaves output untouched");
    const CameraPose actualSeat{{{1,0,0},{0,.999618f,-.027637f},{0,-.027637f,-.999618f}},{-115,-220.5003f,-328.0888f}};
    for(unsigned i=0;i<36;++i){
        const float half=float(i)*.08726646f;const Quat q{0,std::sin(half),0,std::cos(half)};
        const Basis worldSeat{Rotate(q,identity.basis.forward),Rotate(q,identity.basis.up),Rotate(q,identity.basis.right)};
        const CameraPose worldEye{worldSeat,{}};Vec3 local;
        Check(H::FloorLocal(actualSeat,65,205,3,local)&&H::Walk(local,actualSeat,worldSeat,worldEye,-1,1,.05f,100,false,out),"measured tilted seat floor works through helicopter heading changes");
        const auto point=H::CabinPoint(actualSeat,out);
        Check(std::fabs(point.x-65)<.01f&&std::fabs(point.z-205)<.01f&&out.y==3,"helicopter-space limits preserve native floor Y at the far cabin corner");
    }
}
void NativeProfile(const char* path){
    std::ifstream file(path,std::ios::binary);const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(file)),{});
    Check(bytes.size()>1024,"read original executable without starting it");
    const auto u32=[&](unsigned at){std::uint32_t value;std::memcpy(&value,bytes.data()+at,4);return value;};
    const auto u16=[&](unsigned at){std::uint16_t value;std::memcpy(&value,bytes.data()+at,2);return value;};
    const auto pe=u32(0x3C),table=pe+24+u16(pe+20);std::vector<unsigned char> image(u32(pe+24+56));
    for(unsigned i=0;i<u16(pe+6);++i){const auto at=table+i*40;std::memcpy(image.data()+u32(at+12),bytes.data()+u32(at+20),u32(at+16));}
    const auto read=[&](std::uintptr_t at,void* out,std::size_t n){if(at<0x400000||at-0x400000+n>image.size())return false;std::memcpy(out,image.data()+at-0x400000,n);return true;};
    Check(H::SetterProfile(0x400000,read),"original native local-position setter and actor vslot agree");
    image[0xF0920]^=1;Check(!H::SetterProfile(0x400000,read),"changed setter instructions do not authorize a native call");
}
}
int main(int argc,char** argv){Capture();MovingPairs();Walking();for(int i=1;i<argc;++i)NativeProfile(argv[i]);std::printf("KL2 helicopter ownership/local locomotion/stereo: %u checks PASS.\n",checks);}
