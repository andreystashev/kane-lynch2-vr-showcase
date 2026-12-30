#pragma once
#include <windows.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include "native_camera_math.hpp"
#include "native_weapon_kl2_math.hpp"
#include "native_dual_kl2.hpp"
#include "native_dual_kl2_ownership.hpp"
#include "native_original_view.hpp"
#include "native_reload_kl2_profile.hpp"
#include "vr_inventory_kl2.hpp"
#include "weapon_hands/vr_weapon_draws_kl2.hpp"
#include "vr_action_guns_kl2.hpp"
#include "native_throwable_kl2_ownership.hpp"
#include "weapon_hands/hand_transfer.hpp"
#include "weapon_hands/physical_strike.hpp"

// Standard-layout KL2. The simulation owns all operations. Each physical gun
// keeps its own magazine. Loose reserve follows the active compatible gun. The engine
// indexes one item per model in its selector table. Rebind that row only when
// needed, through the engine's remove/add functions. Ammo stacking is explicit
// on a shoulder release and is independent of selector binding.
namespace VrInventoryWorldKL2 {
using NativeCameraMath::Vec3;
using NativeCameraMath::Basis;
namespace Detail {
namespace D=NativeDualKL2Ownership;
namespace W=NativeWeaponKL2Ownership;
namespace L=Kl2NativeStartLayout;
constexpr unsigned Capacity=0x228;
inline std::uintptr_t image=0;
inline bool ammoSetters=false,ammoLists=false;
template<class Reader> bool AmmoListSites(unsigned base,Reader read){
    constexpr unsigned char list[]={0x8b,0x0c,0xad},count[]={0x8b,0x2c,0xad};
    constexpr unsigned char selector[]={0x8b,0x54,0x24,0x14,0x8b,0x04,0x9a};
    return L::Bytes(read,0x2df9e9,list)&&L::Pointer(read,0x2df9ec,base,0x1148b18)&&
        L::Bytes(read,0x2df9f0,count)&&L::Pointer(read,0x2df9f3,base,0x1148a18)&&
        L::Bytes(read,0x2dfa0b,selector)&&L::DirectCall(read,0x2dfa19,0x15b1f0);
}
inline bool physicsHits=false,portableList=false;
// ZFFActor's HitByPhysicsObject handler obtains the movement controller
// and forwards momentum, point, normalized velocity and thrower. Use the
// same local call, without inventing a throwable or a projectile.
template<class Reader> bool ImpactSites(std::uint32_t base,Reader read){
    using L::Bytes;using L::Pointer;using L::DirectCall;
    constexpr unsigned char select[]={0x8b,0x81,0x7c,7,0,0,0x81,0xec,0x80,0,0,0};
    constexpr unsigned char impact[]={0x55,0x8b,0xec,0x83,0xec,0x7c,0x56,0x8b,0xf1};
    constexpr unsigned char args[]={0x8b,0x4d,0x14,0x53,0x57};
    constexpr unsigned char finish[]={0x8b,0x92,0x94,6,0,0,0xff,0xd2,0x5f,0x5b,0x5e,0x8b,0xe5,0x5d,0xc2,0x10,0};
    constexpr unsigned char local[]={0x83,0x79,0x54,1,0x0f,0x96,0xc0,0xc3};
    constexpr unsigned char actors[]={0x8b,0x99,0x9c,0x15,0,0};
    constexpr unsigned char find[]={0x55,0x8b,0xec,0x83,0xe4,0xf8,0x83,0xec,0xc,0x53,0x56,0x57,0x8b,0xf9,0x8b,0x57,0x38};
    constexpr unsigned char found[]={0x5f,0x5e,0x8b,0xc1,0x5b,0x8b,0xe5,0x5d,0xc2,0x10,0};
    constexpr auto npc=L::Standard.interaction.shieldVictim;
    return Bytes(read,0xcbbf0,actors)&&DirectCall(read,0xcbbfd,0x1891f0)&&
        Bytes(read,0x1891f0,find)&&Bytes(read,0x189356,found)&&Pointer(read,npc+0x164,base,0x2050a0)&&Pointer(read,npc+0x694,base,0x29f900)&&
        DirectCall(read,0x205330,0xeca40)&&Bytes(read,0xeca40,select)&&
        DirectCall(read,0x205337,0x372c60)&&Bytes(read,0x372c60,impact)&&Bytes(read,0x372d2a,args)&&
        Bytes(read,0x372e49,finish)&&Bytes(read,0x2db900,local);
}
struct Rounds {
    unsigned loaded=0,reserve=0;
};
inline constexpr unsigned AmmoKey=0xBEEBBEEBu,MaxReserve=1000000;
inline bool ReadBytes(std::uintptr_t at,void* value,std::size_t count){
    SIZE_T n=0;
    return W::Address(at,count)&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),value,count,&n)&&n==count;
}
template<class T> bool Read(std::uintptr_t at,T& value){return W::Read(at,value,ReadBytes);}
inline bool ReadRounds(std::uintptr_t item,Rounds& out){
    std::uint32_t words[2];
    if(!Read(item+0xdc,words))return false;
    out={words[0]^AmmoKey,words[1]^AmmoKey};
    return out.loaded<=10000&&out.reserve<=MaxReserve;
}
inline bool Same(Rounds a,Rounds b){return a.loaded==b.loaded&&a.reserve==b.reserve;}
#ifdef KL2_INVENTORY_WORLD_TEST
std::uintptr_t TestDispatch(std::uintptr_t rva);
template<class Fn> Fn Native(std::uintptr_t rva){return reinterpret_cast<Fn>(TestDispatch(rva));}
#else
template<class Fn> Fn Native(std::uintptr_t rva){return reinterpret_cast<Fn>(image+rva);}
#endif
inline void* Ptr(std::uintptr_t p){return reinterpret_cast<void*>(p);}
inline bool Local(std::uintptr_t player){
    std::uintptr_t current=0;
    return image&&NativeDualKL2::SimulationCallbackActive(player)&&W::CurrentPlayer(image,ReadBytes,current)&&current==player;
}
template<class Reader> bool Sites(std::uint32_t base,Reader read){
    using L::Bytes;using L::Pointer;using L::DirectCall;
    constexpr unsigned char owner[]={0x51,0x53,0x8b,0x5c,0x24,0x0c,0x56,0x8b,0xf1,0x8b,0x46,0x5c,0x3b,0xc3};
    constexpr unsigned char world[]={0x8b,0x91,0x48,0x16,0,0,0x8d,0x81,0x4c,0x16,0,0};
    constexpr unsigned char hint[]={0x6a,3,0x6a,0x10,0x8b,0xce};
    constexpr unsigned char target[]={0x6a,0x10,0x8b,0xce,0x89,0x86,0x10,0xd,0,0};
    constexpr unsigned char add[]={0x53,0x8b,0x5c,0x24,8,0x56,0x57,0x8b,0xf9,0x8b,0x88,0xb0,0x15,0,0};
    constexpr unsigned char insert[]={0x89,0x5e,8,0x8b,0x4f,0x10,0x53,0x51};
    constexpr unsigned char remove[]={0x56,0x57,0x8b,0x7c,0x24,0xc,0x8b,0xf1,0x8b,0x88,0xb0,0x15,0,0};
    constexpr unsigned char clear[]={0xc7,0x40,8,0,0,0,0,0x8b,0x4e,0x10,0x57,0x51};
    constexpr unsigned char unstow[]={0x53,0x56,0x57,0x8b,0xf9,0x8b,0x87,0xc8,0xb,0,0,0x50};
    constexpr unsigned char detach[]={0x8b,0x44,0x24,4,0x8d,0x91,0x10,3,0,0,0x3b,0xc2};
    constexpr unsigned char refresh[]={0x56,0x57,0x8b,0xf1};
    constexpr unsigned char controller[]={0x5f,0x89,0x86,0xac,0x27,0,0,0x5e,0xc3};
    constexpr unsigned char flags[]={0x56,0x8b,0xf1,0x8b,6,0x8b,0x90,0xd4,4,0,0,0x81,0xa6,0x84,0,0,0};
    constexpr unsigned char pose[]={0xd9,0xe8,0x53,0x56,0x8b,0x74,0x24,0xc,0xd9,0x56,0x18,0x8d,0x46,0x18};
    constexpr unsigned char drop[]={0x55,0x8b,0xec,0x83,0xe4,0xf0,0x83,0xec,0x14,0x53,0x56,0x8b,0x75,8,0x8b,6};
    constexpr unsigned char result[]={0x8b,0x4c,0x24,0xc,0x8b,6,0x8b,0x90,0x7c,2,0,0,0x6a,1,0x6a,1,0x51,0x6a,0};
    constexpr unsigned char ret[]={0xc2,0x18,0};
    constexpr unsigned char ring[]={0x8b,0x87,0x64,0x10,1,0,0x8b,0x55,8,0x8b,0xc8,0xc1,0xe1,4,0x2b,0xc8,0x8d,0xb4,0x8f,4,0xd5,0,0};
    constexpr unsigned char bind[]={0x89,0x56,0x10,0x85,0xc9};
    constexpr unsigned char root[]={0x89,0x50,0xc,0x8b,6,0xba,5,0,0,0};
    constexpr unsigned char wake[]={0x51,0x56,0x8b,0xf1,0x8b,0x8e,0x94,0,0,0};
    constexpr unsigned char collect[]={0x53,0x8b,0x5c,0x24,0xc,0x56,0x57,0x8b,0x7c,0x24,0x10,0x8b,0xf1};
    constexpr unsigned char sound[]={0x6a,0,0x6a,7};
    constexpr unsigned char consume[]={0x8b,0x93,0x7c,2,0,0,0x50,0x6a,0,0x8b,0xcf,0xff,0xd2};
    constexpr unsigned char speed[]={0x8b,0x44,0x24,4,0xd9,0,0xd9,0x99,0xe0,0,0,0};
    for(auto vt:{W::kBaseWeaponVtableRva,W::kFFWeaponVtableRva}){
        if(!Pointer(read,vt+0x27c,base,0x3982d0)||!Pointer(read,vt+0x94,base,0x9f40)||
           !Pointer(read,vt+0x25c,base,0x4a3510)||!Pointer(read,vt+0x2a4,base,vt==W::kFFWeaponVtableRva?0x2d7ce0:0x46fb10))return false;
    }
    return DirectCall(read,0x2dfcc4,0x24730)&&Bytes(read,0x24730,collect)&&
        DirectCall(read,0x24758,0x2a00e0)&&Bytes(read,0x2477d,sound)&&DirectCall(read,0x24781,0x5025b0)&&
        Bytes(read,0x247e2,consume)&&DirectCall(read,0x24827,0x429960)&&
        Bytes(read,0x3982d0,owner)&&Bytes(read,0x203690,world)&&
        Bytes(read,0x2134aa,hint)&&DirectCall(read,0x2134b7,0x2ece90)&&Bytes(read,0x2134bc,target)&&
        Pointer(read,W::kGameDataVtableRva+0x44,base,0x166a60)&&Pointer(read,W::kGameDataVtableRva+0x48,base,0x203690)&&
        Pointer(read,0x4aacc1,base,W::kLocalGameDataRva)&&Bytes(read,0x4aacc5,add)&&Bytes(read,0x4aad03,insert)&&
        Pointer(read,0x3ddc31,base,W::kLocalGameDataRva)&&Bytes(read,0x3ddc35,remove)&&Bytes(read,0x3ddc56,clear)&&
        DirectCall(read,0x202102,0x4aacc0)&&DirectCall(read,0x49b654,0x3ddc30)&&
        Bytes(read,0x35e8f0,unstow)&&DirectCall(read,0x35e8fc,0x4ccde0)&&
        Pointer(read,W::kPlayerVtableRva+0x4e8,base,0x4d15c0)&&Bytes(read,0x4d15c0,detach)&&
        Bytes(read,0x249250,refresh)&&DirectCall(read,0x249254,0x327b40)&&DirectCall(read,0x249295,0x462e0)&&
        Bytes(read,0x24929a,controller)&&Bytes(read,0x10d7c0,flags)&&Bytes(read,0x457110,pose)&&
        Bytes(read,0x155520,drop)&&Bytes(read,0x1555e3,result)&&Bytes(read,0x155600,ret)&&DirectCall(read,0x396dc7,0x155520)&&
        DirectCall(read,0x1555a9,0x2f1600)&&Bytes(read,0x2f1a53,ring)&&Bytes(read,0x2f1a6f,bind)&&Bytes(read,0x2f1c50,root)&&
        DirectCall(read,0x1555c8,0x5fb5b0)&&Bytes(read,0x5fb5b0,wake)&&Bytes(read,0x6068c0,speed);
}

struct Gun {
    D::Item id{};
    std::uintptr_t row=0;
    unsigned type=0;
};
inline bool Slot(const D::Inventory& inventory,std::uintptr_t model,std::uintptr_t item,std::uint32_t& index,std::uintptr_t& row){
    // Normal case is O(1) native reads. Check the row already pointing at
    // this gun first. A same-model duplicate can live outside that row.
    unsigned first=0;
    for(unsigned j=0;j<inventory.count;++j)if(inventory.slots[j][2]==item){first=j;break;}
    for(unsigned step=0;step<inventory.count;++step){
        const auto j=(first+step)%inventory.count;
        const auto& entry=inventory.slots[j];
        if(!entry[0]||entry[0]>=D::MaximumSelections||!entry[3]||(!inventory.linear&&entry[0]!=j))continue;
        std::uint32_t record[3]{},ptr=0;
        if(!Read(entry[3],record)||record[0]!=model)continue;
        if(record[1]!=entry[0]||(record[2]!=1&&record[2]!=2)||
           !Read(inventory.registry+entry[0]*4,ptr)||ptr!=entry[3])return false;
        index=entry[0];row=inventory.entries+16*j;return true;
    }
    return false;
}
inline bool Capture(const D::Inventory& inventory,std::uintptr_t item,bool owned,Gun& out){
    Gun g;auto& id=g.id;id.item=item;
    std::uint32_t actorRoot=0,actorId=0;
    if(!item||!Read(item,g.type)||!W::CaptureShotSource(image,item,ReadBytes,id.source)||
       !Read(id.source.model+0xac,id.category)||!NativeHandTransfer::Transferable(true,id.category)||
       !D::Reference(image,item,id.source.root,ReadBytes,id.reference,&id.lifetime)||
       !Read(inventory.player+4,actorRoot)||!D::Reference(image,inventory.player,actorRoot,ReadBytes,actorId)||
       !Read(item+0x5c,id.ownerReference)||id.ownerReference!=(owned?actorId:0u)||
       !Slot(inventory,id.source.model,item,id.selection,g.row))return false;
    out=g;return true;
}
inline bool Current(const D::Inventory& inv,const Gun& gun,bool owned=true){
    Gun fresh;std::uint32_t addr=0,data[4]{};
    return Local(inv.player)&&Read(inv.player+0xcec,addr)&&addr==inv.address&&
        Read(addr,data)&&data[0]==inv.player&&data[2]==inv.entries&&data[3]==inv.count&&
        Capture(inv,gun.id.item,owned,fresh)&&D::Same(gun.id,fresh.id)&&fresh.row==gun.row&&fresh.type==gun.type;
}
inline bool Entry(const Gun& gun,std::uintptr_t item){
    std::uint32_t actual=0;
    return Read(gun.row+8,actual)&&actual==item;
}
using Remove=void(__thiscall*)(void*,void*);
using AddItem=int(__thiscall*)(void*,void*);
inline bool Insert(const D::Inventory& inv,const Gun& gun,bool owned){
    // Native Add credits ammunition instead of picking up a duplicate when
    // the model row is occupied. Never enter that branch.
    if(!Current(inv,gun,owned)||!Entry(gun,0))return false;
    Native<AddItem>(0x4aacc0)(Ptr(inv.address),Ptr(gun.id.item));
    return Current(inv,gun,owned)&&Entry(gun,gun.id.item);
}
inline bool Bind(const D::Inventory& inv,const Gun& gun){
    std::uint32_t previous=0;
    if(!Current(inv,gun)||!Read(gun.row+8,previous))return false;
    if(previous==gun.id.item)return true;
    Gun old;
    if(previous){
        if(!Capture(inv,previous,true,old)||old.row!=gun.row||!Entry(old,previous))return false;
        Native<Remove>(0x3ddc30)(Ptr(inv.address),Ptr(previous));
    }
    if(Insert(inv,gun,true))return true;
    if(previous)Insert(inv,old,true);
    return false;
}
inline bool WorldPose(std::uintptr_t root,Basis& basis,Vec3& position,bool positionOnly=false){
    using GetPose=void(__thiscall*)(void*,Basis*,Vec3*);
    Native<GetPose>(0x457110)(Ptr(root),&basis,&position);
    // Scripted display racks can scale the local basis. Pickup needs the
    // resolved world position only. Never use that basis for a drop/throw.
    return NativeCameraMath::Finite(position)&&(NativeCameraMath::ValidateBasis(basis,.08f)||
        (positionOnly&&NativeCameraMath::Finite(basis.right)&&NativeCameraMath::Finite(basis.up)&&
         NativeCameraMath::Finite(basis.forward)&&Dot(basis.forward,basis.forward)>.01f));
}
inline bool ScaleOkay(float units){return std::isfinite(units)&&units>=1&&units<=1000;}
inline bool WorldObject(std::uintptr_t item,std::uintptr_t& root,bool placed=false,bool offered=false,bool marked=false){
    // Most of the ~300 entries are inactive pool objects at the origin.
    // Two contiguous reads per candidate, never cached across a grip edge.
    struct Weapon {
        std::uint32_t type,geometry,pad[18],state,reserved[2],owner;
    } w;
    struct Geometry {
        Vec3 local;
        std::uint32_t pad[3],flags,reserved[4],parent,tail[3],back;
    } g;
    static_assert(sizeof(Weapon)==0x60&&sizeof(Geometry)==0x64-0x24);
    if(!Read(item,w)||(w.type!=image+W::kFFWeaponVtableRva&&w.type!=image+W::kBaseWeaponVtableRva)||
       (w.state!=1&&!(marked&&w.state==0))||w.owner||!Read(w.geometry+0x24,g)||g.back!=item||!g.parent||
       (g.flags&0x400)||(marked&&(g.flags&0x800))||((g.flags&0x200000)&&!offered&&!marked)||!Finite(g.local)||
       (!placed&&Dot(g.local,g.local)<1e-6f))return false;
    root=w.geometry;return true;
}
// 2F1600 allocates an entry in the 200-element dropped-body ring. Only touch
// the body synchronously allocated for THIS drop. Keep the game's own impulse
// on any ambiguity. Linear velocity arrives in m/s in world axes, as in Havok.
// The portable launch restores the component's 6-bit contact group via
// ZPhysics::SetGroup. Borrow just that group, never the owner/subsystem bits.
// All access is confined to the local simulation callback.
inline bool groupSetter=false;
struct PortableFilter {
    std::uint32_t manager=0,group=0;
    bool Set(std::uint32_t body,unsigned from,unsigned to)const{
        std::uint32_t filter=0;
        if(!groupSetter||!manager||!to||to>=64||from==to||
           !Read(body+0x2c,filter)||((filter>>10)&63)!=from)return false;
        using Apply=void(__thiscall*)(void*,void*,unsigned,unsigned);
        Native<Apply>(0xed30)(Ptr(manager),Ptr(body),to,1);
        return true;
    }
};
inline PortableFilter portable{};
struct ContactFlight {
    VrInventoryKL2::Item item{};
    PortableFilter filter{};
    std::uint32_t body=0,index=0,tick=0;
};
inline ContactFlight contacts[8]{};
struct Physics {
    std::uint32_t manager=0,index=0;
    bool Capture(){
        std::uint32_t engine=0,scene=0;
        return Read(image+0x9d2640,engine)&&Read(engine+0xac,scene)&&Read(scene+0x52cc,manager)&&manager&&
            Read(manager+0x11064,index)&&index<200;
    }
    bool Body(const Gun& g,std::uint32_t& body)const{
        Physics after;std::uint32_t owner=0,vt=0,root=0,motion=0,speed=0;
        const auto record=manager+0xd504+index*60;
        return after.Capture()&&after.manager==manager&&after.index==(index+1)%200&&
            Read(record+0x10,owner)&&owner==g.id.item&&Read(record,body)&&Read(body,vt)&&vt==image+0x7e98a4&&
            Read(body+0xc,root)&&root==g.id.source.root&&Read(body+0xa0,motion)&&
            Read(motion+0x3c,speed)&&speed==image+0x6068c0;
    }
    void Throw(const Gun& g,Vec3 velocity)const{
        std::uint32_t body=0,check=0;
        if(!Body(g,body))return;
        using Wake=void(__thiscall*)(void*);
        using Speed=void(__thiscall*)(void*,const float*);
        Native<Wake>(0x5fb5b0)(Ptr(body));
        if(!Body(g,check)||check!=body)return;
        if(portable.manager==manager&&NativeCameraMath::Dot(velocity,velocity)>=6.25f){
            for(auto& flight:contacts)if(!flight.item){
                if(portable.Set(body,3,portable.group)){
                    flight={{g.id.item,g.id.reference},portable,body,index,GetTickCount()};
                    if(!Body(g,check)||check!=body)return;
                }
                break;
            }
        }
        alignas(16) const float v[]={velocity.x,velocity.y,velocity.z,0};
        Native<Speed>(0x6068c0)(Ptr(body+0xa0),v);
    }
};
} // namespace Detail

// Caller has already established the executable edition. Low Violence uses
// another layout and will fail the standard profile without native changes.
inline bool Init(std::uintptr_t base){
    static_assert(sizeof(void*)==4,"KL2 uses 32-bit native commands");
    const auto read=[base](std::uint32_t rva,void* out,std::size_t size){
        if(!Detail::ReadBytes(base+rva,out,size))return false;
        // The locomotion installer may already own the GetRoot detour.
        NativeOriginalView::Normalize(reinterpret_cast<const void*>(base+rva),out,size);
        return true;
    };
    if(!base||!Detail::Sites(static_cast<std::uint32_t>(base),read))return false;
    Detail::image=base;
    VrActionGunsKL2::available=VrActionGunsKL2::Sites(static_cast<std::uint32_t>(base),read);
    constexpr unsigned char list[]={0x8b,0x91,0xcc,0x52,0,0};
    constexpr unsigned char record[]={0x8b,0x44,0x24,4,0x8b,0x8c,0x81,0x6c,0x10,1,0,0x56,0x8b,0x71,0x10};
    Detail::portableList=Detail::L::Bytes(read,0x14e838,list)&&Detail::L::Bytes(read,0x2c4d0,record)&&
        Detail::L::DirectCall(read,0x14e859,0x2c4d0);
    constexpr unsigned char groupCode[]={0x8b,0x44,0x24,4,0x8b,0x50,0x2c,0x56,0x8b,0x74,0x24,0xc,
        0xc1,0xe6,0xa,0x81,0xe2,0xff,3,0xff,0xff,0x0b,0xd6,0x89,0x50,0x2c};
    Detail::groupSetter=Detail::L::Bytes(read,0xed30,groupCode)&&Detail::L::DirectCall(read,0x161a73,0xed30);
    Detail::portable={};
    for(auto& flight:Detail::contacts)flight={};
    Detail::ammoLists=Detail::AmmoListSites(static_cast<unsigned>(base),read);
    Detail::physicsHits=Detail::ImpactSites(static_cast<std::uint32_t>(base),read);
    Detail::ammoSetters=NativeReloadKL2Profile::AmmoSites(read,static_cast<std::uint32_t>(base),Detail::L::Standard);
    return true;
}
// Generic projectile collision queries the active actor grid at +159C.
// It returns the current actor and an index, which the caller increments.
// Native room rays alone miss characters on some maps.
inline std::uintptr_t SweptActor(std::uintptr_t player,Vec3 from,Vec3 to,Vec3& hit,Vec3& axis,float padding=0){
    using namespace Detail;
    std::uint32_t data=0,grid=0,rows[3]{};
    if(!physicsHits||!Local(player)||!Finite(from)||!Finite(to)||
       !Read(image+W::kLocalGameDataRva,data)||!Read(data+0x159c,grid)||!grid||
       !Read(grid+0x30,rows)||!rows[0]||!rows[1]||!rows[2]||rows[2]>4096)return 0;
    using Find=std::uintptr_t(__thiscall*)(void*,const Vec3*,float,int*,unsigned);
    const auto middle=Scale(Add(from,to),.5f);
    const float radius=200.f+.5f*PhysicalStrike::Length(Subtract(to,from));
    if(!std::isfinite(radius)||radius>600.f)return 0;
    float nearest=2.f;
    int cursor=-1;
    std::uintptr_t target=0;
    for(unsigned i=0;i<32;++i,++cursor){
        const auto actor=Native<Find>(0x1891f0)(Ptr(grid),&middle,radius,&cursor,UINT32_MAX);
        if(!actor||cursor<0||unsigned(cursor)>=rows[2])break;
        std::uint32_t vt=0,root=0,back=0;
        std::uint8_t state=0;
        Vec3 feet;
        Basis basis;
        if(actor==player||!Read(actor,vt)||vt!=image+L::Standard.interaction.shieldVictim||
           !Read(actor+0x576,state)||state!=1||!Read(actor+4,root)||!Read(root+0x60,back)||back!=actor||
           !WorldPose(root,basis,feet))continue;
        if(PhysicalStrike::BodyPoint(from,to,feet,175.f,nearest,axis,padding))target=actor;
    }
    if(target)hit=Add(from,Scale(Subtract(to,from),nearest));
    return target;
}
inline bool Impact(std::uintptr_t player,std::uintptr_t actor,Vec3 point,Vec3 direction,float momentum){
    using namespace Detail;
    std::uint32_t session=0,mode=0,vt=0,root=0,ref=0,owner=0,linked=0,control[2]{},back=0,flags=0;
    std::uint8_t state=0;
    if(!physicsHits||!actor||actor==player||!Local(player)||!Finite(point)||!Finite(direction)||
       std::abs(Dot(direction,direction)-1.f)>.01f||!std::isfinite(momentum)||momentum<=6.f||momentum>100.f||
       !Read(image+0x128e598,session)||!session||!Read(session+0x54,mode)||mode>1||
       !Read(actor,vt)||vt!=image+L::Standard.interaction.shieldVictim||
       !Read(actor+4,root)||!D::Reference(image,actor,root,ReadBytes,ref)||
       !Read(root+0x3c,flags)||(flags&0x400)||!Read(actor+0x576,state)||state!=1||
       !Read(actor+0x774,linked)||linked||!Read(actor+0x77c,control))return false;
    // Same priority as the game's GetController(false). Do not invoke its
    // assertion when the actor is between controllers during a transition.
    const auto controller=control[0]?control[0]:control[1];
    if(!controller||!Read(controller+0x40,back)||back!=actor||
       !Read(root+0x60,owner)||owner!=actor||!Local(player))return false;
    using Hit=void(__thiscall*)(void*,float,const Vec3*,const Vec3*,void*);
    Native<Hit>(0x372c60)(Ptr(controller),momentum,&point,&direction,Ptr(player));
    return true;
}
inline bool FlightPosition(VrInventoryKL2::Item gun,Vec3& position){
    using namespace Detail;
    std::uintptr_t root=0;
    std::uint32_t ref=0;
    Basis b;
    return gun&&WorldObject(gun.address,root)&&D::Reference(image,gun.address,root,ReadBytes,ref)&&
        ref==gun.reference&&WorldPose(root,b,position);
}
inline void ObservePortableGroup(std::uintptr_t component,std::uint32_t body,bool launched){
    using namespace Detail;
    Physics p;std::uint32_t configured=0,filter=0;
    if(!groupSetter||!p.Capture()||!Read(component+0xf0,configured)||!Read(body+0x2c,filter))return;
    const auto actual=(filter>>10)&63;
    const auto group=launched?actual:configured;
    if(group&&group<64&&(!launched||!configured||configured==actual))portable={p.manager,group};
}
inline void EndPortableContact(VrInventoryKL2::Item landed={}){
    using namespace Detail;
    for(auto& f:contacts){
        if(!f.item||(f.item!=landed&&GetTickCount()-f.tick<1800))continue;
        Physics p;Vec3 position{};std::uint32_t current=0,owner=0,vt=0;
        const auto record=f.filter.manager+0xd504+f.index*60;
        if(p.Capture()&&p.manager==f.filter.manager&&Read(record,current)&&current==f.body&&
           Read(record+0x10,owner)&&owner==f.item.address&&Read(current,vt)&&vt==image+0x7e98a4&&
           FlightPosition(f.item,position))f.filter.Set(current,f.filter.group,3);
        f={};
    }
}
inline bool Owned(std::uintptr_t player,std::uintptr_t item,std::uint32_t& reference,std::uint32_t& selection){
    using namespace Detail;
    D::Inventory inv;Gun g;
    if(!Local(player)||!D::CaptureInventory(image,player,ReadBytes,inv)||!Capture(inv,item,true,g))return false;
    reference=g.id.reference;selection=g.id.selection;return true;
}
// A streamed hand can retain its typed attacher and exact weapon while
// the enabled bit is clear. This is evidence for an idle repair only. It
// never authorizes rendering, firing or taking a different actor's gun.
inline bool DisabledLink(std::uintptr_t player,unsigned side,VrInventoryKL2::Item prior){
    using namespace Detail;
    if(!prior||side>1||!Local(player))return false;
    const auto hand=player+W::kHandOffset[side];
    std::uint32_t type=0,item=0,role=0,root=0,reference=0;
    std::uint8_t enabled=1;
    return Read(hand,type)&&type==image+W::kHandVtableRva&&
        Read(hand+0x68,role)&&role==W::kHeldAttacherRole[side]&&
        Read(hand+0x60,item)&&item==prior.address&&Read(hand+0x64,enabled)&&!enabled&&
        W::Firearm(image,item,ReadBytes)&&Read(item+4,root)&&
        D::Reference(image,item,root,ReadBytes,reference)&&reference==prior.reference;
}
inline bool LooseAttachment(std::uintptr_t player,unsigned side,VrInventoryKL2::Item prior){
    using namespace Detail;
    D::Inventory inv;Gun gun;std::uintptr_t root=0;
    return prior&&side<2&&Local(player)&&
        (W::HeldBy(image,player,prior.address,side,ReadBytes)||DisabledLink(player,side,prior))&&
        D::CaptureInventory(image,player,ReadBytes,inv)&&Capture(inv,prior.address,false,gun)&&
        gun.id.reference==prior.reference&&WorldObject(prior.address,root,true)&&
        root==gun.id.source.root&&Current(inv,gun,false);
}
// During a room handoff KL2 can keep just one of two identical guns in
// the selector and turn the other one into a loose pickup. Restore only
// the exact previously held object, never a replacement of the same type.
inline bool RecoverPair(std::uintptr_t player,VrInventoryKL2::Item lost,VrInventoryKL2::Item peer){
    using namespace Detail;
    if(!lost||!peer||lost.address==peer.address||!Local(player))return false;
    D::Inventory inv;Gun gun,other;
    if(!D::CaptureInventory(image,player,ReadBytes,inv)||!Capture(inv,lost.address,false,gun)||
       !Capture(inv,peer.address,true,other))return false;
    const bool attached=W::HeldBy(image,player,lost.address,0,ReadBytes)||
                        W::HeldBy(image,player,lost.address,1,ReadBytes)||
                        DisabledLink(player,0,lost)||DisabledLink(player,1,lost);
    std::uint32_t actorRoot=0,actorRef=0,parent=0,scene=0;
    if(!Read(player+4,actorRoot)||!D::Reference(image,player,actorRoot,ReadBytes,actorRef)||
       !Read(actorRoot+0x50,parent)||!Read(parent+0x60,scene)||!scene)return false;
    bool nearby=false;
    if(!attached){
        std::uintptr_t root=0;
        Basis basis;Vec3 actor,position;
        if(WorldObject(lost.address,root,true)&&root==gun.id.source.root&&
           WorldPose(root,basis,position,true)&&WorldPose(actorRoot,basis,actor,true)){
            const auto delta=NativeCameraMath::Subtract(position,actor);
            nearby=NativeCameraMath::Dot(delta,delta)<=180.f*180.f;
        }
    }
    if(!VrInventoryKL2::SamePair(lost,peer,{gun.id.item,gun.id.reference},
            {other.id.item,other.id.reference},gun.id.source.model==other.id.source.model,
            gun.row==other.row,attached,nearby)||!Current(inv,other)||!Current(inv,gun,false))return false;
    // The existing selector must still belong to this pair. Native Add
    // would convert the duplicate into ammo and destroy its magazine.
    if(!Entry(other,peer.address)&&!Entry(other,lost.address)){
        // A checkpoint can rebuild the selector after the hands. Only a
        // still-attached owned sibling can re-establish an empty row.
        if(!Entry(other,0)||(!W::HeldBy(image,player,peer.address,0,ReadBytes)&&
           !W::HeldBy(image,player,peer.address,1,ReadBytes))||!Insert(inv,other,true)||
           !Current(inv,gun,false))return false;
    }
    using SetOwner=std::uint32_t(__thiscall*)(void*,std::uint32_t,void*,unsigned,unsigned);
    Native<SetOwner>(0x3982d0)(Ptr(lost.address),actorRef,Ptr(scene),1,1);
    gun.id.ownerReference=actorRef;
    return Current(inv,gun)&&Current(inv,other);
}
inline bool ReadStoredAmmo(std::uintptr_t player,VrInventoryKL2::Item item,VrInventoryKL2::HeldAmmo& output){
    using namespace Detail;
    D::Inventory inv;Gun g;Rounds rounds;
    if(!item||!Local(player)||!D::CaptureInventory(image,player,ReadBytes,inv)||
       !Capture(inv,item.address,true,g)||g.id.reference!=item.reference||!ReadRounds(item.address,rounds))return false;
    output={item,rounds.loaded,rounds.reserve,g.id.category,g.id.selection};
    return true;
}
inline bool ReadHeldAmmo(std::uintptr_t player,unsigned native,VrInventoryKL2::Item item,
                        VrInventoryKL2::HeldAmmo& output){
    using namespace Detail;
    std::uint32_t model=0,category=0,getter=0,vt=0;
    Rounds rounds;
    if(native>1||!item||!W::HeldBy(image,player,item.address,native,ReadBytes)||
       !Read(item.address,vt)||(vt!=image+W::kBaseWeaponVtableRva&&vt!=image+W::kFFWeaponVtableRva)||
       !Read(vt+0x2fc,getter)||getter!=image+L::Standard.reload.getCount||
       !Read(item.address+0xc4,model)||!Read(model+0xac,category)||!NativeHandTransfer::Transferable(true,category)||
       !ReadRounds(item.address,rounds))return false;
    output={item,rounds.loaded,rounds.reserve,category};
    return true;
}
// KL2's ammo-only pickup tests the exact selector, then a list of
// alternatives indexed by selector (2DF9E9). A weapon class is not a key.
struct AmmoGroups {
    unsigned key[64]{};
    bool Same(unsigned a,unsigned b) const {
        return a&&b&&a<64&&b<64&&(a==b||(key[a]&&key[a]==key[b]));
    }
    void CaptureLive(){
        using namespace Detail;
        *this={};
        if(!ammoLists)return;
        unsigned lengths[64]{},lists[64]{};
        if(!Read(image+0x1148a18,lengths)||!Read(image+0x1148b18,lists))return;
        for(unsigned id=1;id<64;++id){
            if(!lengths[id]||lengths[id]>64||!lists[id])continue;
            // Only accept complete reciprocal groups like the native
            // initializer builds. A null/partial list remains exact-only.
            unsigned ids[64]{};
            if(!ReadBytes(lists[id],ids,lengths[id]*4))continue;
            bool valid=true,found=false;
            for(unsigned j=0;j<lengths[id];++j){
                const unsigned member=ids[j];
                if(!member||member>=64||lists[member]!=lists[id]||lengths[member]!=lengths[id]){
                    valid=false;break;
                }
                found|=member==id;
            }
            if(valid&&found)key[id]=lists[id];
        }
    }
    void Display(VrInventoryKL2::View& frame) const {
        using namespace VrInventoryKL2;
        HeldAmmo* entries[]={&frame.ammo[0],&frame.ammo[1],&frame.stored[0],&frame.stored[1]};
        unsigned sums[4]{};
        for(unsigned i=0;i<4;++i){
            auto& a=*entries[i];
            if(!a.item||!a.selection)continue;
            for(unsigned j=0;j<4;++j){
                const auto& b=*entries[j];
                if(!b.item||!Same(a.selection,b.selection))continue;
                bool repeated=false;
                for(unsigned k=0;k<j;++k)repeated|=entries[k]->item==b.item;
                if(!repeated)sums[i]+=b.reserve;
            }
        }
        for(unsigned i=0;i<4;++i)if(sums[i])entries[i]->reserve=sums[i];
    }
};

// Keep exactly one physical copy of the loose rounds. The native reload
// and the manual magazine journal both debit the active item's +E0. No
// private balance to restore on scene changes and no writes to +DC or +E4.
inline bool MoveReserve(std::uintptr_t player,VrInventoryKL2::Item from,VrInventoryKL2::Item to,
                        const AmmoGroups& groups){
    using namespace Detail;
    if(!ammoSetters||!from||!to||from.address==to.address||!Local(player))return false;
    Rounds debit,credit;
    if(!ReadRounds(from.address,debit)||!debit.reserve||!ReadRounds(to.address,credit)||
       debit.reserve>MaxReserve-credit.reserve)return false;
    D::Inventory inv;Gun a,b;
    if(!D::CaptureInventory(image,player,ReadBytes,inv)||!Capture(inv,from.address,true,a)||
       !Capture(inv,to.address,true,b)||a.id.reference!=from.reference||b.id.reference!=to.reference||
       !groups.Same(a.id.selection,b.id.selection)||!Current(inv,a)||!Current(inv,b))return false;
    Rounds check;
    if(!ReadRounds(from.address,check)||!Same(check,debit)||!ReadRounds(to.address,check)||!Same(check,credit))
        return false;
    // The profiled setter is a single encoded store on this simulation thread.
    using Set=void(__thiscall*)(void*,int);
    auto set=Native<Set>(L::Standard.reload.setReserve);
    set(Ptr(from.address),0);
    if(!ReadRounds(from.address,check)||!Same(check,{debit.loaded,0}))return false;
    if(Current(inv,b)&&ReadRounds(to.address,check)&&Same(check,credit)){
        set(Ptr(to.address),int(credit.reserve+debit.reserve));
        if(ReadRounds(to.address,check)&&Same(check,{credit.loaded,credit.reserve+debit.reserve}))return true;
        if(!ReadRounds(to.address,check)||!Same(check,credit))return false;
    }
    if(Current(inv,a)&&ReadRounds(from.address,check)&&Same(check,{debit.loaded,0}))
        set(Ptr(from.address),int(debit.reserve));
    return false;
}
inline bool RouteReserve(std::uintptr_t player,const VrInventoryKL2::Slots& slots,
                         VrInventoryKL2::Item focal,const AmmoGroups& groups,bool leaving){
    bool moved=false;
    if(!focal||!slots.Contains(focal))return false;
    for(auto item:{slots.hand[0],slots.hand[1],slots.pocket[0],slots.pocket[1]}){
        if(!item||item==focal)continue;
        if(leaving){
            if(MoveReserve(player,focal,item,groups))return true;
        }else moved|=MoveReserve(player,item,focal,groups);
    }
    return moved;
}
inline bool Select(std::uintptr_t player,std::uintptr_t item,VrInventoryKL2::Item primary={}){
    using namespace Detail;
    D::Inventory inv;Gun g;std::uint32_t stored=0;
    if(!Local(player)||!D::CaptureInventory(image,player,ReadBytes,inv)||!Capture(inv,item,true,g))return false;
    // Both identical guns share the one selector. The attacher takes an
    // explicit item pointer. Keep the row on the actual primary instead of
    // removing the primary and then removing the offhand in Refresh.
    Gun leader;
    if(primary&&(!Capture(inv,primary.address,true,leader)||leader.id.reference!=primary.reference||
       !W::HeldBy(image,player,primary.address,1,ReadBytes)))return false;
    const bool twins=primary&&leader.row==g.row&&leader.id.source.model==g.id.source.model;
    if(!Bind(inv,twins?leader:g)||!Current(inv,g)||!Read(player+0xbc8,stored))return false;
    if(stored!=g.id.reference)return true;
    NativeStowedWeaponKL2Ownership::Snapshot s;
    if(!NativeStowedWeaponKL2Ownership::ResolveHandle(image,stored,ReadBytes,s)||s.weapon!=item||
       !Current(inv,g)||!Read(player+0xbc8,stored)||stored!=g.id.reference)return false;
    using Unstow=void*(__thiscall*)(void*);
    return Native<Unstow>(0x35e8f0)(Ptr(player))==Ptr(item)&&Current(inv,g)&&Read(player+0xbc8,stored)&&!stored;
}
inline bool Refresh(std::uintptr_t player){
    using namespace Detail;
    std::uint32_t primary=0,left=0,count=0,active=0;
    if(!Local(player)||!Read(player+W::kHandOffset[1]+0x60,primary)||!Read(player+W::kHandOffset[0]+0x60,left)||
       !Read(player+0x2788,count)||count>8)return false;
    const unsigned side=primary?1:0;
    if(!primary)primary=left;
    if(primary&&(!W::HeldBy(image,player,primary,side,ReadBytes)||!Select(player,primary)))return false;
    // 249250 obtains the actual primary (right, then left) and refreshes both
    // selection fields and the per-item controller, including the empty case.
    using Update=void(__thiscall*)(void*);
    Native<Update>(0x249250)(Ptr(player));
    if(!Local(player)||!Read(player+0x27ac,active))return false;
    Native<Update>(0x10d7c0)(Ptr(player));
    if(!primary)return !active;
    D::Controller controller;
    return D::CaptureController(image,player,ReadBytes,controller)&&controller.item==primary;
}
struct PickupAim {
    std::uint32_t scene=0;
    VrInventoryKL2::Item reserved[2]{};
    VrInventoryKL2::PickupTarget* preview=nullptr;
    VrInventoryKL2::PickupTarget* taken=nullptr;
    VrInventoryKL2::Item displayed{};
    bool preferTouch=false,contactOnly=false;
    Vec3 forward{};
    VrInventoryKL2::Item recent[2]{};
    bool (*clear)(std::uintptr_t,Vec3,Vec3,float,std::uintptr_t)=nullptr;
};
// Use the same distance comparison for a preview and for a fresh press.
// The latter can arrive between two preview scans, or after a fast reach.
inline bool PreferPortable(const VrInventoryKL2::PickupTarget& gun,const VrInventoryKL2::PickupTarget& prop,Vec3 hand){
    if(!prop.item)return false;
    if(!gun.item)return true;
    const auto a=Subtract(gun.position,hand),b=Subtract(prop.position,hand);
    return Dot(b,b)<Dot(a,a);
}
inline bool PortableTarget(std::uintptr_t player,Vec3 hand,Vec3 axis,float units,VrInventoryKL2::PickupTarget& out,
                           const PickupAim& aim={}){
    using namespace Detail;
    namespace P=NativeThrowableKL2Ownership;
    if(!ScaleOkay(units)||!Local(player)||!Finite(hand)||!Finite(axis))return false;
    float best=100.f;out={};
    const auto consider=[&](const P::Snapshot& offer){
        Basis basis;Vec3 p;
        if(!WorldPose(offer.root,basis,p))return;
        const auto delta=Scale(Subtract(p,hand),1.f/units);
        const float d=Dot(delta,delta),along=Dot(delta,axis);
        const float radius=.23f+.155f*along;
        const bool touch=d<=.48f*.48f;
        const float miss=(std::max)(0.f,d-along*along);
        if(!touch&&(along<=0||d>2.05f*2.05f||miss>radius*radius))return;
        const float score=touch?d:1.f+miss/(radius*radius)+.05f*along;
        if(score>=best)return;
        if(d>.30f*.30f&&aim.clear&&!aim.clear(player,hand,p,units,offer.item))return;
        best=score;
        out={{offer.item,static_cast<std::uint32_t>(offer.component)},p,0,0,true};
    };
    if(!portableList||!P::Nearby(image,player,ReadBytes,consider)){
        P::Snapshot offer;
        if(P::Offered(image,player,ReadBytes,offer))consider(offer);
    }
    return bool(out.item);
}
// A long gun's authored pivot lies at the trigger. Test contact and the
// pointing ray against the length of the actual gun, keeping the HUD anchor
// and the item identity on the original root. No extra global pickup radius.
inline Vec3 RifleContact(const Detail::Gun& gun,Basis basis,Vec3 centre,Vec3 hand,
                         Vec3 axis,float units,bool directed){
    using namespace NativeCameraMath;
    if(gun.id.category!=4&&gun.id.category!=3&&gun.id.category!=6&&
       (gun.id.category<15||gun.id.category>17))return centre;
    CameraPose muzzle;
    if(!ValidateBasis(basis,.08f)||!Detail::Read(gun.id.source.markerGeometry,muzzle)||
       !ValidatePose(muzzle,.08f))return centre;
    const auto barrel=NativeWeaponKL2Math::Transform(basis,muzzle.position);
    const float length=std::sqrt(Dot(barrel,barrel));
    if(!(length>=.26f*units&&length<=1.35f*units))return centre;
    const auto direction=Scale(barrel,1.f/length),offset=Subtract(hand,centre);
    const auto point=[&](float t){
        return Add(centre,Scale(direction,std::clamp(t,-(std::min)(.24f*units,.45f*length),length)));
    };
    const float parallel=Dot(offset,direction);
    const auto nearest=point(parallel),delta=Subtract(nearest,hand);
    if(Dot(delta,delta)<=.30f*.30f*units*units)return nearest;
    if(!directed)return centre;
    const float slope=Dot(axis,direction),denom=1.f-slope*slope;
    if(denom<.001f)return centre;
    const auto rayPoint=point((parallel-slope*Dot(offset,axis))/denom);
    const auto toward=Subtract(rayPoint,hand);
    if(Dot(toward,axis)<=0||Dot(toward,toward)>2.05f*2.05f*units*units)return centre;
    return rayPoint;
}
inline bool Pickup(std::uintptr_t player,unsigned side,Vec3 hand,float units,bool pickupAvailable,
                   std::uintptr_t& item,const PickupAim& aim={}){
    using namespace Detail;
    D::Inventory inv;std::uint32_t data=0,count=0,actorRoot=0,actorRef=0,parent=0,scene=0;
    if(side>1||!Local(player)||!ScaleOkay(units)||!Finite(hand)||
       !D::CaptureInventory(image,player,ReadBytes,inv)||!Read(image+W::kLocalGameDataRva,data)||
       !Read(data+0x1648,count)||count>Capacity||!Read(player+4,actorRoot)||
       !D::Reference(image,player,actorRoot,ReadBytes,actorRef)||!Read(actorRoot+0x50,parent)||
       !Read(parent+0x60,scene)||!scene)return false;
    const auto drawn=aim.scene?VrWeaponDrawsKL2::Targets():VrWeaponDrawsKL2::List{};
    const auto now=GetTickCount();
    std::array<std::uint32_t,Capacity+129+std::tuple_size<VrWeaponDrawsKL2::List>::value> objects{};
    std::array<const VrWeaponDrawsKL2::Seen*,std::tuple_size<decltype(objects)>::value> observed{};
    if(count&&!ReadBytes(data+0x164c,objects.data(),sizeof(std::uint32_t)*count))return false;
    // The ammo-only hint has no exact world reference. Never require
    // a matching selector row to be empty before inspecting the object.
    const auto prompted=[&](std::uint32_t& reference){
        std::uint32_t id=0,family=0;
        return Read(player+0xcfc,id)&&id==16&&Read(player+0xd04,family)&&family==3&&
            Read(player+0xd10,reference)&&(pickupAvailable||(aim.scene&&reference));
    };
    std::uint32_t hint=0;
    const bool assist=prompted(hint);
    // The native use action can name a scripted item before it joins the
    // loose-weapon list. Resolve its generation, geometry and exact owner.
    // An ammo-only action never authorizes an extra object.
    const auto offer=[&]() -> std::uintptr_t {
        std::uint32_t live=0;
        D::Ref::Snapshot proof;
        if(!hint||!prompted(live)||live!=hint||!D::Ref::ResolveHandle(image,live,ReadBytes,proof))return 0;
        return proof.weapon;
    };
    const auto offered=assist?offer():0;
    unsigned total=count;
    if(offered&&std::find(objects.begin(),objects.begin()+count,offered)==objects.begin()+count)
        objects[total++]=static_cast<std::uint32_t>(offered);
    // Authored weapons can be absent from both the physics list and
    // the current use action. A recent eye draw only nominates an item.
    for(const auto& draw:drawn)if(draw.Fresh(player,aim.scene,now)){
        const auto end=objects.begin()+total;
        auto it=std::find(objects.begin(),end,draw.gun.address);
        if(it==end){*it=static_cast<std::uint32_t>(draw.gun.address);++total;}
        observed[it-objects.begin()]=&draw;
    }
    // The native Y list includes pre-placed guns that were never dropped
    // or sampled by the eye renderer. It is populated independently of Y.
    VrActionGunsKL2::Source markers;
    std::array<std::uintptr_t,std::tuple_size<decltype(objects)>::value> marked{};
    markers.Visit(data,ReadBytes,[&](std::uintptr_t record,const VrActionGunsKL2::Record& m){
        auto it=std::find(objects.begin(),objects.begin()+total,m.gun);
        if(it==objects.begin()+total){
            if(total==objects.size())return;
            *it=m.gun;++total;
        }
        marked[it-objects.begin()]=record;
    });
    const float touch=.42f*units,reach=2.05f*units,radius=(assist&&!hint ? .76f : .48f)*units;
    const float direction2=Dot(aim.forward,aim.forward);
    const bool directed=Finite(aim.forward)&&direction2>.95f&&direction2<1.05f;
    const Vec3 axis=directed?Scale(aim.forward,1.f/std::sqrt(direction2)):Vec3{};
    Vec3 targetPosition{};float best=0;
    Gun candidate;unsigned index=total,priority=UINT32_MAX;
    bool needsPrompt=false;
    for(unsigned j=0;j<total;++j){
        const auto at=objects[j];std::uintptr_t root=0;
        if(!at||at==aim.reserved[0].address||at==aim.reserved[1].address||
           !WorldObject(at,root,true,at==offered||observed[j],marked[j]!=0))continue;
        if(!marked[j]&&observed[j]&&observed[j]->root!=root)continue;
        // A placed gun can have zero local translation under its locator.
        // Inactive pool items must still fail the world-space origin test.
        Basis basis;Vec3 p;
        if(!WorldPose(root,basis,p,true)||Dot(p,p)<1e-6f)continue;
        const auto centreDelta=Subtract(p,hand);
        if(Dot(centreDelta,centreDelta)>reach*reach)continue;
        Gun g;
        if(!Capture(inv,at,false,g)||g.id.source.root!=root||
           (!marked[j]&&observed[j]&&observed[j]->gun.reference!=g.id.reference))continue;
        const auto contact=marked[j]?RifleContact(g,basis,p,hand,axis,units,directed):p;
        const auto delta=Subtract(contact,hand);const float distance=Dot(delta,delta);
        const bool direct=distance<=.165f*.165f*units*units;
        if(aim.contactOnly&&distance>.30f*.30f*units*units)continue;
        const bool nearHand=distance<=touch*touch;
        const float horizontal=delta.x*delta.x+delta.z*delta.z;
        const bool below=delta.y<0&&delta.y>=-1.55f*units&&horizontal<=radius*radius;
        // Widen with distance so small wrist rotations can pick up a gun on
        // the ground. Across the room the ray never reaches beyond 2.05 m.
        const float along=Dot(delta,axis),miss2=(std::max)(0.f,distance-along*along);
        const float width=.115f*units+.155f*along;
        const bool pointed=directed&&along>0&&along*along>=.70f*distance&&miss2<=width*width;
        // A tracked wrist must touch or point. Keep the vertical assist
        // narrow and only when the hand is actually turned down.
        if(directed&&!pointed&&!nearHand&&
           !(below&&axis.y<-.30f&&horizontal<=.35f*.35f*units*units))continue;
        if(!nearHand&&!assist&&!below&&!pointed)continue;
        const bool exact=assist&&g.id.reference==hint&&distance<=1.8f*1.8f*units*units;
        if(!nearHand&&!exact&&!below&&!pointed)continue;
        const VrInventoryKL2::Item id{at,g.id.reference};
        const bool recent=aim.recent[0]==id||aim.recent[1]==id;
        const bool catchable=recent&&distance<=.30f*.30f*units*units;
        // Actual contact always wins. Otherwise avoid snapping back to
        // the gun just released when the player reaches for another one.
        const unsigned rank=direct?0u:catchable?1u:recent?5u:nearHand?1u:pointed?2u:exact?3u:4u;
        const float score=nearHand?distance/(units*units)+(pointed?-.06f:0.f):
            pointed?miss2/(width*width)+.035f*along/units:distance/(units*units);
        if(rank>priority||(rank==priority&&score>=best))continue;
        if(!direct&&aim.clear&&!aim.clear(player,hand,contact,units,at)){
            // Close to a shelf the segment to the pivot may terminate
            // inside the supporting surface. Check a point just above
            // the same gun, with the same collision and distance limits.
            if(!marked[j]||!aim.clear(player,hand,Add(contact,{0,.065f*units,0}),units,at))continue;
        }
        needsPrompt=!nearHand&&!pointed&&(exact||horizontal>.48f*.48f*units*units);
        priority=rank;best=score;candidate=g;index=j;targetPosition=p;
    }
    std::uint32_t current=0,previous=0;std::uintptr_t root=0;
    if(index==total||(needsPrompt&&(!prompted(current)||current!=hint)))return false;
    const bool stillOffered=offered&&candidate.id.item==offered&&offer()==offered;
    const bool rendered=observed[index]&&observed[index]->Fresh(player,aim.scene,GetTickCount())&&
        observed[index]->gun.reference==candidate.id.reference&&observed[index]->root==candidate.id.source.root;
    const auto record=marked[index];
    if(record&&!markers.Confirm(data,record,candidate.id.item,ReadBytes))return false;
    if(index<count){
        if(!Read(data+0x1648,current)||current!=count||!Read(data+0x164c+index*4,current)||
           current!=candidate.id.item)return false;
    }else if(!stillOffered&&!rendered&&!record)return false;
    if(!WorldObject(candidate.id.item,root,true,stillOffered||rendered,record!=0)||root!=candidate.id.source.root||
       !Current(inv,candidate,false)||!Read(candidate.row+8,previous))return false;
    if(!aim.preview){
        Basis liveBasis;Vec3 live;
        if(!WorldPose(root,liveBasis,live,true)||Dot(live,live)<1e-6f||
           Dot(Subtract(live,hand),Subtract(live,hand))>reach*reach||
           Dot(Subtract(live,targetPosition),Subtract(live,targetPosition))>.15f*.15f*units*units||
           !WorldObject(candidate.id.item,root,true,stillOffered||rendered,record!=0)||root!=candidate.id.source.root||
           (record&&!markers.Confirm(data,record,candidate.id.item,ReadBytes))||
           !Current(inv,candidate,false))return false;
    }
    const VrInventoryKL2::Item selected{candidate.id.item,candidate.id.reference};
    if(aim.displayed&&aim.displayed!=selected&&(!aim.preferTouch||priority!=0))return false;
    if(aim.preview){
        *aim.preview={selected,targetPosition,candidate.id.selection,0};
        return true;
    }
    if(!previous){
        if(!Insert(inv,candidate,false))return false;
    }else{
        Gun occupied;
        if(!Capture(inv,previous,true,occupied)||occupied.row!=candidate.row)return false;
    }
    // Standard pickup calls item->SetOwner(actorRef, scene, true, true).
    // Do not call the two-weapon replacement policy or duplicate ammo pickup.
    using SetOwner=std::uint32_t(__thiscall*)(void*,std::uint32_t,void*,unsigned,unsigned);
    if(Current(inv,candidate,false))
        Native<SetOwner>(0x3982d0)(Ptr(candidate.id.item),actorRef,Ptr(scene),1,1);
    candidate.id.ownerReference=actorRef;
    if(!Current(inv,candidate)){
        candidate.id.ownerReference=0;
        if(!previous&&Current(inv,candidate,false)&&Entry(candidate,candidate.id.item))
            Native<Remove>(0x3ddc30)(Ptr(inv.address),Ptr(candidate.id.item));
        return false;
    }
    if(aim.taken)*aim.taken={selected,targetPosition,candidate.id.selection,0};
    item=candidate.id.item;return true;
}
inline bool Drop(std::uintptr_t player,unsigned side,std::uintptr_t item,Vec3 hand,Vec3 velocity,float units,
                 VrInventoryKL2::Item resident={},const Basis* releaseBasis=nullptr){
    using namespace Detail;
    D::Inventory inv;Gun gun;Physics physics;
    if(side>1||!Local(player)||!ScaleOkay(units)||!Finite(hand)||!Finite(velocity)||
       !D::CaptureInventory(image,player,ReadBytes,inv)||!Capture(inv,item,true,gun)||!physics.Capture())return false;
    unsigned native=side;
    if(!W::HeldBy(image,player,item,native,ReadBytes))native^=1;
    const bool attached=W::HeldBy(image,player,item,native,ReadBytes);
    if(resident){
        if(resident.address!=item||resident.reference!=gun.id.reference)return false;
        // An occupied shoulder can be the native belt, a hidden fallback
        // attacher or an independently owned duplicate outside the selector.
        std::uint32_t belt=0;
        if(!Read(player+0xbc8,belt)||(belt==resident.reference&&
           (!Select(player,item)||!Current(inv,gun))))return false;
    }else if(!attached)return false;
    for(unsigned i=0;i<2;++i){
        std::uint32_t raw=0;
        if(!Read(player+W::kHandOffset[i]+0x60,raw)||(raw==item)!=(attached&&native==i))return false;
    }
    const float squared=Dot(velocity,velocity);
    if(!std::isfinite(squared))return false;
    if(squared>ThrowMotion::SpeedLimit*ThrowMotion::SpeedLimit)
        velocity=Scale(velocity,ThrowMotion::SpeedLimit/std::sqrt(squared));
    if(squared<.04f)velocity={};
    // Detach can reset the root to the animation pose. Resolve orientation
    // before changing ownership, preferably from the rendered grip.
    Basis basis;Vec3 position;
    if(releaseBasis&&NativeCameraMath::ValidateBasis(*releaseBasis,.05f))basis=*releaseBasis;
    else if(!WorldPose(gun.id.source.root,basis,position))return false;
    // Set the exact hand free first. Stock Drop's "current gun" fallback
    // would detach the primary when throwing the second of two firearms.
    using Detach=void(__thiscall*)(void*,void*,std::uint32_t);
    if(attached){
        Native<Detach>(0x4d15c0)(Ptr(player),Ptr(player+W::kHandOffset[native]),0);
        if(!Current(inv,gun)||!D::EmptyReceiver(image,player,native,ReadBytes))return false;
    }
    if(Entry(gun,item)){
        Native<Remove>(0x3ddc30)(Ptr(inv.address),Ptr(item));
        if(!Current(inv,gun)||!Entry(gun,0))return false;
    }
    // Spawn the same body as native Drop, at the physical hand. Supply the
    // released basis and retain the game's physics/collision lifecycle.
    using ReleasePose=void(__thiscall*)(void*,const Vec3*,const Basis*,const Vec3*,unsigned);
    using Release=void(__thiscall*)(void*,void*,const Vec3*,const Basis*,const Vec3*,unsigned,unsigned);
    const auto record=gun.type==image+W::kFFWeaponVtableRva?0x2d7ce0:0x46fb10;
    const Vec3 axis=basis.right;
    Native<ReleasePose>(record)(Ptr(item),&hand,&basis,&axis,1);
    if(!Current(inv,gun))return false;
    Native<Release>(0x155520)(Ptr(player),Ptr(item),&hand,&basis,&axis,1,0);
    gun.id.ownerReference=0;
    if(!Current(inv,gun,false))return false;
    physics.Throw(gun,velocity);
    Refresh(player);
    return true;
}
enum class StackResult { Unchanged, Different, Consumed, Stacked };

inline StackResult StackAmmo(std::uintptr_t player,VrInventoryKL2::Item source,
                             VrInventoryKL2::Item pocket,unsigned& moved){
    using namespace Detail;
    moved=0;
    if(!source||!pocket||source==pocket||!Local(player))return StackResult::Unchanged;
    D::Inventory inv;
    Gun donor,receiver;
    Rounds from,to;
    if(!D::CaptureInventory(image,player,ReadBytes,inv)||
       !Capture(inv,source.address,true,donor)||donor.id.reference!=source.reference||
       !Capture(inv,pocket.address,true,receiver)||receiver.id.reference!=pocket.reference||
       donor.id.item==receiver.id.item)return StackResult::Unchanged;
    if(donor.id.source.model!=receiver.id.source.model||donor.row!=receiver.row)return StackResult::Different;
    if(!ammoSetters||!ReadRounds(source.address,from)||!ReadRounds(pocket.address,to)||
       from.loaded+from.reserve>MaxReserve-to.reserve)return StackResult::Unchanged;

    // The native local ammo action takes (donor, selector row). In addition
    // to crediting ammo it plays pickup event 7 and retires the donor. A
    // normal Drop here would register a new, empty Havok pickup instead.
    std::uint8_t persistent=0;
    if(!Read(source.address+0x100,persistent)||persistent)return StackResult::Unchanged;
    unsigned donorHand=2;
    for(unsigned native=0;native<2;++native){
        std::uint32_t raw=0;
        if(!Read(player+W::kHandOffset[native]+0x60,raw))return StackResult::Unchanged;
        if(raw!=source.address)continue;
        if(donorHand<2||!W::HeldBy(image,player,raw,native,ReadBytes))return StackResult::Unchanged;
        donorHand=native;
    }
    // Never change the shared selector under a live donor. It can cause
    // native detach to act on the receiver and leave a retired hand pointer.
    if(donorHand<2){
        const auto native=donorHand;
        using Detach=void(__thiscall*)(void*,void*,std::uint32_t);
        Native<Detach>(0x4d15c0)(Ptr(player),Ptr(player+W::kHandOffset[native]),0);
        if(!D::EmptyReceiver(image,player,native,ReadBytes))return StackResult::Unchanged;
    }
    if(!Current(inv,donor)||!Current(inv,receiver)||!Bind(inv,receiver))return StackResult::Unchanged;
    for(unsigned side=0;side<2;++side){
        std::uint32_t raw=0;
        if(!Read(player+W::kHandOffset[side]+0x60,raw)||raw==source.address)return StackResult::Unchanged;
    }
    Rounds check;
    if(!Current(inv,donor)||!Current(inv,receiver)||!Entry(receiver,pocket.address)||
       !ReadRounds(source.address,check)||!Same(check,from)||
       !ReadRounds(pocket.address,check)||!Same(check,to))return StackResult::Unchanged;
    using Collect=bool(__thiscall*)(void*,void*,void*);
    const bool collected=Native<Collect>(0x24730)(Ptr(player),Ptr(source.address),Ptr(receiver.row));
    // Never touch a retired donor again. The recipient can be capped by
    // stock inventory rules, so reconcile against the pre-pickup total once.
    if(Current(inv,donor))return StackResult::Unchanged;
    Refresh(player);
    if(!collected||!Current(inv,receiver)||!ReadRounds(pocket.address,check))return StackResult::Consumed;
    const unsigned total=from.loaded+from.reserve;
    using Set=void(__thiscall*)(void*,int);
    if(check.loaded!=to.loaded)Native<Set>(L::Standard.reload.setCount)(Ptr(pocket.address),to.loaded);
    if(check.reserve!=to.reserve+total)Native<Set>(L::Standard.reload.setReserve)(Ptr(pocket.address),to.reserve+total);
    if(!ReadRounds(pocket.address,check)||!Same(check,{to.loaded,to.reserve+total}))return StackResult::Consumed;
    moved=total;
    return StackResult::Stacked;
}
} // namespace VrInventoryWorldKL2
