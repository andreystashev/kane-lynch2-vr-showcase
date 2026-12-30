#include "native_pickup_hand_kl2.hpp"
#include "native_dual_kl2_ownership.hpp"
#include "native_dual_kl2_transaction.hpp"
#include "native_dual_kl2_trigger.hpp"
#include "weapon_hands/native_hand_guard.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <functional>
#include <limits>

namespace D=NativeDualKL2Ownership;
namespace W=NativeWeaponKL2Ownership;
unsigned checks=0;
void Check(bool good,const char* what){++checks;if(!good){std::fprintf(stderr,"FAIL %s\n",what);std::exit(1);}}
struct Memory {
    struct Block{std::uintptr_t at;std::vector<unsigned char> bytes;};
    std::vector<Block> blocks;unsigned reads=0;std::uintptr_t fail=0;
    std::function<void(std::uintptr_t)> before;
    void Map(std::uintptr_t at,std::size_t size){blocks.push_back({at,std::vector<unsigned char>(size)});}
    template<class T>void Put(std::uintptr_t at,const T& value){for(auto& b:blocks)if(at>=b.at&&at+sizeof(T)<=b.at+b.bytes.size()){std::memcpy(b.bytes.data()+at-b.at,&value,sizeof(T));return;}Check(false,"fixture mapped write");}
    bool Read(std::uintptr_t at,void* out,std::size_t size){++reads;if(before)before(at);if(at==fail)return false;for(const auto& b:blocks)if(at>=b.at&&at+size<=b.at+b.bytes.size()){std::memcpy(out,b.bytes.data()+at-b.at,size);return true;}return false;}
};
constexpr std::uintptr_t image=0x400000,data=0x10000000,player=0x11000000,inv=0x12000000,entries=0x13000000;
constexpr std::uintptr_t registry=0x14000000,manager=0x15000000,pool=0x16000000,base=0x20000000,gens=0x17000000;
constexpr std::uintptr_t gun[3]={0x30000000,0x31000000,0x32000000},model[3]={0x40000000,0x41000000,0x42000000};
constexpr std::uintptr_t marker[3]={0x50000000,0x51000000,0x52000000},markGeo[3]={0x60000000,0x61000000,0x62000000};
constexpr std::uintptr_t records=0x63000000;
constexpr std::uintptr_t controller=0x18000000;
constexpr std::uint32_t ids[3]={3,7,12};
constexpr std::uint32_t Ref(unsigned slot){return 8u*2u+slot+1;}
Memory Fixture(bool linear=false){
    Memory m;m.Map(image+W::kLocalGameDataRva,4);m.Map(image+D::Ref::ManagerRva,4);m.Map(data,0x1600);
    m.Map(player,0x3000);m.Map(inv,0x20);m.Map(entries,64*16);m.Map(registry,64*4);m.Map(manager,0x20);m.Map(pool,0x20);
    m.Map(base,8*0x1000);m.Map(gens,16);m.Map(records,64*16);m.Map(controller,0x20);m.Map(image+0x7CADEC,0x80);
    m.Map(image+W::kFFWeaponVtableRva,0x400);
    m.Put(image+W::kLocalGameDataRva,std::uint32_t(data));m.Put(data,std::uint32_t(image+W::kGameDataVtableRva));
    m.Put(data+0x898,std::int8_t(0));m.Put(data+0x828,std::uint32_t(player));m.Put(data+0x15B0,std::uint32_t(registry));
    m.Put(player,std::uint32_t(image+W::kPlayerVtableRva));m.Put(player+4,std::uint32_t(base));m.Put(base+0x60,std::uint32_t(player));
    m.Put(player+0xCEC,std::uint32_t(inv));m.Put(inv,std::uint32_t(player));m.Put(inv+4,std::uint8_t(linear));
    m.Put(inv+8,std::uint32_t(entries));m.Put(inv+0xC,std::uint32_t(64));
    m.Put(image+D::Ref::ManagerRva,std::uint32_t(manager));m.Put(manager+0xC,std::uint32_t(pool));
    m.Put(pool+4,std::uint32_t(0x1000));m.Put(pool+8,std::uint32_t(8));m.Put(pool+0xC,std::uint32_t(base));m.Put(pool+0x10,std::uint32_t(gens));
    for(unsigned n=0;n<8;++n)m.Put(gens+n*2,std::uint16_t(2));
    m.Put(image+W::kFFWeaponVtableRva+W::kTargetSetterSlot,std::uint32_t(image+W::kTargetSetterRva));
    m.Put(image+W::kFFWeaponVtableRva+0x340,std::uint32_t(image+W::kFFFireRva));
    m.Put(image+W::kFFWeaponVtableRva+0x254,std::uint32_t(image+W::kAttachmentRva));
    m.Put(player+0x27AC,std::uint32_t(controller));m.Put(controller,std::uint32_t(image+0x7CADEC));
    m.Put(controller+4,std::uint32_t(player));m.Put(controller+0x10,std::uint32_t(gun[0]));m.Put(controller+0x14,std::uint32_t(model[0]));
    m.Put(image+0x7CADEC+8,std::uint32_t(image+0x109BD0));m.Put(image+0x7CADEC+0xC,std::uint32_t(image+0x1202E0));
    for(unsigned i=0;i<3;++i){
        m.Map(gun[i],0x200);m.Map(model[i],0x300);m.Map(marker[i],0x10);m.Map(markGeo[i],0x80);
        m.Put(gun[i],std::uint32_t(image+W::kFFWeaponVtableRva));m.Put(gun[i]+4,std::uint32_t(base+(i+1)*0x1000));
        m.Put(base+(i+1)*0x1000+0x60,std::uint32_t(gun[i]));m.Put(gun[i]+0xC4,std::uint32_t(model[i]));m.Put(gun[i]+0x5C,Ref(0));
        m.Put(model[i],std::uint32_t(image+W::kFFTemplateVtableRva));m.Put(model[i]+0xAC,std::uint32_t(i==1?1:0));
        m.Put(model[i]+0x1A4,std::uint32_t(marker[i]));m.Put(marker[i]+4,std::uint32_t(markGeo[i]));m.Put(markGeo[i]+0x60,std::uint32_t(marker[i]));
        const auto slot=linear?i+1:ids[i];m.Put(entries+slot*16,ids[i]);m.Put(entries+slot*16+8,std::uint32_t(gun[i]));
        m.Put(registry+ids[i]*4,std::uint32_t(records+ids[i]*16));m.Put(records+ids[i]*16,std::uint32_t(model[i]));
        m.Put(records+ids[i]*16+4,ids[i]);m.Put(records+ids[i]*16+8,std::uint32_t(1));
    }
    for(unsigned side=0;side<2;++side){const auto hand=player+W::kHandOffset[side];m.Put(hand,std::uint32_t(image+W::kHandVtableRva));m.Put(hand+0x68,W::kHeldAttacherRole[side]);m.Put(hand+0x64,std::uint8_t(1));}
    m.Put(player+W::kHandOffset[1]+0x60,std::uint32_t(gun[0]));return m;
}
struct NativeFixture {
    Memory& memory;std::vector<unsigned> events;
    bool context=true,reference=true,scene=true,failAttach=false,retireOnDetach=false;
    bool Reference(const D::Item& item){return reference&&item.reference==Ref(1);}
    bool Context(std::uintptr_t at){return context&&at==player;}
    bool Scene(std::uint32_t expected){return scene&&expected==8;}
    void DetachRight(std::uintptr_t at){Check(at==player,"native detach exact player");events.push_back(1);memory.Put(player+W::kHandOffset[1]+0x60,std::uint32_t(0));if(retireOnDetach)memory.Put(gens+2,std::uint16_t(3));}
    void AttachLeft(std::uintptr_t at,std::uintptr_t item){Check(at==player&&item==gun[0],"native attach exact fresh item");events.push_back(2);if(!failAttach)memory.Put(player+W::kHandOffset[0]+0x60,std::uint32_t(item));}
    void DetachLeft(std::uintptr_t at){Check(at==player,"reverse detach exact player");events.push_back(4);memory.Put(player+W::kHandOffset[0]+0x60,std::uint32_t(0));if(retireOnDetach)memory.Put(gens+2,std::uint16_t(3));}
    void AttachRight(std::uintptr_t at,std::uintptr_t item){Check(at==player&&item==gun[0],"reverse attach exact fresh item");events.push_back(5);if(!failAttach)memory.Put(player+W::kHandOffset[1]+0x60,std::uint32_t(item));}
    void InvalidateVisual(){events.push_back(3);}
};

void ReverseAndPickupChecks(){
    {
        namespace G=NativeHandGuardKL2;
        auto m=Fixture();m.Put(player+W::kHandOffset[0]+0x60,std::uint32_t(gun[1]));
        auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};D::Pair pair;
        Check(D::Capture(image,player,read,pair),"guard starts from two actual owned native items");
        const auto expected=pair.inventory;const auto kept=pair.left;
        for(unsigned frame=0;frame<120;++frame){
            Check(G::Decide(expected,kept,pair,0,0,true,false)==G::Decision::KeepLeft,
                "ordinary native clear callback cannot undo an accepted left hold between VR draws");
            Check(G::Decide(expected,kept,pair,1,kept.reference,true,false)==G::Decision::RejectRightReclaim,
                "native reclaim cannot duplicate or pull the held left gun into the right slot");
        }
        Check(G::Decide(expected,kept,pair,1,pair.right.reference,true,false)==G::Decision::Native,
            "unrelated right-hand updates retain their complete native lifecycle");
        Check(G::Decide(expected,kept,pair,0,0,true,true)==G::Decision::Native,
            "explicit reverse hand transfer is allowed to detach its donor");
        Check(G::Decide(expected,kept,pair,0,0,false,false)==G::Decision::Native,
            "authored scene, reload, shield, carry, focus or unknown permission cannot freeze native hands");
        for(unsigned field=0;field<12;++field){auto changed=pair;
            if(field==0)changed.leftHeld=false;if(field==1)++changed.inventory.player;if(field==2)++changed.inventory.address;
            if(field==3)++changed.inventory.entries;if(field==4)++changed.left.item;if(field==5)++changed.left.reference;
            if(field==6)++changed.left.source.root;if(field==7)++changed.left.source.marker;if(field==8)++changed.left.lifetime.generation;
            if(field==9)++changed.left.lifetime.pool;if(field==10)++changed.left.lifetime.manager;if(field==11)++changed.left.ownerReference;
            Check(G::Decide(expected,kept,changed,0,0,true,false)==G::Decision::Native,
                "retired/foreign/reused native item is never kept by an obsolete pin");
        }
    }
    for(unsigned category=0;category<5;++category){
        auto m=Fixture();m.Put(model[0]+0xAC,std::uint32_t(category));
        auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};D::Pair pair;
        Check(D::Capture(image,player,read,pair)==(category<=2),"native inventory includes one-handed Uzi/SMG but not ordinary rifles/machineguns");
        if(category==2){NativeFixture native{m,{}};D::Pair after;
            Check(NativeDualKL2Transaction::MoveRightToLeft(image,player,8,read,native,after)==NativeDualKL2Transaction::MoveResult::Ready&&after.left.category==2,
                "SMG follows the same native owned-hand transaction rather than remaining a visual alias");
        }
    }
    using NativeDualKL2Trigger::UpdateRequested;
    Check(UpdateRequested({true,false},true,false,false,1),"single-shot mode updates on one fresh edge");
    Check(!UpdateRequested({},true,false,true,1),"single-shot mode does not become automatic while held");
    Check(UpdateRequested({true,false},true,false,false,4)&&UpdateRequested({},true,false,true,4)&&
        !UpdateRequested({},true,false,false,4)&&!UpdateRequested({false,true},true,false,true,4),
        "automatic rifle mode 4 follows the offhand trigger and ownership");
    Check(UpdateRequested({true,false},true,false,false,2)&&!UpdateRequested({},true,false,true,2),
          "mode 2 M77 and Hawk use exactly one edge per squeeze");
    Check(!UpdateRequested({},true,false,false,2)&&!UpdateRequested({},false,false,true,2)&&
          !UpdateRequested({},true,true,true,2)&&!UpdateRequested({false,true},true,false,true,2)&&
          !UpdateRequested({true,false},true,false,true,3),"automatic update rejects changed owner, release, carried hold and unknown mode");
    for(unsigned changed=0;changed<2;++changed){
        auto m=Fixture();bool once=false;
        m.before=[&](std::uintptr_t at){if(at==gun[0]&&!once){once=true;
            if(changed==0){m.Put(controller+4,std::uint32_t(0));m.Put(controller+8,std::uint32_t(player));}
            else m.Put(player+0x27AC,std::uint32_t(controller+4));
        }};
        auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};D::Controller context;
        Check(!D::CaptureController(image,player,read,context)&&context.reject==D::ControllerReject::Changed,
            "controller mode/link changing during item proof cannot borrow an earlier tuple's permission");
    }
    for(unsigned side=0;side<2;++side)for(unsigned invalid=0;invalid<3;++invalid){
        auto m=Fixture();const auto target=player+W::kHandOffset[side];
        if(side==1){m.Put(player+W::kHandOffset[1]+0x60,std::uint32_t(0));m.Put(player+W::kHandOffset[0]+0x60,std::uint32_t(gun[0]));}
        if(invalid==0)m.Put(target,std::uint32_t(0));
        if(invalid==1)m.Put(target+0x68,std::uint32_t(99));
        if(invalid==2)m.Put(target+0x60,std::uint32_t(gun[1]));
        auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};NativeFixture native{m,{}};D::Pair after;
        const auto result=side?NativeDualKL2Transaction::MoveLeftToRight(image,player,8,read,native,after):
            NativeDualKL2Transaction::MoveRightToLeft(image,player,8,read,native,after);
        Check(result!=NativeDualKL2Transaction::MoveResult::Ready&&native.events.empty(),"invalid/occupied receiver never detaches the donor gun");
    }
    for(unsigned failure=0;failure<4;++failure){
        auto m=Fixture();m.Put(player+W::kHandOffset[1]+0x60,std::uint32_t(0));m.Put(player+W::kHandOffset[0]+0x60,std::uint32_t(gun[0]));
        auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};NativeFixture native{m,{}};D::Pair after;
        if(failure==1)native.context=false;if(failure==2)native.retireOnDetach=true;if(failure==3)native.failAttach=true;
        const auto result=NativeDualKL2Transaction::MoveLeftToRight(image,player,8,read,native,after);
        if(!failure){
            Check(result==NativeDualKL2Transaction::MoveResult::Ready&&after.rightHeld&&!after.leftHeld&&after.right.item==gun[0],"reverse native transfer restores the same generation-checked item to the right");
            Check(native.events==std::vector<unsigned>({4,3,5,3}),"reverse native detach/invalidate/attach/invalidate callback order");
        }else Check(result!=NativeDualKL2Transaction::MoveResult::Ready,"reverse transfer rejects context loss, retired source and failed attach without pointer rollback");
        if(failure==2)Check(native.events==std::vector<unsigned>({4,3}),"retired item never reaches reverse attach");
    }
    NativePickupHandKL2::State pickup;
    Check(pickup.Step(1,2,3,10,true,2,1000,1000)==2,"pickup observes an existing weapon without commanding it");
    Check(pickup.Step(1,2,3,10,true,0,1020,1020)==2,"left grip queues selection without reassigning the existing weapon");
    Check(pickup.Step(1,2,3,10,true,2,1080,1080)==2,"short grip release does not cancel native pickup animation");
    Check(pickup.Step(1,2,3,11,true,2,1500,1500)==0,"newly equipped weapon consumes the queued left pickup after native animation");
    Check(pickup.Step(1,2,3,12,true,2,1520,1520)==2,"one grip cannot reassign subsequent native equips");
    pickup.Step(1,2,3,12,true,1,1540,1540);pickup.Step(1,2,3,12,true,2,1600,1600);
    Check(pickup.Step(1,2,3,13,true,2,3600,3600)==2,"expired pickup cannot claim an unrelated later equip");
    pickup.Step(1,2,3,13,true,0,3620,3620);
    Check(pickup.Step(1,3,4,14,true,0,3640,3640)==2,"scene/calibration transition consumes carried pickup hold");
    Check(pickup.Step(1,3,4,15,true,0,3660,3660)==2,"held request cannot replay on another weapon after context change");
}

int main(){
    ReverseAndPickupChecks();
    for(bool linear:{false,true}){
        auto m=Fixture(linear);auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};D::Pair p;
        Check(D::Capture(image,player,read,p)&&p.rightHeld&&!p.leftHeld,"real right pistol is inventory-owned");
        Check(p.right.item==gun[0]&&p.right.selection==ids[0]&&p.right.reference==Ref(1),"selection and native reference identify right item");
        Check(D::Find(p.inventory,ids[1])==gun[1]&&D::Find(p.inventory,0)==0&&D::Find(p.inventory,64)==0,"bounded native inventory lookup");
        Check(D::Current(image,p.inventory,p.right,read),"source recheck stays valid");
        m.Put(player+W::kHandOffset[0]+0x60,std::uint32_t(gun[1]));
        Check(D::Capture(image,player,read,p)&&p.rightHeld&&p.leftHeld&&p.left.item!=p.right.item,"two distinct owned pistols qualify");
        m.Put(player+W::kHandOffset[1]+0x60,std::uint32_t(0));
        Check(D::Capture(image,player,read,p)&&p.leftHeld&&!p.rightHeld,"empty right does not erase pinned left");
        m.Put(player+W::kHandOffset[1]+0x60,std::uint32_t(gun[1]));
        Check(!D::Capture(image,player,read,p),"duplicate same item is not dual");
    }
    const auto rejects=[&](auto mutate,const char* name){auto m=Fixture();mutate(m);D::Pair p;p.inventory.player=0x1234;auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};Check(!D::Capture(image,player,read,p),name);Check(p.inventory.player==0x1234,"rejection is transactional");};
    rejects([](Memory& m){m.Put(inv,std::uint32_t(player+4));},"foreign inventory owner");
    rejects([](Memory& m){m.Put(inv+4,std::uint8_t(2));},"unknown map layout");
    for(unsigned bad:{0u,65u,UINT32_MAX})rejects([&](Memory& m){m.Put(inv+0xC,bad);},"hostile inventory count");
    rejects([](Memory& m){m.Put(inv+8,std::uint32_t(0xFFFFF000));},"unreadable map");
    rejects([](Memory& m){m.Put(entries+ids[0]*16+8,std::uint32_t(0));},"held is absent from inventory");
    rejects([](Memory& m){m.Put(entries+ids[2]*16+8,std::uint32_t(gun[0]));},"ambiguous inventory duplicate");
    rejects([](Memory& m){m.Put(registry+ids[0]*4,std::uint32_t(0));},"missing authored registry record");
    rejects([](Memory& m){m.Put(records+ids[0]*16,std::uint32_t(model[1]));},"foreign authored registry model");
    rejects([](Memory& m){m.Put(records+ids[0]*16+4,ids[1]);},"registry selection mismatch");
    for(unsigned bad:{0u,3u,4u,UINT32_MAX})rejects([&](Memory& m){m.Put(records+ids[0]*16+8,bad);},"not native ranged selection");
    for(unsigned bad=3;bad<20;++bad)rejects([&](Memory& m){m.Put(model[0]+0xAC,bad);},"only typed pistol/revolver/SMG family");
    rejects([](Memory& m){m.Put(gun[0]+0x5C,Ref(2));},"foreign item owner reference");
    rejects([](Memory& m){m.Put(gens+2,std::uint16_t(0xFFFF));},"retired reference generation");
    rejects([](Memory& m){m.Put(pool+4,std::uint32_t(0));},"zero pool stride cannot divide");
    rejects([](Memory& m){m.Put(gun[0]+4,std::uint32_t(base+0x1001));},"unaligned native geometry");
    rejects([](Memory& m){m.Put(base+0x1060,std::uint32_t(gun[1]));},"item geometry backlink mismatch");
    rejects([](Memory& m){m.Put(marker[0]+4,std::uint32_t(markGeo[1]));},"marker geometry backlink mismatch");
    rejects([](Memory& m){m.Put(player+W::kHandOffset[1]+0x64,std::uint8_t(0));},"disabled native hand");
    rejects([](Memory& m){m.Put(player+W::kHandOffset[1]+0x68,std::uint32_t(32));},"wrong native hand attachment role");
    rejects([](Memory& m){m.Put(player+W::kHandOffset[0]+0x60,std::uint32_t(gun[2]+4));},"unknown occupied left is never overwritten");
    rejects([](Memory& m){m.fail=entries;},"whole array read failure");
    {
        auto m=Fixture();bool changed=false;m.before=[&](std::uintptr_t at){if(at==inv&&!changed){changed=true;m.Put(inv,std::uint32_t(player+4));}};
        D::Pair p;auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};Check(!D::Capture(image,player,read,p),"inventory owner race closes transaction");
    }
    {
        auto m=Fixture();auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};D::Pair p;Check(D::Capture(image,player,read,p),"capture before retirement");
        m.Put(gens+2,std::uint16_t(3));Check(!D::Current(image,p.inventory,p.right,read),"same pointer with new reference generation cannot retain permission");
        m.Put(gens+2,std::uint16_t(2));m.Put(entries+ids[0]*16+8,std::uint32_t(gun[2]));Check(!D::Current(image,p.inventory,p.right,read),"inventory removal closes fresh source check");
    }
    {
        auto m=Fixture();m.Put(player+W::kHandOffset[0]+0x60,std::uint32_t(gun[1]));
        auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};D::Pair expected,fresh;D::Controller context;
        Check(D::Capture(image,player,read,expected)&&D::CaptureController(image,player,read,context),"pause boundary starts with full owned pair and controller");
        Check(D::Capture(image,player,read,fresh)&&NativeDualKL2Transaction::RebindOwnedLeft(expected.inventory,expected.left,fresh,context),"fresh same native pair survives an input epoch change without re-equipping");
        Check(expected.left.lifetime.manager==manager&&expected.left.lifetime.pool==pool&&expected.left.lifetime.base==base&&
              expected.left.lifetime.generations==gens&&expected.left.lifetime.stride==0x1000&&expected.left.lifetime.count==8&&
              expected.left.lifetime.index==2&&expected.left.lifetime.generation==2,"captured lifetime includes full pool identity using existing reads");
        for(unsigned field=0;field<22;++field){auto p=fresh;auto c=context;
            if(field==0)p.leftHeld=false;if(field==1)++p.inventory.player;if(field==2)++p.inventory.address;
            if(field==3)++p.inventory.entries;if(field==4)++p.inventory.registry;if(field==5)--p.inventory.count;if(field==6)p.inventory.linear=1;
            if(field==7)++p.left.reference;if(field==8)++p.left.selection;if(field==9)++p.left.source.marker;
            if(field==10)++p.left.lifetime.manager;if(field==11)++p.left.lifetime.pool;if(field==12)++p.left.lifetime.base;
            if(field==13)++p.left.lifetime.generations;if(field==14)++p.left.lifetime.stride;if(field==15)++p.left.lifetime.count;
            if(field==16)++p.left.lifetime.index;if(field==17)++p.left.lifetime.generation;
            if(field==18)c.qualified=false;if(field==19)++c.owner;if(field==20)c.item=p.left.item;if(field==21)++c.model;
            Check(!NativeDualKL2Transaction::RebindOwnedLeft(expected.inventory,expected.left,p,c),"changed inventory/source/lifetime/controller cannot rebind after pause or level transition");
        }
        m.Put(player+W::kHandOffset[1]+0x60,std::uint32_t(0));m.Put(controller+0x10,std::uint32_t(gun[1]));m.Put(controller+0x14,std::uint32_t(model[1]));
        Check(D::Capture(image,player,read,fresh)&&D::CaptureController(image,player,read,context)&&
              NativeDualKL2Transaction::RebindOwnedLeft(expected.inventory,expected.left,fresh,context),"actual LEFT-only pair resumes only with its exact current controller");
        constexpr std::uintptr_t otherManager=0x19000000;m.Map(otherManager,0x20);m.Put(otherManager+0xC,std::uint32_t(pool));
        m.Put(image+D::Ref::ManagerRva,std::uint32_t(otherManager));
        Check(D::Capture(image,player,read,fresh)&&fresh.left.reference==expected.left.reference&&fresh.left.item==expected.left.item,
              "a new lifetime manager can reuse the same pointer and numeric reference");
        Check(!NativeDualKL2Transaction::RebindOwnedLeft(expected.inventory,expected.left,fresh,context)&&
              !D::Current(image,expected.inventory,expected.left,read),"identical pointers/encoded reference from a different lifetime manager never retain ownership permission");
        m.fail=entries;D::Pair unavailable;
        Check(!D::Capture(image,player,read,unavailable),"missing inventory at resume cannot supply fresh ownership proof");
    }
    {
        auto m=Fixture();auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};NativeFixture native{m,{}};D::Pair after;
        Check(NativeDualKL2Transaction::MoveRightToLeft(image,player,8,read,native,after)==NativeDualKL2Transaction::MoveResult::Ready,"real left transaction invokes native callbacks");
        Check(native.events==std::vector<unsigned>({1,3,2,3}),"detach then retire old solve then native attach then retire alias");
        Check(after.leftHeld&&!after.rightHeld&&after.left.reference==Ref(1)&&D::Current(image,after.inventory,after.left,read),"native left preserves inventory identity/reference");
        D::Pair output=after;
        Check(NativeDualKL2Transaction::MoveRightToLeft(image,player,8,read,native,output)==NativeDualKL2Transaction::MoveResult::Inventory,"occupied left cannot be overwritten");
        Check(native.events.size()==4,"rejected transfer executes no native callback");
    }
    for(unsigned gate=0;gate<5;++gate){
        auto m=Fixture();auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};NativeFixture native{m,{}};D::Pair after;
        if(gate==0)native.context=false;if(gate==1)native.reference=false;if(gate==2)native.scene=false;
        if(gate==3)native.retireOnDetach=true;if(gate==4)native.failAttach=true;
        const auto result=NativeDualKL2Transaction::MoveRightToLeft(image,player,8,read,native,after);
        Check(result!=NativeDualKL2Transaction::MoveResult::Ready,"changed native proof cannot succeed");
        Check(gate<3?native.events.empty():gate==3?native.events==std::vector<unsigned>({1,3}):native.events==std::vector<unsigned>({1,3,2,3}),"context rejection/retired source/postcondition callback boundaries");
        Check(!after.inventory.player,"failed move never publishes a successful pair");
    }
    {
        auto m=Fixture();m.Put(player+W::kHandOffset[0]+0x60,std::uint32_t(gun[1]));
        auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};D::Pair before;Check(D::Capture(image,player,read,before),"right-route fixture");
        NativeDualKL2Transaction::Route route{true,player,gun[0],gun[2],before.left,8};std::uintptr_t item=0;unsigned side=2;
        Check(NativeDualKL2Transaction::RightOnly(route,player,8,before,item,side)&&item==gun[0]&&side==1,"first clear receiver sees old RIGHT");
        m.Put(player+W::kHandOffset[1]+0x60,std::uint32_t(0));D::Pair empty;Check(D::Capture(image,player,read,empty),"clear receiver committed right empty");
        Check(NativeDualKL2Transaction::RightOnly(route,player,8,empty,item,side)&&!item&&side==1,"second receiver sees fresh EMPTY right rather than cached old right/left fallback");
        m.Put(player+W::kHandOffset[1]+0x60,std::uint32_t(gun[2]));D::Pair next;Check(D::Capture(image,player,read,next),"native next right attach");
        Check(NativeDualKL2Transaction::RightOnly(route,player,8,next,item,side)&&item==gun[2]&&side==1&&D::Same(next.left,before.left),"new RIGHT and pinned LEFT remain distinct");
        for(unsigned bad=0;bad<6;++bad){auto test=next;auto scope=route;auto owner=player;std::uint32_t scene=8;
            if(bad==0)scope.active=false;if(bad==1)owner=player+4;if(bad==2)scene=9;if(bad==3)test.left.reference++;
            if(bad==4)test.right.item=gun[1];if(bad==5)test.leftHeld=false;
            Check(!NativeDualKL2Transaction::RightOnly(scope,owner,scene,test,item,side),"foreign/context/source route rejects");
        }
    }
    {
        auto m=Fixture();auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};D::Controller context;
        Check(D::CaptureController(image,player,read,context)&&context.item==gun[0]&&context.model==model[0],"exact normal firearm controller qualifies");
        Check(context.qualified&&context.reject==D::ControllerReject::None&&context.owner==player,"qualified controller retains bounded source diagnostic");
        m.Put(controller+4,std::uint32_t(0));m.Put(controller+8,std::uint32_t(player));
        Check(D::CaptureController(image,player,read,context)&&context.qualified&&D::OwnedController(context,player),
            "actual 060 controller with null primary and local alternate owner follows the pinned native fallback");
        m.Put(controller+8,std::uint32_t(player+4));
        Check(!D::CaptureController(image,player,read,context),"foreign alternate controller owner cannot authorize native commands");
        m.Put(controller+8,std::uint32_t(0));
        Check(!D::CaptureController(image,player,read,context),"missing both native owners fails closed");
        m.Put(controller+4,std::uint32_t(player+4));Check(!D::CaptureController(image,player,read,context),"foreign controller owner");
        Check(!context.qualified&&context.reject==D::ControllerReject::Owner&&context.owner==player+4&&context.item==gun[0],"rejected owner is preserved without qualifying");
        m.Put(controller+4,std::uint32_t(player));m.Put(controller+8,std::uint32_t(player));Check(!D::CaptureController(image,player,read,context),"two populated owner branches are ambiguous and rejected");
        m.Put(controller+8,std::uint32_t(0));m.Put(controller+0x14,std::uint32_t(model[1]));Check(!D::CaptureController(image,player,read,context),"controller template must match item");
        m.Put(controller+0x14,std::uint32_t(model[0]));m.Put(image+0x7CADEC+0xC,std::uint32_t(image+0x109BD0));Check(!D::CaptureController(image,player,read,context),"unknown deactivate implementation cannot promise left preservation");
        Check(context.reject==D::ControllerReject::Deactivate&&context.address==controller,"method failure diagnostic is specific");
        m.Put(controller,std::uint32_t(0x6A123456));const auto before=m.reads;
        Check(!D::CaptureController(image,player,read,context)&&context.reject==D::ControllerReject::Type&&context.vtable==0x6A123456,"unknown controller VT remains raw rejected telemetry");
        Check(m.reads-before==2,"partial controller telemetry introduces no additional reads or foreign method dereference");
        m.Put(controller,std::uint32_t(image+0x7CADEC));m.Put(image+0x7CADEC+0xC,std::uint32_t(image+0x1202E0));
        unsigned sourceReads=0;m.before=[&](std::uintptr_t at){if(at==player+0x27AC&&++sourceReads==2)m.Put(player+0x27AC,std::uint32_t(controller+4));};
        Check(!D::CaptureController(image,player,read,context)&&context.reject==D::ControllerReject::Changed&&!context.qualified&&context.address==controller,"last source recheck retains failed tuple and specific reason");
    }
    {
        auto m=Fixture();auto read=[&](std::uintptr_t a,void* b,std::size_t n){return m.Read(a,b,n);};std::uintptr_t current=1;
        Check(D::GameAction(image,player,false,read,current)&&!current,"null native manager means action0");
        Check(!D::GameAction(image,player,true,read,current),"null manager cannot authorize ChangeWeapon");
        constexpr std::uintptr_t managerAt=0x69000000,action=0x6A000000,idleVt=0x6B000000;
        m.Map(managerAt,0x10);m.Map(action,0x20);m.Map(idleVt,0x10);m.Map(image+0x7B5460,0x40);
        m.Put(player+0x19C,std::uint32_t(managerAt));
        Check(D::GameAction(image,player,false,read,current)&&!current,"null manager action is native action0");
        m.Put(managerAt+4,std::uint32_t(action));m.Put(action,std::uint32_t(idleVt));m.Put(idleVt+4,std::uint32_t(image+0x562850));m.Put(action+8,std::uint32_t(player));
        Check(D::GameAction(image,player,false,read,current)&&current==action,"positively owned native actionid0 qualifies even when object is nonnull");
        m.Put(action+4,std::uint32_t(0xD));Check(!D::GameAction(image,player,false,read,current),"native reload action is not idle");
        m.Put(action+4,std::uint32_t(0));m.Put(action+8,std::uint32_t(player+4));Check(!D::GameAction(image,player,false,read,current),"foreign idle action owner rejects");
        m.Put(action+8,std::uint32_t(player));m.Put(idleVt+4,std::uint32_t(image+0x1234));Check(!D::GameAction(image,player,false,read,current),"unknown action getter cannot manufacture action0");
        m.Put(action,std::uint32_t(image+0x7B5460));m.Put(image+0x7B5464,std::uint32_t(image+0x562850));m.Put(action+4,std::uint32_t(0x2F));
        Check(D::GameAction(image,player,true,read,current)&&current==action,"exact owned ChangeWeapon action qualifies");
        Check(!D::GameAction(image,player,false,read,current),"ChangeWeapon cannot permit a left Fire");
    }
    namespace T=NativeDualKL2Trigger;
    const T::Key key{player,gun[0],base+0x1000,model[0],marker[0],markGeo[0],Ref(1),8,7};
    {
        T::GameplayEpochGate gate;T::State trigger;
        const auto step=[&](std::uint32_t epoch,bool active,std::uint32_t activation,bool visual,
                            std::uint32_t visualTick,std::uint32_t inputTick,float value,std::uint32_t now){
            const auto permission=gate.Step(epoch,active,activation,visual,visualTick,inputTick,value,inputTick);
            const bool release=permission.reset&&trigger.nativeDown;
            if(permission.reset)trigger={};
            auto command=trigger.Step(key,value,permission.allow,now);command.release=command.release||release;return command;
        };
        Check(!step(2,true,100,true,110,110,0,110).press&&!gate.waitingRelease,"fresh post-activation physical release arms the first epoch");
        Check(step(2,true,100,true,120,120,1,120).press,"ordinary new edge fires after a fresh release");
        // Worker observed false(epoch3) then true(epoch4), while simulation
        // did not run. A stale released sample must not rearm this epoch.
        const auto lost=step(4,true,200,true,190,190,0,205);
        Check(lost.release&&!lost.press&&gate.waitingRelease,"missed false/true simulation ticks still release old native trigger and consume carried input");
        Check(!step(4,true,200,true,210,190,0,210).press&&gate.waitingRelease,"new draw containing an old released controller sample cannot rearm");
        Check(!step(4,true,200,true,210,200,0,210).press&&gate.waitingRelease,"equal coarse DWORD timestamp is not proof of post-focus physical release");
        Check(!step(4,true,200,true,220,220,.8f,220).press&&gate.waitingRelease,"fresh carried left trigger remains blocked after focus returns");
        Check(!step(4,true,200,true,230,230,0,230).press&&!gate.waitingRelease,"actual post-focus release rearms without firing");
        Check(step(4,true,200,true,240,240,.8f,240).press,"only a new post-focus trigger edge requests a shot");
        Check(step(5,false,200,false,0,0,.8f,250).release&&gate.waitingRelease,"observed inactive gameplay releases immediately");
        Check(!step(6,true,260,true,270,270,.8f,270).press&&gate.waitingRelease,"reactivation cannot inherit a held trigger");
        Check(!step(6,true,260,false,0,0,0,280).press&&gate.waitingRelease,"missing visual input is never a physical release");
        Check(!step(6,true,260,true,290,290,std::numeric_limits<float>::quiet_NaN(),290).press&&gate.waitingRelease,"nonfinite post-focus input cannot arm");
        for(float invalid:{-1.f,1.1f})Check(!gate.Step(6,true,260,true,300,300,invalid,300).allow&&gate.waitingRelease,"out-of-range post-focus input cannot arm");
    }
    {
        T::GameplayEpochGate gate;
        Check(!gate.Step(2,true,0xFFFFFFF0u,true,0xFFFFFFE0u,0xFFFFFFE0u,0,0xFFFFFFE0u).allow,"pre-activation sample before tick wrap rejects");
        Check(gate.Step(2,true,0xFFFFFFF0u,true,0x10u,0x10u,0,0x10u).allow&&!gate.waitingRelease,"post-activation release after DWORD wrap qualifies");
    }
    {
        const T::FilteredInput pressed{true,true,1000},released{true,false,1000};
        Check(T::Fresh(pressed,1100)&&!T::Fresh(pressed,1101),"host-filtered input has a bounded 100ms lifetime");
        Check(T::Value(pressed,1010)==1&&T::Value(released,1010)==0,"native latch consumes only filtered host intent");
        Check(std::isnan(T::Value({false,false,1000},1010))&&std::isnan(T::Value(pressed,1101)),"invalid/stale host intent is unknown rather than a physical release");
        Check(T::SamePressed(pressed,pressed,1010),"same current filtered press survives native transaction recheck");
        for(unsigned mutation=0;mutation<5;++mutation){auto next=pressed;
            if(mutation==0)next.valid=false;if(mutation==1)next.pressed=false;if(mutation==2)++next.tick;
            if(mutation==3)--next.tick;if(mutation==4)next.tick=1200;
            Check(!T::SamePressed(pressed,next,1010),"menu/calibration/release/new publication cannot replace the original native fire intent mid-transaction");
        }
        Check(!T::SamePressed(released,released,1010)&&!T::SamePressed(pressed,pressed,1101),"released or expired intent can never authorize trigger/bf140");
        T::GameplayEpochGate gate;
        Check(!gate.Step(2,true,2000,true,2020,2020,0,1990).allow&&gate.waitingRelease,"new visual with old filtered released intent cannot rearm after activation");
        Check(!gate.Step(2,true,2000,true,2020,2020,0,2000).allow&&gate.waitingRelease,"same coarse timestamp filtered intent is not a post-activation release");
        Check(!gate.Step(2,true,2000,true,2020,1990,0,2020).allow&&gate.waitingRelease,"new host intent cannot substitute for stale paired controller tracking");
        Check(gate.Step(2,true,2000,true,2030,2030,0,2030).allow,"fresh filtered release plus fresh paired visual rearms the epoch");
        T::State trigger;trigger.Step(key,0,true,3000);
        // Calibration suppresses LT even while physical trigger is held.
        Check(!trigger.Step(key,T::Value({true,false,3010},3010),true,3010).press,"filtered calibration suppression does not become raw LT fire");
        Check(!trigger.Step(key,T::Value({true,false,3020},3020),true,3020).press,"mapper-carried LT block remains released to native firing");
        Check(trigger.Step(key,T::Value({true,true,3030},3030),true,3030).press,"new mapper-approved post-calibration edge can fire");
        Check(trigger.Step(key,T::Value({true,false,3040},3040),true,3040).release,"menu/calibration suppression releases an already requested native trigger");
    }
    {
        T::State trigger;
        Check(!trigger.Step(key,1,true,1000).press,"held trigger at dual entry is consumed");
        for(unsigned i=1;i<6;++i)Check(!trigger.Step(key,1,true,1000+i*20).press,"carried hold cannot cause an accidental left shot");
        Check(!trigger.Step(key,0,true,1140).press,"release arms a fresh trigger");
        Check(trigger.Step(key,1,true,1160).press,"one new physical edge requests one left shot");
        for(unsigned i=1;i<9;++i)Check(!trigger.Step(key,1,true,1160+i*15).press,"held pistol trigger cannot generate repeated native commands");
        Check(trigger.Step(key,0,true,1300).release,"physical release sends native trigger up");
        Check(trigger.Step(key,1,true,1320).press,"independent second rising edge works");
        Check(trigger.Step(key,1,false,1340).release,"menu/focus/native eligibility loss releases owned trigger");
        Check(!trigger.Step(key,1,true,1360).press,"return from menu while held cannot fire");
        trigger.Step(key,0,true,1380);Check(trigger.Step(key,1,true,1400).press,"released post-menu trigger rearms");
    }
    for(unsigned field=0;field<9;++field){
        T::State trigger;trigger.Step(key,0,true,100);Check(trigger.Step(key,1,true,120).press,"context mutation starts with requested native trigger");
        auto next=key;
        if(field==0)++next.player;if(field==1)++next.item;if(field==2)++next.root;if(field==3)++next.model;
        if(field==4)++next.marker;if(field==5)++next.markerGeometry;if(field==6)++next.itemReference;
        if(field==7)++next.scene;if(field==8)++next.recenterAck;
        const auto changed=trigger.Step(next,1,true,140);Check(changed.release&&!changed.press,"source/owner/scene/recenter transition releases and consumes hold");
        Check(!trigger.Step(next,1,true,160).press,"changed key cannot inherit armed trigger");
        trigger.Step(next,0,true,180);Check(trigger.Step(next,1,true,200).press,"fresh post-change edge rearms");
    }
    {
        T::State trigger;trigger.Step(key,0,true,100);trigger.Step(key,1,true,120);
        Check(trigger.Step(key,std::numeric_limits<float>::quiet_NaN(),false,140).release,"unknown tracking releases native trigger");
        Check(!trigger.Step(key,1,true,160).press,"NaN tracking did not manufacture a physical release");
        trigger.Step(key,0,true,180);trigger.Step(key,1,true,200);
        Check(trigger.Step(key,1,true,1000).release,"tracking gap releases old owned command");
        Check(!trigger.Step(key,1,true,1020).press,"freshness gap consumes carried hold");
    }
    std::printf("native dual ownership: %u checks PASS\n",checks);
}
