#include "native_skin_math.hpp"
#include <cstdio>
#include <cstdlib>
#include <array>
#include <cstring>
#include <limits>

using namespace NativeCameraMath;
namespace {
unsigned checks=0;
void Check(bool value,const char* text){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
bool Near(float a,float b){return std::fabs(a-b)<.0001f;}
bool Near(Vec3 a,Vec3 b){return Near(a.x,b.x)&&Near(a.y,b.y)&&Near(a.z,b.z);}
Vec3 Apply(const float p[12],Vec3 point){return {p[0]*point.x+p[1]*point.y+p[2]*point.z+p[3],
    p[4]*point.x+p[5]*point.y+p[6]*point.z+p[7],p[8]*point.x+p[9]*point.y+p[10]*point.z+p[11]};}
CameraPose Pose(Quat q,Vec3 position) {
    return {{Rotate(q,{0,0,1}),Rotate(q,{0,1,0}),Rotate(q,{1,0,0})},position};
}
}
int main() {
    const std::uint32_t parents[3]={0,0,1};
    NativeSkinMath::BindLocal local[3]{};local[1].position={0,10,0};local[2].position={10,0,0};
    const float s=std::sqrt(.5f);local[2].rotation={0,0,s,s};
    CameraPose bind[3];Check(NativeSkinMath::BindPose(local,parents,3,bind),"hierarchical bind quaternion pose builds");
    Check(Near(bind[2].position,{10,10,0}),"child bind translation uses its actual parent");
    Check(Near(NativeRigMath::Transform(bind[2].basis,{1,0,0}),{0,1,0}),"bind quaternion XYZW and R/U/F axis order agree");
    {
        NativeSkinMath::BindPoseCache cache;
        CameraPose result[3]{};
        Check(cache.Resolve(local,parents,2,result)&&!std::memcmp(result,bind,2*sizeof(*bind)),
              "head anchor can prepare only the authored prefix");
        Check(cache.Resolve(local,parents,3,result)&&!std::memcmp(result,bind,sizeof(result)),
              "body extends the same prefix to exact cumulative bone transforms");
        Check(cache.Resolve(local,parents,2,result)&&!std::memcmp(result,bind,2*sizeof(*bind)),
              "the next eye reuses the validated prefix of the full bind pose");
        auto shifted=local[2];
        shifted.position.x+=2;
        NativeSkinMath::BindLocal changed[3]={local[0],local[1],shifted};
        Check(cache.Resolve(changed,parents,3,result)&&Near(result[2].position,{12,10,0}),
              "changed authored bytes invalidate reuse at the same addresses");
        const std::uint32_t invalid[3]={0,0,2};
        Check(!cache.Resolve(changed,invalid,3,result)&&cache.Resolve(local,parents,3,result)&&
              !std::memcmp(result,bind,sizeof(result)),"invalid hierarchy is never reused after a failed build");
        const std::uint32_t reparented[3]={0,0,0};
        Check(cache.Resolve(local,reparented,3,result)&&Near(result[2].position,{10,0,0}),
              "same authored transforms with a different hierarchy rebuild");
        Check(!cache.Resolve(local,parents,0,result)&&!cache.Resolve(local,parents,3,nullptr),
              "cache retains the validation contract for missing input and output");
    }
    for(unsigned i=0;i<3;++i) {
        const NativeRigMath::Bone pose{bind[i].basis,bind[i].position};float palette[12];
        Check(NativeSkinMath::Palette(bind[i],pose,palette),"native reflected FUR basis produces a proper GPU palette");
        Check(Near(Apply(palette,{2,13,4}),{2,13,4}),"bind pose skin is identity for an arbitrary vertex");
    }
    const NativeRigMath::Bone animated{{{1,0,0},{0,1,0},{0,0,-1}},{3,20,5}};
    float palette[12];Check(NativeSkinMath::Palette(bind[1],animated,palette),"animated palette builds");
    Check(Near(Apply(palette,{2,13,4}),{7,23,3}),"GPU three float4 rows map bind vertices through inverse bind and animated model pose");
    Check(Near(Apply(palette,bind[1].position),animated.position),"wrist bind origin lands at exact tracked native wrist");
    NativeRigMath::Bone recovered;
    Check(NativeSkinMath::PoseFromPalette(bind[1],palette,recovered),"original GPU pose recovers without reading mutable CPU animation");
    Check(Near(recovered.position,animated.position)&&Near(recovered.basis.forward,animated.basis.forward)&&
          Near(recovered.basis.up,animated.basis.up)&&Near(recovered.basis.right,animated.basis.right),"GPU palette and bind reconstruct the exact original cumulative pose");
    for(unsigned sample=0;sample<72;++sample) {
        const float angle=float(sample)*.0872664626f;
        const float sine=std::sin(angle*.5f),cosine=std::cos(angle*.5f);
        const CameraPose rest=Pose({sine*.26726124f,sine*.53452248f,sine*.80178373f,cosine},{12,-8,21});
        const CameraPose moved=Pose({sine*.70710678f,-sine*.70710678f,0,cosine},{-17,39,4});
        const NativeRigMath::Bone original{moved.basis,moved.position};
        float skin[12];NativeRigMath::Bone result;
        Check(NativeSkinMath::Palette(rest,original,skin),"rotated bind and animated palette builds");
        Check(NativeSkinMath::PoseFromPalette(rest,skin,result),"GPU original reconstructs across full rotation range");
        Check(Near(result.position,original.position)&&Near(result.basis.forward,original.basis.forward)&&
              Near(result.basis.up,original.basis.up)&&Near(result.basis.right,original.basis.right),"GPU recovery retains all original animated axes and position");
        const Vec3 bindVertex{5,13,-2};
        const Vec3 expected=Add(original.position,NativeRigMath::Transform(original.basis,
            NativeRigMath::Inverse(rest.basis,Subtract(bindVertex,rest.position))));
        Check(Near(Apply(skin,bindVertex),expected),"skin maps independent bind vertex through the original animated pose");
    }
    {
        constexpr unsigned count=8,upper=3,lower=4,wrist=5;
        const std::uint32_t hierarchy[count]={0,0,1,1,3,4,5,0};
        NativeSkinMath::BindLocal restLocal[count]{};
        restLocal[1].position={0,110,0};restLocal[2].position={0,40,0};
        restLocal[3].position={18,28,0};restLocal[4].position={8,-24,1};
        restLocal[5].position={9,-22,-3};restLocal[6].position={6,0,0};restLocal[7].position={-10,40,0};
        CameraPose rest[count];Check(NativeSkinMath::BindPose(restLocal,hierarchy,count,rest),"GPU arm test has complete native bind hierarchy");
        std::array<std::array<float,12>,count> native{};
        std::array<NativeRigMath::Bone,count> raw{},posed{};
        for(unsigned i=0;i<count;++i) {
            const NativeRigMath::Bone bone{rest[i].basis,rest[i].position};
            Check(NativeSkinMath::Palette(rest[i],bone,native[i].data()),"original native palette builds for test skeleton");
        }
        // Unused native slots may carry a special matrix. They must remain
        // exact bytes even when they cannot be interpreted as a rigid bone.
        native[0][0]=std::numeric_limits<float>::quiet_NaN();
        const auto source=native;auto gpu=source;
        for(unsigned i=upper;i<=6;++i)
            Check(NativeSkinMath::PoseFromPalette(rest[i],source[i].data(),raw[i]),"arm input comes from original GPU palette");
        const CameraPose target{rest[wrist].basis,Add(rest[upper].position,{0,-25,24})};
        NativeRigMath::Result solve;
        Check(NativeRigMath::SolveArm(raw.data(),hierarchy,count,upper,lower,wrist,target,{1,-.5f,0},posed.data(),solve),"IK solves the recovered GPU arm without any CPU animation pose");
        for(unsigned i=upper;i<count;++i)if(NativeRigMath::Descendant(i,upper,hierarchy)) {
            Check(NativeSkinMath::Palette(rest[i],posed[i],gpu[i].data()),"only solved arm descendants receive replacement matrices");
            Check(Near(Apply(gpu[i].data(),rest[i].position),posed[i].position),"replacement palette reaches each solved joint exactly");
        }
        Check(Near(posed[wrist].position,target.position),"GPU reconstructed arm reaches reachable controller target");
        for(unsigned i:{0u,1u,2u,7u})
            Check(!std::memcmp(gpu[i].data(),source[i].data(),sizeof(gpu[i])),"torso head legs and special slots preserve original palette bytes");
        Check(!std::memcmp(native.data(),source.data(),sizeof(native)),"source native palette remains completely read-only");
    }
    {
        const NativeRigMath::Bone before=recovered;
        float corrupt[12];std::memcpy(corrupt,palette,sizeof(corrupt));corrupt[3]=std::numeric_limits<float>::infinity();
        Check(!NativeSkinMath::PoseFromPalette(bind[1],corrupt,recovered)&&!std::memcmp(&before,&recovered,sizeof(before)),"nonfinite GPU input rejects without changing the output pose");
        Check(!NativeSkinMath::PoseFromPalette(bind[1],nullptr,recovered)&&!std::memcmp(&before,&recovered,sizeof(before)),"missing GPU palette rejects without changing the output pose");
        std::memcpy(corrupt,palette,sizeof(corrupt));corrupt[0]*=2;corrupt[4]*=2;corrupt[8]*=2;
        Check(!NativeSkinMath::PoseFromPalette(bind[1],corrupt,recovered)&&!std::memcmp(&before,&recovered,sizeof(before)),"nonrigid GPU matrix rejects without changing the output pose");
    }
    for(float units:{50.f,100.f,200.f})for(unsigned sample=0;sample<72;++sample) {
        const float angle=sample*.0872664626f;
        const CameraPose bindHead=Pose({0,0,0,1},{0,1.53f*units,-.13f*units});
        const Vec3 authoredOffset{-.105f*units,.095f*units,-.089f*units};
        CameraPose bindEye=bindHead;bindEye.position=Add(bindHead.position,authoredOffset);
        const auto animated=Pose({0,std::sin(angle*.5f),0,std::cos(angle*.5f)},
                                 {.02f*units,1.52f*units,-.12f*units});
        const NativeRigMath::Bone realHead{animated.basis,animated.position};
        Vec3 eye;
        Check(NativeSkinMath::AnatomicalEye(bindHead,bindEye,realHead,units,eye),"verified real HEAD plus bind eye marker yields anatomical eye");
        const auto expected=Add(realHead.position,NativeRigMath::Transform(realHead.basis,authoredOffset));
        Check(Near(eye,expected),"authored eye offset follows actual head rotation and posture");
        auto recoilHelper=bindEye;recoilHelper.position=Add(expected,{0,0,-.5f*units});
        float skin[12];NativeRigMath::Bone recoveredHelper;
        Check(NativeSkinMath::Palette(bindEye,{recoilHelper.basis,recoilHelper.position},skin)&&
              NativeSkinMath::PoseFromPalette(bindEye,skin,recoveredHelper)&&Near(recoveredHelper.position,recoilHelper.position),
              "independent helper palette reproduces the measured half-metre animation kick");
        Check(!Near(eye,recoveredHelper.position),"camera/body eye cannot inherit animated HEAD_ATTACHER recoil");
        const auto sentinel=eye;auto unrelated=bindEye;unrelated.position.x+=units;
        Check(!NativeSkinMath::AnatomicalEye(bindHead,unrelated,realHead,units,eye)&&Near(eye,sentinel),
              "unrelated eye marker beyond anatomical bound leaves output unchanged");
    }
    const std::uint32_t broken[3]={0,0,2};Check(!NativeSkinMath::BindPose(local,broken,3,bind),"cyclic bind parent rejected");
    local[2].rotation={0,0,0,0};Check(!NativeSkinMath::BindPose(local,parents,3,bind),"invalid native bind quaternion rejected");
    std::printf("Native GPU skin math: %u checks passed.\n",checks);return 0;
}
