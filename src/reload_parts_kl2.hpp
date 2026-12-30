#pragma once
#include "native_weapon_kl2_ownership.hpp"
#include "native_camera_math.hpp"
#include <cmath>
#include <algorithm>
#include <cstring>

// Read-only contracts from native1195D0 (rigid bone index) and170B50
// (redirected bone definitions). No native cache/bone/asset pointer is changed.
namespace ReloadPartsKL2 {
namespace O=NativeWeaponKL2Ownership;
enum class Kind {None,Magazine,Slide,Frame,Cylinder,Cartridge};
struct Part {Kind kind=Kind::None;unsigned bone=0;NativeCameraMath::Vec3 centre{},half{};bool contactValid=false;NativeCameraMath::CameraPose bindPose{};bool bindValid=false;};
enum class Stage : unsigned {Entry,Primitive,Resource,Redirect,Count,Definitions,Name,Kind,Ready};
struct Trace {
    Stage stage=Stage::Entry;
    std::uint32_t entryVt=0,mesh=0,primitiveId=0,primitive=0,bone=0,resourceId=0,resource=0;
    std::uint32_t redirectId=0,redirect=0,descriptorId=0,descriptor=0,count=0,namesId=0,names=0,bindId=0,bind=0;
    std::uint16_t type=0;std::uint8_t flags=0;char name[36]{};
};
inline const char* StageName(Stage stage){constexpr const char* names[]={"entry","primitive","resource","redirect","count","definitions","name","kind","ready"};const auto index=unsigned(stage);return index<sizeof(names)/sizeof(names[0])?names[index]:"unknown";}
template<class Read> bool Handle(std::uintptr_t image,std::uint32_t id,Read read,std::uint32_t& out){
    if(id&0x80000000u){out=id&0x7fffffffu;return O::Address(out,4);}
    return id&&id<0x100000&&O::Read(image+0xAAC7B0+std::uintptr_t(id)*4,out,read)&&O::Address(out,4);
}
inline bool Name(const char* name,const char* wanted){for(unsigned i=0;i<36;++i){char a=name[i],b=wanted[i];if(a>='A'&&a<='Z')a+=32;
    if(a!=b)return false;if(!a)return true;}return false;}
inline bool PartName(const char* name,const char* wanted){const auto n=std::strlen(wanted);return !std::strncmp(name,wanted,n)&&(!name[n]||name[n]=='_'||(name[n]>='0'&&name[n]<='9'));}
inline Kind Classify(const char* name){
    if(PartName(name,"w_bone_clip"))return Kind::Magazine;
    if(PartName(name,"w_bone_slide")||Name(name,"w_bone_silde"))return Kind::Slide;
    if(PartName(name,"w_bone_frame"))return Kind::Frame;
    // Revolvers have a dedicated attached-cylinder/round-cluster loader.
    // Keep these distinct from a detachable magazine in every render pass.
    if(PartName(name,"w_bone_cylinder"))return Kind::Cylinder;
    if(PartName(name,"w_bone_bullet")||PartName(name,"w_bone_bullets"))return Kind::Cartridge;
    return Kind::None;
}
// Some SMGs export a named, positioned slide node with zero bounds.
// It supplies a grip point only. Never translate its parent frame mesh.
template<class Read> bool SlideAnchor(const Trace& trace,Read read,NativeCameraMath::CameraPose& output){
    if(trace.stage!=Stage::Ready||!trace.names||!trace.bind||!trace.count||trace.count>128)return false;
    for(unsigned i=0;i<trace.count;++i){
        if(i==trace.bone)continue;
        const auto definition=std::uintptr_t(trace.names)+i*64;
        char name[36]{};
        if(!O::Address(definition+28,sizeof name)||!read(definition+28,name,sizeof name)||
           !std::memchr(name,0,sizeof name)||Classify(name)!=Kind::Slide)continue;
        NativeCameraMath::Vec3 half;
        NativeCameraMath::CameraPose pose;
        if(!O::Read(definition+16,half,read)||half.x!=0||half.y!=0||half.z!=0||
           !O::Read(std::uintptr_t(trace.bind)+i*sizeof(pose),pose,read)||!NativeCameraMath::ValidatePose(pose,.05f))continue;
        if(NativeCameraMath::Dot(pose.position,pose.position)<1.e-6f)continue;
        output=pose;return true;
    }
    return false;
}
template<class Read> bool Inspect(std::uintptr_t image,std::uintptr_t entry,std::uintptr_t extra,std::uintptr_t root,Read read,Part& output,Trace* diagnostic=nullptr){
    Trace local;auto& trace=diagnostic?*diagnostic:local;trace={};
    if(!O::Read(entry,trace.entryVt,read)||trace.entryVt!=image+0x79A00C||!O::Read(extra+4,trace.mesh,read))return false;
    trace.stage=Stage::Primitive;
    if(!O::Read(trace.mesh+0x14,trace.primitiveId,read)||!Handle(image,trace.primitiveId,read,trace.primitive)||
       !O::Read(trace.primitive+0x3C,trace.bone,read)||trace.bone>=128)return false;
    trace.stage=Stage::Resource;
    if(!O::Read(root+0x68,trace.resourceId,read)||!Handle(image,trace.resourceId,read,trace.resource)||!O::Read(trace.resource+2,trace.type,read))return false;
    trace.stage=Stage::Redirect;
    if(trace.type==7){
        if(!O::Read(trace.resource+0xC,trace.flags,read)||!(trace.flags&1)||!O::Read(trace.resource+0x10,trace.redirectId,read)||!Handle(image,trace.redirectId,read,trace.redirect)||
           !O::Read(trace.redirect+4,trace.descriptorId,read)||!Handle(image,trace.descriptorId,read,trace.descriptor)||!O::Read(trace.descriptor,trace.count,read)||!O::Read(trace.descriptor+4,trace.namesId,read))return false;
    }else if(trace.type==1){
        // The weapon resources are direct type1, unlike the type7 player rig.
        // Native C E F B0 and 363A10 use +7C and +90 for this exact fallback.
        if(!O::Read(trace.resource+0x7C,trace.count,read)||!O::Read(trace.resource+0x90,trace.namesId,read))return false;
    }else return false;
    trace.stage=Stage::Count;
    if(!trace.count||trace.count>128||trace.bone>=trace.count)return false;
    trace.stage=Stage::Definitions;if(!Handle(image,trace.namesId,read,trace.names))return false;
    trace.stage=Stage::Name;const auto definition=trace.names+trace.bone*64;
    if(!O::Address(definition+0x1C,sizeof(trace.name))||!read(definition+0x1C,trace.name,sizeof(trace.name))||!std::memchr(trace.name,0,sizeof(trace.name)))return false;
    trace.stage=Stage::Kind;Part out;out.bone=trace.bone;
    out.kind=Classify(trace.name);
    if(out.kind==Kind::None)return false;
    out.contactValid=O::Read(definition,out.centre,read)&&O::Read(definition+0x10,out.half,read)&&NativeCameraMath::Finite(out.centre)&&NativeCameraMath::Finite(out.half)&&
       std::fabs(out.centre.x)<=1000&&std::fabs(out.centre.y)<=1000&&std::fabs(out.centre.z)<=1000;
    out.half={std::min(1000.f,std::fabs(out.half.x)),std::min(1000.f,std::fabs(out.half.y)),std::min(1000.f,std::fabs(out.half.z))};
    // Bounds are bone-local, whereas1195D0's WORLD comes from the skin
    // deformation palette (entry+258 + (bone+3)*48 == cache+90+bone*48).
    // Recover the actual bone frame with that bone's cumulative bind pose.
    // Native224890 returns descriptor+8, or direct-resource+88, for this
    // 48-byte matrix array; it is not the local quaternion/position array.
    const auto bindField=trace.type==7?trace.descriptor+8:trace.resource+0x88;
    out.bindValid=O::Read(bindField,trace.bindId,read)&&Handle(image,trace.bindId,read,trace.bind)&&
        O::Read(trace.bind+trace.bone*sizeof(NativeCameraMath::CameraPose),out.bindPose,read)&&NativeCameraMath::ValidatePose(out.bindPose,.05f)&&
        std::fabs(out.bindPose.position.x)<=5000&&std::fabs(out.bindPose.position.y)<=5000&&std::fabs(out.bindPose.position.z)<=5000;
    trace.stage=Stage::Ready;output=out;return true;
}
}
