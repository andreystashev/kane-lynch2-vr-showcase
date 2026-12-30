#pragma once
#include "native_weapon_kl2_ownership.hpp"

namespace NativeThrowableKL2Ownership {
namespace W=NativeWeaponKL2Ownership;
namespace Layout=Kl2NativeStartLayout;
constexpr auto ComponentVtable=Layout::Standard.throwable.componentType,ThrowActionVtable=Layout::Standard.throwable.actionType;
template<class Read> bool Sites(const Read& read,std::uint32_t image,const Layout::Throwable& p){
    using Layout::Bytes;using Layout::DirectCall;using Layout::Pointer;
    constexpr unsigned char launch[]={0x55,0x8b,0xec,0x83,0xe4,0xf0,0x83,0xec,0x58,0x56,0x8b,0xf1};
    constexpr unsigned char pickup[]={0x89,0xbe,0x48,0x2d,0,0,0x8b,0x47,0x64};
    constexpr unsigned char carry[]={0x83,0xec,0x70,0x8b,0x54,0x24,0x74,0x55,0x56,0x8b,0xf1};
    constexpr unsigned char phaseSet[]={0xc6,0x46,0x30,1},phaseCheck[]={0x80,0x7e,0x30,0},phaseClear[]={0xc6,0x46,0x30,0};
    constexpr unsigned char physics[]={0x8b,0x54,0x24,4,0x56,0x8b,0xf1,0x8b,0x86,0xa0,0,0,0,0x8b,0x40,0x38};
    constexpr unsigned char initialPose[]={0x8d,0x8c},releasePose[]={0x8d,0x8c,0x24};
    constexpr unsigned char scalePosition[]={0x51,0x8b,0x44,0x24,8,0xd9,0x40,4,0xdd,5};
    constexpr unsigned char scaleFactor[]={0,0,0,0x40,0xe1,0x7a,0x84,0x3f};
    return Bytes(read,p.launch,launch)&&DirectCall(read,p.launchCall,p.launch)&&Bytes(read,p.launchCall+5,phaseClear)&&
        Bytes(read,p.pickup,pickup)&&Bytes(read,p.carry,carry)&&DirectCall(read,p.carryCall,p.carry)&&
        Bytes(read,p.phaseSet,phaseSet)&&DirectCall(read,p.windupCall,p.carry)&&Bytes(read,p.windupCall+5,phaseCheck)&&
        DirectCall(read,p.releaseCall,p.carry)&&Bytes(read,p.physics,physics)&&
        DirectCall(read,p.initialPoseCall,p.physics)&&Bytes(read,p.initialPoseCall+5,initialPose)&&
        DirectCall(read,p.releasePoseCall,p.physics)&&Bytes(read,p.releasePoseCall+5,releasePose)&&
        Bytes(read,p.scalePosition,scalePosition)&&Pointer(read,p.scalePosition+sizeof(scalePosition),image,p.scaleFactor)&&
        Bytes(read,p.scaleFactor,scaleFactor);
}
struct Snapshot {std::uintptr_t player=0,item=0,root=0,component=0,setPosition=0,action=0,manager=0;bool held=false;};
template<class Reader> bool Capture(std::uintptr_t image,std::uintptr_t expected,Reader read,Snapshot& out,bool allowThrow=false,
                                     const Layout::Layout& layout=Layout::Standard,std::uint32_t independent=0){
    const auto& profile=layout.throwable;
    Snapshot s;std::uint32_t item=0,component=0,root=0,owner=0,vt=0,setter=0,attached=0;
    if(!W::CurrentPlayer(image,read,s.player,layout.player)||s.player!=expected||!W::Read(s.player+0x2D48,item,read))return false;
    // VR uses the actual component owner on each item. Never mix a
    // scripted carry or a native throw action into the independent pair.
    if(independent){
        if(item||allowThrow||&layout!=&Layout::Standard)return false;
        item=independent;
    }else if(item)s.held=true;
    if(allowThrow){
        std::uint32_t manager=0,action=0;
        if(!W::Read(s.player+0x19C,manager,read)||!manager||!W::Read(manager+4,action,read)||!action||
           !W::Read(action,vt,read)||vt!=image+profile.actionType||!W::Read(action+8,owner,read)||owner!=s.player||
           !W::Read(action+0x14,owner,read)||!owner||(item&&item!=owner))return false;
        item=owner;
        s.manager=manager;s.action=action;
    }else if(!item)return false;
    if(!W::Read(item,vt,read)||vt<image+0x710000||vt>=image+profile.readOnlyEnd||
       !W::Read(std::uintptr_t(vt)+0x90,setter,read)||setter<image+0x1000||setter>=image+0x710000)return false;
    const auto itemVtable=vt;
    if(!W::Read(item+4,root,read)||!root||!W::Read(root+0x60,owner,read)||owner!=item||
       !W::Read(item+0x64,component,read)||!component||!W::Read(component,vt,read)||vt!=image+profile.componentType||
       !W::Read(component+0x24,owner,read)||owner!=item||!W::Read(component+0x9C,attached,read)||
       (s.action?(attached&&attached!=s.player):attached!=s.player))return false;
    s.item=item;s.root=root;s.component=component;s.setPosition=setter;
    std::uintptr_t current=0;std::uint32_t after=0;
    if(!W::CurrentPlayer(image,read,current,layout.player)||current!=s.player||
       !W::Read(s.player+0x2D48,after,read)||after!=(s.held?s.item:0)||
       !W::Read(item,after,read)||after!=itemVtable||!W::Read(itemVtable+0x90,after,read)||after!=setter||
       !W::Read(item+4,after,read)||after!=root||!W::Read(root+0x60,after,read)||after!=item||
       !W::Read(item+0x64,after,read)||after!=component||!W::Read(component,after,read)||after!=image+profile.componentType||
       !W::Read(component+0x24,after,read)||after!=item||!W::Read(component+0x9C,after,read)||after!=attached)return false;
    if(s.action&&(!W::Read(s.player+0x19C,after,read)||after!=s.manager||
       !W::Read(s.manager+4,after,read)||after!=s.action||!W::Read(s.action,after,read)||after!=image+profile.actionType||
       !W::Read(s.action+8,after,read)||after!=s.player||!W::Read(s.action+0x14,after,read)||after!=item))return false;
    out=s;return true;
}
// Direct local carry and drop helpers from the standard GOG build. These
// calls are below the animation actions, and run on the inventory tick only.
template<class Read> bool DirectSites(const Read& read){
    using Layout::Bytes;using Layout::DirectCall;
    constexpr unsigned char attach[]={0x56,0x57,0x8b,0x7c,0x24,0x0c,0x8b,0xf1,0x85,0xff};
    constexpr unsigned char offered[]={0x8b,0x8e,0x50,0x2d,0,0};
    constexpr unsigned char owner[]={0x89,0xbe,0x9c,0,0,0};
    constexpr unsigned char drop[]={0x83,0xec,0x28,0x53,0x56,0x57,0x8b,0x7c,0x24,0x38};
    constexpr unsigned char clear[]={0xc7,0x86,0x48,0x2d,0,0,0,0,0,0};
    constexpr unsigned char speed[]={0x8b,0x44,0x24,4,0xd9,0,0xd9,0x99,0xe0,0,0,0};
    return Bytes(read,0x15091e,offered)&&Bytes(read,0x7140,attach)&&DirectCall(read,0xe5792,0x7140)&&
        DirectCall(read,0x7191,0x2437e0)&&Bytes(read,0x2438d9,owner)&&Bytes(read,0xb0140,drop)&&
        DirectCall(read,0xb02bd,0x161a10)&&Bytes(read,0xb02d3,clear)&&DirectCall(read,0xb02e7,0x1e7c60)&&
        DirectCall(read,0x14e23c,0x5fe840)&&Bytes(read,0x6068c0,speed);
}
template<class Reader> bool Loose(std::uintptr_t image,std::uintptr_t actor,std::uint32_t item,Reader read,Snapshot& out){
    std::uintptr_t local=0;
    std::uint32_t root=0,part=0,owner=0,vt=0,flags=0,carry=0,setter=0;
    if(!item||!W::CurrentPlayer(image,read,local)||local!=actor||
       !W::Read(actor+0x2d48,carry,read)||carry||
       !W::Read(item,vt,read)||vt<image+0x710000||vt>=image+Layout::Standard.throwable.readOnlyEnd||
       !W::Read(vt+0x90,setter,read)||setter<image+0x1000||setter>=image+0x710000||
       !W::Read(item+4,root,read)||!root||!W::Read(root+0x60,owner,read)||owner!=item||
       !W::Read(root+0x3c,flags,read)||(flags&0x400)||
       !W::Read(item+0x64,part,read)||!part||!W::Read(part,vt,read)||vt!=image+ComponentVtable||
       !W::Read(part+0x24,owner,read)||owner!=item||!W::Read(part+0x9c,owner,read)||owner)return false;
    out={actor,item,root,part,setter};
    return true;
}
template<class Reader> bool Offered(std::uintptr_t image,std::uintptr_t actor,Reader read,Snapshot& out){
    std::uint32_t item=0,action=0,family=0;
    return actor&&W::Read(actor+0xcfc,action,read)&&action==17&&W::Read(actor+0xd04,family,read)&&family==3&&
        W::Read(actor+0x2d50,item,read)&&Loose(image,actor,item,read,out);
}
// Same list and cooldown as the game's pickup search at 14E823.
// Only live, visible, unowned explosive components qualify. The stock
// camera prompt may point at a different item from either controller.
template<class Reader,class Visit> bool Nearby(std::uintptr_t image,std::uintptr_t player,Reader read,Visit visit){
    std::uint32_t app=0,world=0,group=0,count=0,clock=0,links[512]{};
    if(!W::Read(image+0x9d2640,app,read)||!app||!W::Read(app+0xac,world,read)||!world||
       !W::Read(world+0x52cc,group,read)||!group||!W::Read(group+0x11068,count,read)||!count||count>512||
       !W::Read(app+0x48,clock,read)||!read(group+0x1106c,links,count*sizeof(*links)))return false;
    for(unsigned i=0;i<count;++i){
        std::uint32_t item=0,part=0,vt=0,until=0;
        if(!links[i]||!W::Read(links[i]+0x10,item,read)||!item||
           !W::Read(item+0x64,part,read)||!part||!W::Read(part,vt,read)||vt!=image+ComponentVtable||
           !W::Read(part+0xfc,until,read)||static_cast<std::int32_t>(clock-until)<=0)continue;
        Snapshot candidate;
        if(Loose(image,player,item,read,candidate)&&candidate.component==part)visit(candidate);
    }
    return true;
}
// Native ThrowObject update sets action+30 while carrying, then clears it
// immediately after the unique physics Launch call. Never reattach afterwards.
template<class Reader> bool PreRelease(const Snapshot& s,Reader read){
    std::uint8_t phase=0;return s.action&&W::Read(s.action+0x30,phase,read)&&phase==1;
}
template<class Reader> bool Child(std::uintptr_t geometry,const Snapshot& s,Reader read){
    std::uintptr_t seen[8]{};
    for(unsigned i=0;geometry&&i<8;++i){
        if(geometry==s.root){std::uint32_t owner=0;return W::Read(geometry+0x60,owner,read)&&owner==s.item;}
        for(unsigned j=0;j<i;++j)if(seen[j]==geometry)return false;
        seen[i]=geometry;std::uint32_t parent=0;if(!W::Read(geometry+0x50,parent,read))return false;geometry=parent;
    }return false;
}
inline bool Same(const Snapshot& a,const Snapshot& b){return a.player==b.player&&a.item==b.item&&a.root==b.root&&a.component==b.component&&a.setPosition==b.setPosition;}
}
