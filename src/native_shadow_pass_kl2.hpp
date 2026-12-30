#pragma once
#include <cstddef>
#include <cstdint>

namespace NativeShadowPassKL2 {
constexpr std::uintptr_t InstanceVtable=0x797A84,LayerVtable=0x797D30,DrawWrapper=0x1D63D0;
struct Subclass {std::uintptr_t vtable,select,draw;};
constexpr Subclass Subclasses[]={
    {0x798264,0x3EAB90,0xC6C0},{0x7982CC,0x1EDBD0,0x456A60},{0x798334,0x3EB720,0x456A60},
    {0x797DFC,0x4A8960,0x456A60},{0x797E8C,0x4A8960,0x456A60},{0x797F2C,0x4A8960,0x456A60}};
enum class Reason {None,Address,Instance,Subclass,Dispatch,NotCaster,Layer,Read,Changed};
struct Selection {
    bool valid=false;
    Reason reason=Reason::Address;
    std::uintptr_t state=0,instance=0,subclass=0,layer=0;
    unsigned technique=0;
};
inline bool Address(std::uintptr_t at,std::size_t size){return at>=0x10000&&size<=UINT32_MAX&&at<=UINT32_MAX-size;}
template<class Read> Selection Inspect(std::uintptr_t image,std::uintptr_t instance,std::uintptr_t state,Read read){
    Selection out;out.state=state;out.instance=instance;
    if(!Address(instance,12)||!Address(state,0x18))return out;
    const auto word=[&](std::uintptr_t at,std::uint32_t& value){return Address(at,4)&&read(at,&value,4);};
    std::uint32_t vt=0,subclass=0,subclassVtable=0,select=0,draw=0,layer=0,layerVtable=0;
    if(!word(instance,vt)){out.reason=Reason::Read;return out;}
    if(vt!=image+InstanceVtable){out.reason=Reason::Instance;return out;}
    if(!word(instance+8,subclass)||!word(subclass,subclassVtable)){out.reason=Reason::Read;return out;}
    out.subclass=subclass;const Subclass* type=nullptr;
    for(const auto& candidate:Subclasses)if(subclassVtable==image+candidate.vtable){type=&candidate;break;}
    if(!type){out.reason=Reason::Subclass;return out;}
    if(!word(subclassVtable+8,select)||!word(subclassVtable+0x20,draw)){out.reason=Reason::Read;return out;}
    if(select!=image+type->select||draw!=image+type->draw){out.reason=Reason::Dispatch;return out;}
    unsigned char technique=0;
    if(!Address(subclass+0x82,1)||!read(subclass+0x82,&technique,1)){out.reason=Reason::Read;return out;}
    out.technique=technique;
    // These indices are named ShadowMap and ShadowDrop in the native parser.
    // ShadowAdd4, Lighting5, ShadowSub17, depth/prepass and normal eye draws
    // are deliberately not inferred to be caster passes.
    if(technique!=2&&technique!=3){out.reason=Reason::NotCaster;return out;}
    if(!word(subclass+0xC+technique*4,layer)||!word(layer,layerVtable)){out.reason=Reason::Read;return out;}
    out.layer=layer;
    if(layerVtable!=image+LayerVtable){out.reason=Reason::Layer;return out;}
    std::uint32_t currentSubclass=0,currentVtable=0,currentLayer=0;unsigned char currentTechnique=0;
    if(!word(instance+8,currentSubclass)||!word(subclass,currentVtable)||
       !read(subclass+0x82,&currentTechnique,1)||!word(subclass+0xC+technique*4,currentLayer)){
        out.reason=Reason::Read;return out;}
    if(currentSubclass!=subclass||currentVtable!=subclassVtable||currentTechnique!=technique||currentLayer!=layer){
        out.reason=Reason::Changed;return out;}
    out.valid=true;out.reason=Reason::None;return out;
}
struct Context {Selection selection;std::uint64_t generation=0;};
class Scope {
    Context& current;Context previous;
public:
    Scope(Context& context,const Selection& selection,std::uint64_t generation):current(context),previous(context){current={selection,generation};}
    ~Scope(){current=previous;}
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
};
inline bool Caster(const Context& context,std::uintptr_t state,std::uint64_t generation){
    return context.selection.valid&&state&&context.selection.state==state&&generation&&context.generation==generation&&
        (context.selection.technique==2||context.selection.technique==3);
}
}
