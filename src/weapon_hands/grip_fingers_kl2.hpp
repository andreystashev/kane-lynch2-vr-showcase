#pragma once
#include "native_rig_math.hpp"
#include "native_weapon_kl2_math.hpp"
namespace GripFingersKL2 {
using namespace NativeCameraMath;
using NativeRigMath::Bone;
struct Chains {unsigned wrist=0,index[5][3]{};};
// Copy joint directions from the native weapon-holding right hand, reflected
// about anatomical wrist Y. Target MCP roots, segment lengths and wrist stay
// untouched. Alignment uses proper rotations, never reflected bone bases.
inline bool Mirror(const Bone* source,Bone* target,unsigned count,const Chains& right,const Chains& left,float units){
    if(!source||!target||right.wrist>=count||left.wrist>=count||count>NativeRigMath::MaximumBones||
       !std::isfinite(units)||units<1||units>1000)return false;
    const auto wrist=source[right.wrist].basis,goal=target[left.wrist].basis;
    if(!ValidateBasis(wrist,.05f)||!ValidateBasis(goal,.05f))return false;
    std::array<Bone,15> next;Vec3 directions[5][3]{};unsigned curled=0;
    for(unsigned f=0;f<5;++f){
        for(unsigned j=0;j<3;++j){
            const auto r=right.index[f][j],l=left.index[f][j];
            if(r>=count||l>=count||!r||!l||!ValidatePose({source[r].basis,source[r].position},.05f)||
               !ValidatePose({target[l].basis,target[l].position},.05f))return false;
            next[f*3+j]=target[l];
        }
        for(unsigned j=0;j<2;++j){
            auto delta=Subtract(source[right.index[f][j+1]].position,source[right.index[f][j]].position);
            const float length=std::sqrt(Dot(delta,delta));
            if(length<.005f*units||length>.10f*units)return false;
            delta=Scale(delta,1/length);directions[f][j]=NativeRigMath::Inverse(wrist,delta);directions[f][j].y=-directions[f][j].y;
        }
        directions[f][2]=NativeRigMath::Inverse(wrist,source[right.index[f][2]].basis.right);directions[f][2].y=-directions[f][2].y;
        if(f>=2&&Dot(directions[f][0],directions[f][1])<.85f)++curled;
    }
    if(curled<2)return false; // Never adopt a native open/manipulating donor.
    for(unsigned f=0;f<5;++f){auto* chain=next.data()+f*3;
        for(unsigned j=0;j<2;++j){
            const auto delta=Subtract(chain[j+1].position,chain[j].position);const float length=std::sqrt(Dot(delta,delta));
            if(length<.005f*units||length>.10f*units)return false;
            Quat rotation;if(!NativeRigMath::Align(delta,NativeRigMath::Transform(goal,directions[f][j]),rotation))return false;
            const auto pivot=chain[j].position;
            for(unsigned k=j;k<3;++k){chain[k].position=Add(pivot,Rotate(rotation,Subtract(chain[k].position,pivot)));
                chain[k].basis={Rotate(rotation,chain[k].basis.forward),Rotate(rotation,chain[k].basis.up),Rotate(rotation,chain[k].basis.right)};}
        }
        Quat rotation;if(!NativeRigMath::Align(chain[2].basis.right,NativeRigMath::Transform(goal,directions[f][2]),rotation))return false;
        chain[2].basis={Rotate(rotation,chain[2].basis.forward),Rotate(rotation,chain[2].basis.up),Rotate(rotation,chain[2].basis.right)};
    }
    for(const auto& bone:next)if(!ValidatePose({bone.basis,bone.position},.05f))return false;
    for(unsigned f=0;f<5;++f)for(unsigned j=0;j<3;++j)target[left.index[f][j]]=next[f*3+j];
    return true;
}
// Native animation can keep clutching a holstered weapon. Restore only
// the released fingers to this character's rest curl in the solved wrist,
// leaving the MCP roots and the lengths of all live segments unchanged.
inline bool Relax(Bone* bones,const CameraPose* bind,unsigned count,const Chains& chains,float grip,float trigger){
    if(!bones||!bind||count>NativeRigMath::MaximumBones||chains.wrist>=count||
       !std::isfinite(grip)||!std::isfinite(trigger)||grip<0||grip>1||trigger<0||trigger>1)return false;
    const auto& wrist=bones[chains.wrist];
    CameraPose mapping;
    if(!NativeWeaponKL2Math::ParentFrame({wrist.basis,wrist.position},bind[chains.wrist],mapping))return false;
    std::array<Bone,15> next;
    for(unsigned f=0;f<5;++f){
        const float weight=std::clamp(((f==1?trigger:grip)-.10f)/.45f,0.f,1.f);
        for(unsigned j=0;j<3;++j){
            const auto i=chains.index[f][j];
            if(!i||i==chains.wrist||i>=count)return false;
            const auto rest=NativeWeaponKL2Math::ToWorld(mapping,bind[i]);
            CameraPose target;
            if(!NativeWeaponKL2Math::BlendGrip(rest,{bones[i].basis,bones[i].position},weight,target))return false;
            auto& bone=next[f*3+j];bone={target.basis,bones[i].position};
            if(j){
                const auto& parent=bones[chains.index[f][j-1]];
                const auto& posed=next[f*3+j-1];
                const auto local=NativeRigMath::Inverse(parent.basis,Subtract(bones[i].position,parent.position));
                bone.position=Add(posed.position,NativeRigMath::Transform(posed.basis,local));
                if(!Finite(bone.position))return false;
            }
        }
    }
    for(unsigned f=0;f<5;++f)for(unsigned j=0;j<3;++j)bones[chains.index[f][j]]=next[f*3+j];
    return true;
}
// The MCP plane is not the hollow of a closed hand. Fit that hollow to the
// real joint arcs of the three gripping fingers; the trigger finger is often
// straight in the native pistol pose and is deliberately not a donor here.
// The returned contact uses F=thumb/part length, U=finger ray, R=palm normal.
inline bool Cavity(const Bone* bones,unsigned count,const Chains& chains,float units,CameraPose& wristLocal){
    if(!bones||count>NativeRigMath::MaximumBones||chains.wrist>=count||!std::isfinite(units)||units<1||units>1000)return false;
    const auto& wrist=bones[chains.wrist];if(!ValidatePose({wrist.basis,wrist.position},.05f))return false;
    Vec3 centre{};
    for(unsigned f=1;f<5;++f){const auto at=chains.index[f][0];if(!at||at>=count||!Finite(bones[at].position))return false;
        for(unsigned previous=1;previous<f;++previous)if(chains.index[previous][0]==at)return false;
        centre=Add(centre,Scale(bones[at].position,.25f));}
    Vec3 fingers,thumb;
    if(!NativeArmMath::Unit(wrist.basis.right,fingers))return false;
    const auto across=Subtract(bones[chains.index[1][0]].position,bones[chains.index[4][0]].position);
    if(!NativeArmMath::Unit(Subtract(across,Scale(fingers,Dot(across,fingers))),thumb))return false;
    const Vec3 normal=Cross(fingers,thumb);const Basis frame{thumb,fingers,normal};
    if(!ValidateBasis(frame,.05f))return false;
    Vec3 fitted{};unsigned donors=0;
    for(unsigned f=2;f<5;++f){Vec3 p[3];
        for(unsigned j=0;j<3;++j){const auto at=chains.index[f][j];if(!at||at>=count||!ValidatePose({bones[at].basis,bones[at].position},.05f))return false;
            p[j]=Scale(NativeRigMath::Inverse(frame,Subtract(bones[at].position,centre)),1.f/units);}
        const auto a=Subtract(p[1],p[0]),b=Subtract(p[2],p[0]);
        const float cross=a.x*b.y-a.y*b.x;
        const float lengthA=std::sqrt(a.x*a.x+a.y*a.y),lengthB=NativeArmMath::Length(Subtract(p[2],p[1]));
        if(lengthA<.005f||lengthA>.10f||lengthB<.005f||lengthB>.10f||std::fabs(cross)<.00004f)continue;
        const float aa=a.x*a.x+a.y*a.y,bb=b.x*b.x+b.y*b.y;
        const Vec3 c{p[0].x+(aa*b.y-bb*a.y)/(2*cross),p[0].y+(a.x*bb-b.x*aa)/(2*cross),0};
        const float radius=std::sqrt((c.x-p[0].x)*(c.x-p[0].x)+(c.y-p[0].y)*(c.y-p[0].y));
        if(!Finite(c)||radius<.012f||radius>.065f)continue;
        fitted=Add(fitted,c);++donors;
    }
    if(donors<2)return false;
    fitted=Scale(fitted,units/float(donors));
    const CameraPose contact{frame,Add(centre,NativeRigMath::Transform(frame,fitted))};
    const auto local=NativeRigMath::ToModel({wrist.basis,wrist.position},contact);
    if(!ValidatePose(local,.05f)||NativeArmMath::Length(local.position)>.22f*units)return false;
    wristLocal=local;return true;
}
namespace Surface {
inline float PointBox(Vec3 p,Vec3 half){const float x=std::max(std::fabs(p.x)-half.x,0.f),y=std::max(std::fabs(p.y)-half.y,0.f);return x*x+y*y;}
inline float PointSegment(Vec3 p,Vec3 a,Vec3 b){const auto d=Subtract(b,a);const float length=d.x*d.x+d.y*d.y;
    const float t=length>0?std::clamp(((p.x-a.x)*d.x+(p.y-a.y)*d.y)/length,0.f,1.f):0;
    const float x=p.x-a.x-t*d.x,y=p.y-a.y-t*d.y;return x*x+y*y;}
// Exact distance of a 2D segment to a box, including crossing an edge.
inline float SegmentBox(Vec3 a,Vec3 b,Vec3 half){
    float lo=0,hi=1;const auto d=Subtract(b,a);bool intersects=true;
    for(unsigned axis=0;axis<2;++axis){const float start=axis?a.y:a.x,delta=axis?d.y:d.x,h=axis?half.y:half.x;
        if(std::fabs(delta)<1e-8f){if(std::fabs(start)>h)intersects=false;}
        else{float first=(-h-start)/delta,last=(h-start)/delta;if(first>last)std::swap(first,last);lo=std::max(lo,first);hi=std::min(hi,last);}}
    if(intersects&&lo<=hi)return 0;
    float distance=std::min(PointBox(a,half),PointBox(b,half));
    for(float x:{-half.x,half.x})for(float y:{-half.y,half.y})distance=std::min(distance,PointSegment({x,y,0},a,b));return distance;
}
inline Vec3 Boundary(Vec3 direction,Vec3 half,float pad){
    float lo=0,hi=std::sqrt(half.x*half.x+half.y*half.y)+pad;
    for(unsigned i=0;i<14;++i){const float mid=(lo+hi)*.5f;if(PointBox(Scale(direction,mid),half)<pad*pad)lo=mid;else hi=mid;}
    return Scale(direction,hi);
}
inline bool RotateChain(Bone* chain,const Vec3 positions[3],Vec3 distal){
    for(unsigned j=0;j<2;++j){Quat q;if(!NativeRigMath::Align(Subtract(chain[j+1].position,chain[j].position),Subtract(positions[j+1],positions[j]),q))return false;
        const auto pivot=chain[j].position;for(unsigned k=j;k<3;++k){chain[k].position=Add(pivot,Rotate(q,Subtract(chain[k].position,pivot)));
            chain[k].basis={Rotate(q,chain[k].basis.forward),Rotate(q,chain[k].basis.up),Rotate(q,chain[k].basis.right)};}}
    Quat q;if(!NativeRigMath::Align(chain[2].basis.right,distal,q))return false;
    chain[2].basis={Rotate(q,chain[2].basis.forward),Rotate(q,chain[2].basis.up),Rotate(q,chain[2].basis.right)};
    for(unsigned j=0;j<3;++j){if(!ValidatePose({chain[j].basis,chain[j].position},.05f))return false;}return true;
}
}
// A wider part needs a larger hollow than the original pistol donor. Move
// the contact inward relative to the MCP centre, so anchoring it to a part
// moves the hand outward. This is a geometric clearance along the measured
// palm-to-cavity direction, not a wrist-space placement constant. The box
// axes must correspond to the cavity axes (F=length, U=depth, R=width).
inline bool ClearContact(const CameraPose& cavity,const CameraPose& palm,Vec3 half,float units,CameraPose& output){
    if(!ValidatePose(cavity,.05f)||!ValidatePose(palm,.05f)||!Finite(half)||half.x<=0||half.y<=0||half.z<=0||
       !std::isfinite(units)||units<1||units>1000)return false;
    auto point=Scale(NativeRigMath::Inverse(cavity.basis,Subtract(palm.position,cavity.position)),1.f/units);point.z=0;
    Vec3 outward;if(!NativeArmMath::Unit(point,outward)||NativeArmMath::Length(point)>.12f)return false;
    half=Scale(half,1.f/units);constexpr float pad=.008f;
    float lo=0,hi=0;
    if(Surface::PointBox(point,half)<pad*pad){hi=.06f;
        if(Surface::PointBox(Add(point,Scale(outward,hi)),half)<pad*pad)return false;
        for(unsigned i=0;i<16;++i){const float middle=(lo+hi)*.5f;
            if(Surface::PointBox(Add(point,Scale(outward,middle)),half)<pad*pad)lo=middle;else hi=middle;}}
    auto next=cavity;next.position=Subtract(next.position,Scale(NativeRigMath::Transform(cavity.basis,outward),hi*units));
    if(!ValidatePose(next,.05f))return false;output=next;return true;
}
// Keep a dedicated, handed slide pinch in the actual gun frame. Native slide
// bones may point either way; a free controller crossing the slide centre must
// not choose the other side and rotate a left wrist by 180 degrees. The left
// support hand stays at gun-left, and a right support hand stays at gun-right.
// Donor anatomy supplies the proper finger/normal signs without a reflection.
// slideTop/contact retain the native top-plane convention for exact placement.
inline bool SlideTarget(const CameraPose& slideTop,Vec3 half,Vec3 contact,const Basis& gun,
                        const CameraPose& cavityLocal,const CameraPose& palmLocal,float units,CameraPose& output,unsigned supportHand){
    if(supportHand>1||!ValidateBasis(gun,.05f)||!ValidatePose(slideTop,.05f)||!ValidatePose(cavityLocal,.05f)||
       !ValidatePose(palmLocal,.05f)||!Finite(contact)||!Finite(half)||half.x<=0||half.y<=0||half.z<=0||
       !std::isfinite(units)||units<1||units>1000)return false;
    const auto palm=NativeRigMath::Inverse(cavityLocal.basis,Subtract(palmLocal.position,cavityLocal.position));
    const float side=supportHand?1.f:-1.f;
    // The hollow's normal sign follows the native finger curl, not the hand
    // index. A valid left donor can curl either way in its wrist frame. The
    // caller proves which receiving hand supplied this measured contact.
    // Keep the anatomical orientation fixed and place its MCP outside the
    // requested gun side through translation. A change in native curl must
    // not rotate the same wrist180 degrees on its next grasp.
    if(!Finite(palm)||std::fabs(palm.x)<.001f*units||NativeArmMath::Length(palm)>.12f*units)return false;
    const auto outward=gun.right;
    const auto forward=Cross(gun.up,outward);
    const CameraPose desired{{gun.up,forward,outward},Subtract(contact,Scale(slideTop.basis.up,half.y))};
    // Re-express real bounds before clearance; native axis permutations must
    // not make slide length act as palm thickness or move the wrist inward.
    const auto extent=[&](Vec3 axis){return std::fabs(Dot(axis,slideTop.basis.right))*half.x+
        std::fabs(Dot(axis,slideTop.basis.up))*half.y+std::fabs(Dot(axis,slideTop.basis.forward))*half.z;};
    const Vec3 gunHalf{extent(gun.right),extent(gun.up),extent(gun.forward)};
    // Move along the palm normal only. Generic magazine radial clearance
    // mixes width with barrel length; a shallow native curl can then require
    // more than the old6cm cap and reject every otherwise valid slide grip.
    auto local=cavityLocal;
    const float palmOutside=side*std::max(std::fabs(palm.x),gunHalf.x+.008f*units);
    const float correction=palm.x-palmOutside;
    if(std::fabs(correction)>.10f*units)return false;
    local.position=Add(local.position,Scale(cavityLocal.basis.right,correction));
    return NativeWeaponKL2Math::ParentFrame(desired,local,output);
}
// Side pinch: thumb pad reaches the opposite upper edge; index/middle pads
// press the near wall. Ring/little fingers keep separate, relaxed vertical
// rows beside the slide. Every MCP root, length and proper bone basis stays
// native. This adapts a donor pose; it is not an authored animation clip.
inline bool FitSlide(Bone* bones,unsigned count,const Chains& chains,const CameraPose& shape,Vec3 half,float units){
    if(!bones||count>NativeRigMath::MaximumBones||chains.wrist>=count||!ValidatePose(shape,.05f)||!Finite(half)||
       !std::isfinite(units)||units<1||units>1000||half.x<=0||half.y<=0||half.z<=0||half.x>.10f*units||half.y>.10f*units||half.z>.4f*units)return false;
    std::array<Bone,15> next;bool fitted[5]{};unsigned fittedCount=0;
    for(unsigned f=0;f<5;++f)for(unsigned j=0;j<3;++j){const auto at=chains.index[f][j];
        if(!at||at>=count||!ValidatePose({bones[at].basis,bones[at].position},.05f))return false;
        for(unsigned previous=0;previous<f*3+j;++previous)if(chains.index[previous/3][previous%3]==at)return false;
        next[f*3+j]=bones[at];}
    const float spacing=NativeArmMath::Length(Subtract(next[3].position,next[12].position))/3.f;
    const float pad=std::clamp(spacing*.32f,.0045f*units,.008f*units);
    float rootSide=0;for(unsigned f=1;f<5;++f)rootSide+=NativeRigMath::Inverse(shape.basis,Subtract(next[f*3].position,shape.position)).x;
    const float nearSide=rootSide<0?-1.f:1.f;
    const float fingerForward=Dot(bones[chains.wrist].basis.right,shape.basis.forward)<0?-1.f:1.f;
    const auto segmentDistance=[](Vec3 p,Vec3 q,Vec3 r,Vec3 s){
        const auto u=Subtract(q,p),v=Subtract(s,r),w=Subtract(p,r);
        const float a=Dot(u,u),b=Dot(u,v),c=Dot(v,v),d=Dot(u,w),e=Dot(v,w);
        float x=0,y=0;const float denominator=a*c-b*b;
        if(a>1e-12f){if(c>1e-12f){if(denominator>a*c*1e-6f)x=std::clamp((b*e-c*d)/denominator,0.f,1.f);
                y=(b*x+e)/c;if(y<0){y=0;x=std::clamp(-d/a,0.f,1.f);}else if(y>1){y=1;x=std::clamp((b-d)/a,0.f,1.f);}}
            else x=std::clamp(-d/a,0.f,1.f);
        }else if(c>1e-12f)y=std::clamp(e/c,0.f,1.f);
        const auto delta=Subtract(Add(p,Scale(u,x)),Add(r,Scale(v,y)));return Dot(delta,delta);
    };
    // Solve the four fingers before the opposing thumb. In particular, never
    // send the index across the other three to reach the thumb's far edge.
    for(unsigned f:{1u,2u,3u,4u,0u}){auto* chain=next.data()+f*3;Vec3 p[3];
        for(unsigned j=0;j<3;++j)p[j]=NativeRigMath::Inverse(shape.basis,Subtract(chain[j].position,shape.position));
        if(Surface::PointBox(p[0],half)<pad*pad*.98f)continue;
        const float a=NativeArmMath::Length(Subtract(chain[1].position,chain[0].position)),b=NativeArmMath::Length(Subtract(chain[2].position,chain[1].position));
        if(a<.005f*units||b<.005f*units||a>.10f*units||b>.10f*units)continue;
        float best=1e30f;Vec3 bestP[3]{};
        const auto consider=[&](Vec3 middle,Vec3 end,float preference){
            if(Surface::SegmentBox(p[0],middle,half)<pad*pad*.98f||Surface::SegmentBox(middle,end,half)<pad*pad*.98f)return;
            const auto elbow=Add(shape.position,NativeRigMath::Transform(shape.basis,middle));
            const auto tip=Add(shape.position,NativeRigMath::Transform(shape.basis,end));
            Vec3 candidate[4]={chain[0].position,elbow,tip,Add(tip,Scale(shape.basis.forward,fingerForward*b*.65f))};
            // The bases share natural webbing. Beyond the first quarter of
            // the proximal segment the skin capsules must remain separate.
            candidate[0]=Add(candidate[0],Scale(Subtract(candidate[1],candidate[0]),.25f));
            for(unsigned other=0;other<5;++other)if(fitted[other]){const auto* previous=next.data()+other*3;
                const float distal=NativeArmMath::Length(Subtract(previous[2].position,previous[1].position))*.65f;
                Vec3 occupied[4]={previous[0].position,previous[1].position,previous[2].position,Add(previous[2].position,Scale(previous[2].basis.right,distal))};
                occupied[0]=Add(occupied[0],Scale(Subtract(occupied[1],occupied[0]),.25f));
                for(unsigned first=0;first<3;++first)for(unsigned second=0;second<3;++second)
                    if(segmentDistance(candidate[first],candidate[first+1],occupied[second],occupied[second+1])<pad*pad*4.f)return;
            }
            const auto e1=Subtract(elbow,chain[1].position),e2=Subtract(tip,chain[2].position);
            const float score=Dot(e1,e1)+.7f*Dot(e2,e2)+preference;
            if(score>=best)return;
            best=score;bestP[0]=chain[0].position;bestP[1]=elbow;bestP[2]=tip;
        };
        // Height rows stay distinct instead of sending all fingertips to the
        // roof centre. The small common vertical compression forms a loose
        // pinch while preserving unequal finger lengths and axial placement.
        const float travels[2][4]={{0.f,.20f,.35f,.50f},{.55f,.68f,.80f,.90f}};
        for(float travel:travels[f?1:0])
            for(float bendWeight:{0.f,.4f,.8f}){
                const Vec3 end{(f?nearSide:-nearSide)*(half.x+pad),f?p[0].y*.80f:half.y+pad,
                    std::clamp(p[0].z+fingerForward*(a+b)*travel,-half.z,half.z)};
                const auto worldEnd=Add(shape.position,NativeRigMath::Transform(shape.basis,end));NativeArmMath::Joints solved;bool clamped=false;
                const auto pole=f?Add(Scale(shape.basis.right,nearSide),Scale(shape.basis.up,bendWeight)):
                    Add(shape.basis.up,Scale(shape.basis.right,nearSide*bendWeight));
                if(!NativeArmMath::Solve({chain[0].position,chain[1].position,chain[2].position},worldEnd,pole,solved,&clamped)||clamped)continue;
                consider(NativeRigMath::Inverse(shape.basis,Subtract(solved.elbow,shape.position)),end,
                    (travel-(f?.8f:.2f))*(travel-(f?.8f:.2f))*(a+b)*(a+b)*.1f);
            }
        if(best<1e29f&&Surface::RotateChain(chain,bestP,Scale(shape.basis.forward,fingerForward))){fitted[f]=true;++fittedCount;}
    }
    if(fittedCount<3)return false;
    for(unsigned f=0;f<5;++f)if(fitted[f])for(unsigned j=0;j<3;++j)bones[chains.index[f][j]]=next[f*3+j];
    return true;
}
// Adapt the native closed pose to the actual held box, rather than forcing
// a pistol trigger pose through a magazine or slide. Each two-link solve
// retains both lengths, every MCP root, and the wrist. Candidate segments
// must clear the part by the finger's estimated skin radius. Longitudinal
// joint offsets are retained, so fingers occupy their own rows on the part.
inline bool Fit(Bone* bones,unsigned count,const Chains& chains,const CameraPose& shape,Vec3 half,float units){
    if(!bones||count>NativeRigMath::MaximumBones||chains.wrist>=count||!ValidatePose(shape,.05f)||!Finite(half)||
       !std::isfinite(units)||units<1||units>1000||half.x<=0||half.y<=0||half.z<=0||half.x>.10f*units||half.y>.10f*units||half.z>.4f*units)return false;
    std::array<Bone,15> next;bool fitted[5]{};unsigned fittedCount=0;
    for(unsigned f=0;f<5;++f)for(unsigned j=0;j<3;++j){const auto at=chains.index[f][j];if(!at||at>=count||!ValidatePose({bones[at].basis,bones[at].position},.05f))return false;
        for(unsigned previous=0;previous<f*3+j;++previous)if(chains.index[previous/3][previous%3]==at)return false;
        next[f*3+j]=bones[at];}
    const float spacing=NativeArmMath::Length(Subtract(next[3].position,next[12].position))/3.f;
    const float pad=std::clamp(spacing*.32f,.0045f*units,.008f*units);
    static const auto directions=[](){std::array<Vec3,48> v{};for(unsigned i=0;i<v.size();++i){const float a=float(i)*6.28318530718f/float(v.size());v[i]={std::cos(a),std::sin(a),0};}return v;}();
    std::array<Vec3,48> boundary{};for(unsigned i=0;i<directions.size();++i)boundary[i]=Surface::Boundary(directions[i],half,pad);
    for(unsigned f=0;f<5;++f){auto* chain=next.data()+f*3;Vec3 p[3];
        for(unsigned j=0;j<3;++j)p[j]=NativeRigMath::Inverse(shape.basis,Subtract(chain[j].position,shape.position));
        // A finite slide/magazine cannot capture fingers outside its ends.
        if(std::fabs(p[2].z)>half.z+pad||Surface::PointBox(p[0],half)<pad*pad*.98f)continue;
        const auto oldA=Subtract(p[1],p[0]),oldB=Subtract(p[2],p[1]);
        const float a=std::sqrt(oldA.x*oldA.x+oldA.y*oldA.y),b=std::sqrt(oldB.x*oldB.x+oldB.y*oldB.y);
        if(a<.004f*units||b<.004f*units||a>.10f*units||b>.10f*units)continue;
        float best=1e30f;Vec3 bestP[3]{},bestDistal{};
        for(auto end:boundary){end.z=p[2].z;const auto delta=Subtract(end,p[0]);const float length=std::sqrt(delta.x*delta.x+delta.y*delta.y);
            if(length<=std::fabs(a-b)+.0001f*units||length>=a+b-.0001f*units)continue;
            const Vec3 along{delta.x/length,delta.y/length,0},across{-along.y,along.x,0};
            const float axial=(a*a-b*b+length*length)/(2*length),radial=std::sqrt(std::max(a*a-axial*axial,0.f));
            for(float sign:{-1.f,1.f}){auto middle=Add(p[0],Add(Scale(along,axial),Scale(across,sign*radial)));middle.z=p[1].z;
                const auto first=Subtract(middle,p[0]),second=Subtract(end,middle);
                if(f&&Dot(first,second)>.95f*NativeArmMath::Length(first)*NativeArmMath::Length(second))continue;
                if(Surface::SegmentBox(p[0],middle,half)<pad*pad*.98f||Surface::SegmentBox(middle,end,half)<pad*pad*.98f)continue;
                const auto errorA=Subtract(middle,p[1]),errorB=Subtract(end,p[2]);
                // Prefer the native curl side, while bringing distal pads to
                // the surface even when the native index was on a trigger.
                const float score=Dot(errorA,errorA)+.7f*Dot(errorB,errorB);
                if(score>=best)continue;
                const Vec3 closest{std::clamp(end.x,-half.x,half.x),std::clamp(end.y,-half.y,half.y),end.z};Vec3 normal;
                if(!NativeArmMath::Unit(Subtract(end,closest),normal))continue;
                Vec3 tangent{-normal.y,normal.x,0};if(Dot(tangent,second)<0)tangent=Scale(tangent,-1.f);
                best=score;bestP[0]=chain[0].position;bestP[1]=Add(shape.position,NativeRigMath::Transform(shape.basis,middle));bestP[2]=Add(shape.position,NativeRigMath::Transform(shape.basis,end));
                bestDistal=NativeRigMath::Transform(shape.basis,tangent);
            }
        }
        if(best<1e29f&&Surface::RotateChain(chain,bestP,bestDistal)){fitted[f]=true;++fittedCount;}
    }
    if(fittedCount<3)return false;
    for(unsigned f=0;f<5;++f)if(!fitted[f]){auto* chain=next.data()+f*3;Vec3 p[3];
        for(unsigned j=0;j<3;++j){chain[j]=bones[chains.index[f][j]];p[j]=NativeRigMath::Inverse(shape.basis,Subtract(chain[j].position,shape.position));}
        const bool beyondPositive=p[0].z>half.z+pad&&p[1].z>half.z+pad&&p[2].z>half.z+pad;
        const bool beyondNegative=p[0].z<-half.z-pad&&p[1].z<-half.z-pad&&p[2].z<-half.z-pad;
        if(beyondPositive||beyondNegative||
           (Surface::SegmentBox(p[0],p[1],half)>=pad*pad*.98f&&Surface::SegmentBox(p[1],p[2],half)>=pad*pad*.98f))continue;
        // An unreachable native thumb must not be left inside the part.
        // Let that finger rest open on the outside; the remaining fingers
        // keep their surface-constrained wrap. Roots and lengths still stay.
        const Vec3 closest{std::clamp(p[0].x,-half.x,half.x),std::clamp(p[0].y,-half.y,half.y),std::clamp(p[0].z,-half.z,half.z)};
        const auto away=Subtract(p[0],closest);Vec3 normal;
        if(Dot(away,away)<pad*pad*.98f||!NativeArmMath::Unit(away,normal))continue;
        const auto outward=NativeRigMath::Transform(shape.basis,normal);
        Vec3 safe[3]={chain[0].position};for(unsigned j=1;j<3;++j)
            safe[j]=Add(safe[j-1],Scale(outward,NativeArmMath::Length(Subtract(chain[j].position,chain[j-1].position))));
        if(Surface::RotateChain(chain,safe,outward))fitted[f]=true;
    }
    for(unsigned f=0;f<5;++f)if(fitted[f])for(unsigned j=0;j<3;++j)bones[chains.index[f][j]]=next[f*3+j];return true;
}

// Grip transversely across the four knuckles. Use the solved anatomical
// wrist axes for each side, retaining the live thumb and phalanx lengths.
// A missing or malformed joint leaves the entire pose untouched.
inline bool Handle(Bone* bones,unsigned count,const Chains& chains,float units){
    if(!bones||count>NativeRigMath::MaximumBones||chains.wrist>=count||!std::isfinite(units)||units<1||units>1000)return false;
    const auto& wrist=bones[chains.wrist];
    if(!ValidatePose({wrist.basis,wrist.position},.05f))return false;
    std::array<Bone,12> next;
    for(unsigned f=1;f<5;++f){
        auto* chain=next.data()+(f-1)*3;
        for(unsigned j=0;j<3;++j){
            const auto at=chains.index[f][j];
            if(!at||at==chains.wrist||at>=count||!ValidatePose({bones[at].basis,bones[at].position},.05f))return false;
            for(unsigned k=0;k<f*3+j;++k)if(at==chains.index[k/3][k%3])return false;
            chain[j]=bones[at];
        }
        const auto arc=[&](float x,float z){return Add(Scale(wrist.basis.right,x),Scale(wrist.basis.forward,z));};
        const auto a=NativeArmMath::Length(Subtract(chain[1].position,chain[0].position));
        const auto b=NativeArmMath::Length(Subtract(chain[2].position,chain[1].position));
        if(a<.005f*units||b<.005f*units||a>.10f*units||b>.10f*units)return false;
        const auto pip=Add(chain[0].position,Scale(arc(.8f,.6f),a));
        const Vec3 points[]={chain[0].position,pip,Add(pip,Scale(arc(-.6f,.8f),b))};
        if(!Surface::RotateChain(chain,points,arc(-.96f,-.28f)))return false;
    }
    for(unsigned f=1;f<5;++f)for(unsigned j=0;j<3;++j)bones[chains.index[f][j]]=next[(f-1)*3+j];
    return true;
}

inline bool EmptyGrip(Bone* pose,const CameraPose* bind,unsigned count,const Chains& chains,
                      float units,float grip,float trigger){
    if(!std::isfinite(grip)||!std::isfinite(trigger)||grip<0||grip>1||trigger<0||trigger>1)return false;
    if(!Relax(pose,bind,count,chains,0,0))return false;
    if((grip>.10f||trigger>.10f)&&Handle(pose,count,chains,units))
        return Relax(pose,bind,count,chains,grip,trigger);
    return true;
}

// Fit once per grasp. Re-running the discrete box solver as the guide turns
// can alternate between candidates on opposite sides of a magazine corner.
struct MagazineGrasp {
    std::array<CameraPose,15> local{};
    bool valid=false;
    float weight=0;
    std::uint32_t tick=0;
    bool Capture(const Bone* bones,const Chains& chains){
        const auto& wrist=bones[chains.wrist];const CameraPose frame{wrist.basis,wrist.position};
        for(unsigned f=0;f<5;++f)for(unsigned j=0;j<3;++j){
            const auto& bone=bones[chains.index[f][j]];
            local[f*3+j]=NativeRigMath::ToModel(frame,{bone.basis,bone.position});
            if(!ValidatePose(local[f*3+j],.05f))return false;
        }
        valid=true;return true;
    }
    bool Apply(Bone* bones,const Chains& chains,bool held,std::uint32_t now){
        if(!valid)return false;
        const float elapsed=tick?float(now-tick):12.f;tick=now;
        weight=std::clamp(weight+elapsed*(held?1.f/65.f:-1.f/90.f),0.f,1.f);
        if(!held&&weight==0){*this={};return false;}
        const auto& wrist=bones[chains.wrist];const CameraPose frame{wrist.basis,wrist.position};
        std::array<Bone,15> out;
        for(unsigned f=0;f<5;++f){
            auto position=bones[chains.index[f][0]].position;
            for(unsigned j=0;j<3;++j){
                const auto& current=bones[chains.index[f][j]];
                const auto& target=local[f*3+j];
                CameraPose result;
                if(!NativeWeaponKL2Math::BlendGrip({current.basis,position},
                    NativeRigMath::ToWorld(frame,{target.basis,{}}),weight,result))return false;
                out[f*3+j]={result.basis,position};
                if(j==2)continue;
                const auto from=Subtract(bones[chains.index[f][j+1]].position,current.position);
                const auto toward=NativeRigMath::Transform(frame.basis,Subtract(local[f*3+j+1].position,target.position));
                Quat swing,partial;
                if(!NativeRigMath::Align(from,toward,swing)||
                   !NormalizeQuaternion({swing.x*weight,swing.y*weight,swing.z*weight,1.f+(swing.w-1.f)*weight},partial))return false;
                position=Add(position,Rotate(partial,from));
            }
        }
        for(unsigned f=0;f<5;++f)for(unsigned j=0;j<3;++j)bones[chains.index[f][j]]=out[f*3+j];
        return true;
    }
};
}
