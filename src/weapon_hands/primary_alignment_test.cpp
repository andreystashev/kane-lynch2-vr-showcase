#include "primary_alignment.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
namespace A=PrimaryGripAlignment;
using namespace NativeCameraMath;
namespace {
unsigned checks=0;
void Check(bool ok,const char* text){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
CameraPose Pose(Vec3 p={}){return {{{0,0,1},{0,1,0},{1,0,0}},p};}
CameraPose Turn(CameraPose p,Vec3 axis,float radians){
 const float s=std::sin(radians/2);Quat q{axis.x*s,axis.y*s,axis.z*s,std::cos(radians/2)};
 p.basis={Rotate(q,p.basis.forward),Rotate(q,p.basis.up),Rotate(q,p.basis.right)};return p;
}
bool Near(Vec3 a,Vec3 b,float epsilon=.0001f){auto d=Subtract(a,b);return Dot(d,d)<epsilon*epsilon;}
void Sweep(float units,bool positive){
 auto socket=Turn(Pose({.05f*units,.025f*units,.01f*units}),{0,1,0},.21f);
 auto marker=positive?Pose({.3f*units,0,0}):Turn(Pose({.3f*units,0,0}),{0,1,0},3.14159265359f);
 for(unsigned i=0;i<360;++i){
  auto physical=Turn(Pose({.4f*units,1.3f*units,0}),{0,1,0},float(i)*.017f);
  physical=Turn(physical,{1,0,0},float(i%37)*.04f);
  A::Result aligned;
  Check(A::Align(6,physical,socket,marker,units,aligned),"qualified shotgun socket aligns through yaw/pitch sweep");
  Check(aligned.beforeDegrees>11&&aligned.beforeDegrees<13&&aligned.afterDegrees<.05f,"authored12deg mismatch removed, not a fixed world yaw");
  Check(!std::memcmp(&aligned.wrist.position,&physical.position,sizeof(Vec3)),"wrist pivot never translates");
  Check(Near(aligned.pointerRay,physical.basis.right)&&Near(aligned.afterRay,physical.basis.right),"muzzle direction follows actual controller pointer after correction");
  auto item=NativeWeaponKL2Math::ToWorld(aligned.wrist,socket);
  auto back=NativeWeaponKL2Math::ToLocal(aligned.wrist,item);
  Check(Near(back.position,socket.position)&&Near(back.basis.forward,socket.basis.forward)&&Near(back.basis.up,socket.basis.up),"gun remains in its authored palm contact");
  // Exercise the actual primary arm solver and the actual Fire ray consumer.
  const std::uint32_t parents[6]={UINT32_MAX,0,1,2,3,0};
  std::array<NativeRigMath::Bone,6> bones{},solved{};
  for(auto& b:bones)b.basis=Pose().basis;
  bones[1].position={0,1.4f*units,0};bones[2].position={.22f*units,1.15f*units,0};
  bones[3].position=physical.position;bones[4].position=Add(physical.position,{.03f*units,0,0});bones[5].position={4*units,0,0};
  NativeRigMath::Result result;
  Check(NativeRigMath::SolveArm(bones.data(),parents,6,1,2,3,aligned.wrist,{0,-1,1},solved.data(),result),"real IK accepts the aligned wrist target");
  CameraPose actual{solved[3].basis,solved[3].position};Vec3 ray;
  Check(A::Ray(actual,socket,marker,units,ray)&&Near(ray,physical.basis.right,.0002f),"real IK+authored item+native shot keep physical pointing direction");
  Check(!std::memcmp(&bones[5],&solved[5],sizeof(bones[5])),"unrelated body bone untouched");
  // No feedback: recomputing from a new device sample and same immutable
  // socket cannot compound last frame's correction, even across stereo eyes.
  A::Result repeated;Check(A::Align(6,physical,socket,marker,units,repeated)&&
      !std::memcmp(&repeated,&aligned,sizeof(aligned)),"same stereo input produces identical corrected contact without accumulated rotation");
 }
}
}
int main(){
 for(float units:{1.f,100.f})for(bool positive:{false,true})Sweep(units,positive);
 A::Result output;output.category=123;const auto sentinel=output;
 for(unsigned cat:{0u,1u,8u,9u,10u,11u,12u,13u,18u,UINT32_MAX}){
  Check(!A::Align(cat,Pose(),Pose(),Pose(),100,output),"pistols/revolvers/nonfirearms/unknown types preserve existing mapping");
  Check(!std::memcmp(&output,&sentinel,sizeof(output)),"rejected calibration never changes caller output");
 }
 for(unsigned cat:{2u,3u,4u,5u,6u,7u,14u,15u,16u,17u}){
  auto marker=Turn(Pose({30,0,0}),{0,1,0},3.14159265359f);
  Check(A::Align(cat,Pose(),Pose(),marker,100,output),"pinned long-gun catalog accepted with signed marker proof");
 }
 auto marker=Turn(Pose({30,0,0}),{0,1,0},3.14159265359f);
 for(unsigned side:{0u,1u}){
  auto wrist=Pose({30,20,50});
  const float sign=side?-1.f:1.f;
  wrist.basis.forward=Scale(wrist.basis.forward,sign);
  wrist.basis.up=Scale(wrist.basis.up,sign);
  const auto trimmed=A::Trim(wrist,side,30,-25);
  Check(ValidatePose(trimmed,.05f)&&Near(trimmed.position,wrist.position)&&trimmed.basis.right.y<-.05f&&trimmed.basis.right.z<-.04f,"same pitch/yaw directions about both wrist pivots");
  Check(Near(A::Trim(wrist,side,0,0).basis.right,wrist.basis.right),"zero trim preserves pointer");
  for(unsigned cat:{0u,1u})
   Check(A::Align(cat,trimmed,Turn(Pose(),{0,1,0},.11f),marker,100,output,true)&&Near(output.afterRay,trimmed.basis.right),"physical sidearm follows pointer using qualified marker");
 }
 auto sideways=Turn(Pose(),{0,1,0},1.2f);
 Check(!A::Align(6,Pose(),sideways,marker,100,output),"unqualified sideways equip socket never becomes calibration");
 auto bad=Pose();bad.basis.up.x=std::numeric_limits<float>::quiet_NaN();
 Check(!A::Align(6,bad,Pose(),marker,100,output),"nonfinite controller rejected");
 Check(!A::Align(6,Pose(),bad,marker,100,output),"nonfinite socket rejected");
 Check(!A::Align(6,Pose(),Pose(),bad,100,output),"nonfinite marker rejected");
 Check(!A::Align(6,Pose(),Pose(),marker,0,output),"invalid scale rejected");
 auto backward=Pose({-30,0,0});
 Check(!A::Align(6,Pose(),Pose(),backward,100,output),"opposite marker sign without outward muzzle proof rejected");
 std::printf("KL2 primary anatomical wrist alignment: %u checks PASS; native IK/shot consumers, no game started.\n",checks);
}
