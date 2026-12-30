// Standard-profile read-only PE check and native-layout x86 callback fixture.
// No game process, renderer, or headset. The only executed native methods are
// the fixture's own functions in this program.
#define WIN32_LEAN_AND_MEAN
#define KL2_INVENTORY_WORLD_TEST
#include "vr_inventory_world_kl2.hpp"
#include "native_throwable_kl2_ownership.hpp"
#include "physical_reload_runtime_kl2.hpp"
#include <cstdio>
#include <cstdlib>

namespace V=VrInventoryWorldKL2;
namespace T=VrInventoryWorldKL2::Detail;
namespace D=NativeDualKL2Ownership;
namespace W=NativeWeaponKL2Ownership;
using V::Vec3;
using V::Basis;
namespace {
using Addr=std::uintptr_t;
unsigned checks=0;
void Check(bool success,const char* why){
    ++checks;if(success)return;
    std::fprintf(stderr,"FAIL %s\n",why);std::exit(1);
}
void Verify(const char* file){
    auto f=CreateFileA(file,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    Check(f!=INVALID_HANDLE_VALUE,"open KL2 EXE");
    auto map=CreateFileMappingA(f,nullptr,PAGE_READONLY|SEC_IMAGE_NO_EXECUTE,0,0,nullptr);
    Check(map!=nullptr,"read-only PE mapping");
    auto data=static_cast<const unsigned char*>(MapViewOfFile(map,FILE_MAP_READ,0,0,0));
    Check(data!=nullptr,"map profile");
    const auto read=[data](unsigned rva,void* out,std::size_t n){
        if(rva>0x880000||n>0x880000-rva)return false;
        std::memcpy(out,data+rva,n);return true;
    };
    Check(NativeThrowableKL2Ownership::Sites(read,0x400000,Kl2NativeStartLayout::Standard.throwable),"standard portable item attachment and release");
    Check(NativeThrowableKL2Ownership::DirectSites(read),"standard instant portable item pickup and throw");
    Check(T::ImpactSites(0x400000,read),"standard HitByPhysicsObject call and argument layout");
    for(auto changed:{0xcbbf0u,0x1891f0u,0x189356u,0x205337u,0xeca40u,0x372c60u,0x372d2au,0x372e49u,0x2db900u}){
        const auto bad=[&](unsigned rva,void* out,std::size_t n){
            if(!read(rva,out,n))return false;
            if(rva==changed)*static_cast<unsigned char*>(out)^=1;return true;
        };
        Check(!T::ImpactSites(0x400000,bad),"changed impact site rejected");
    }
    Check(T::AmmoListSites(0x400000,read),"standard original selector compatibility lookup");
    Check(VrActionGunsKL2::Sites(0x400000,read),"original Y weapon arrays, item and ownership checks");
    Check(T::Sites(0x400000,read),"standard inventory/owner/drop profile");
    Check(NativeReloadKL2Profile::AmmoSites(read,0x400000,Kl2NativeStartLayout::Standard),
          "standard encoded count and reserve setters");
    for(auto changed:{0x24730u,0x2477du,0x247e2u,0x3982d0u,0x4aad03u,0x3ddc56u,0x249254u,0x155520u,0x1555a9u,0x2f1a6fu,0x6068c0u}){
        const auto bad=[&](unsigned rva,void* out,std::size_t n){
            if(!read(rva,out,n))return false;
            if(rva==changed)*static_cast<unsigned char*>(out)^=1;return true;
        };
        Check(!T::Sites(0x400000,bad),"reject damaged profile");
    }
    UnmapViewOfFile(data);CloseHandle(map);CloseHandle(f);
}

Addr base=0,data=0,player=0,inv=0,entries=0,reg=0,roots=0,generations=0,phys=0,body=0,controller=0;
bool permit=true,wrongBody=false,failure=false,hideAfterPose=false;
unsigned adds=0,removes=0,throws=0,unstows=0;
Vec3 lastVelocity;
bool rack=false,moveRack=false;
Addr Gun(unsigned j){return base+0x20000+0x400*j;}
Addr Model(unsigned j){return base+0x40000+0x400*(j<2?j:2);}
Addr Root(unsigned j){return roots+0x100*(1+j);}
Addr Hand(unsigned s){return player+W::kHandOffset[s];}
Addr Slot(unsigned s){return entries+16*s+8;}
template<class U>void Put(Addr p,U value){std::memcpy(T::Ptr(p),&value,sizeof(value));}
Addr Get(Addr p){Addr n=0;Check(T::Read(p,n),"fixture pointer field");return n;}
Addr To(void* a){return reinterpret_cast<Addr>(a);}
void Hold(unsigned side,Addr item){
    Put(Hand(side)+0x60,item);Put(Hand(side)+0x64,unsigned(!!item));
}
Addr Row(Addr item){
    for(unsigned j=1;j<=3;++j)if(Get(Get(reg+j*4))==Get(item+0xc4))return Slot(j);
    Check(false,"registered item");return 0;
}
void __thiscall GetPose(void* root,Basis* b,Vec3* p){
    *b=Basis{};Check(T::Read(To(root)+0x24,*p),"read world pose");
    if(rack&&To(root)==Root(2)){
        p->x+=500.f;b->forward.z*=1.25f;
        if(moveRack)Put(To(root)+0x24,Vec3{100,0,0});
    }
    if(hideAfterPose)Put(To(root)+0x3c,0x200400u);
}
int __thiscall Add(void* owner,void* item){
    auto row=Row(To(item));
    Check(To(owner)==inv&&!Get(row),"never insert into an occupied row");
    ++adds;if(failure){failure=false;return -1;}Put(row,To(item));return 1;
}
void __thiscall Remove(void* owner,void* item){
    auto row=Row(To(item));Check(To(owner)==inv&&Get(row)==To(item),"remove exact native object only");
    ++removes;Put(row,0u);
}
unsigned __thiscall Take(void* item,unsigned ref,void* scene,unsigned a,unsigned b){
    Check(ref==1&&To(scene)==base+0x4400&&a==1&&b==1&&!Get(To(item)+0x5c),"take world item by reference");
    Put(To(item)+0x5c,ref);return 0;
}
void* __thiscall Unstow(void* actor){
    Check(To(actor)==player&&Get(player+0xbc8)==3,"unstow matched reference");
    ++unstows;Put(player+0xbc8,0u);return T::Ptr(Gun(1));
}
void __thiscall Detach(void* actor,void* hand,unsigned zero){
    Check(To(actor)==player&&zero==0&&(To(hand)==Hand(0)||To(hand)==Hand(1)),"detach only exact hand");
    Hold(To(hand)==Hand(1),0);
}
void __thiscall Update(void* actor){
    Check(To(actor)==player,"rebuild owned controller");
    Addr item=Get(Hand(1)+0x60);if(!item)item=Get(Hand(0)+0x60);
    Put(player+0x27ac,item?controller:0);
    if(item){Put(controller+16,item);Put(controller+20,Get(item+0xc4));}
}
void __thiscall Flags(void* actor){Check(To(actor)==player,"update player flags");}
void __thiscall Record(void* item,const Vec3* hand,const Basis* b,const Vec3*,unsigned one){
    Check(Get(To(item)+0x5c)==1&&Finite(*hand)&&ValidateBasis(*b)&&one==1,"publish valid release pose");
}
void __thiscall Release(void* itemOwner,void* item,const Vec3* hand,const Basis*,const Vec3*,unsigned a,unsigned b){
    Check(To(itemOwner)==player&&a==1&&b==0&&Get(To(item)+0x5c)==1,"release into the native world");
    const auto root=Get(To(item)+4);Put(root+0x24,*hand);Put(To(item)+0x5c,0u);
    auto index=Get(phys+0x11064),rec=phys+0xd504+index*60;
    Put(rec,body);Put(rec+16,To(item));Put(body+0xc,wrongBody?Root(1):root);
    Put(phys+0x11064,(index+1)%200);
}
void __thiscall Group(void* managerArg,void* target,unsigned group,unsigned refresh){
    Check(To(managerArg)==phys&&To(target)==body&&refresh==1,"native collision filter dispatch");
    Put(body+0x2c,(Get(body+0x2c)&0xffff03ffu)|(group<<10));
}
void __thiscall Wake(void* target){Check(To(target)==body,"wake the owned body");}
void __thiscall Speed(void* target,const float* v){
    Check(To(target)==body+0xa0&&v[3]==0,"linear velocity applied to the dropped weapon motion");
    ++throws;lastVelocity={v[0],v[1],v[2]};
}
void __thiscall SetCount(void* item,int count){Put(To(item)+0xdc,unsigned(count)^T::AmmoKey);}
void __thiscall SetReserve(void* item,int reserve){Put(To(item)+0xe0,unsigned(reserve)^T::AmmoKey);}
void Fixture(bool linear){
    std::memset(T::Ptr(base),0,0x1300000);T::image=base;T::ammoSetters=true;
    permit=true;wrongBody=failure=false;adds=removes=throws=unstows=0;
    data=base+0x1000;player=base+0x5000;inv=base+0x9000;entries=base+0xa000;
    reg=base+0xb000;roots=base+0xc000;generations=base+0xe000;phys=base+0x60000;body=base+0x80000;
    controller=base+0x9800;auto manager=base+0xd000,pool=base+0xd100;
    Put(base+W::kLocalGameDataRva,data);Put(data,base+W::kGameDataVtableRva);
    Put(data+0x828,player);Put(data+0x15b0,reg);Put(player,base+W::kPlayerVtableRva);
    Put(player+4,roots);Put(roots+0x60,player);Put(roots+0x50,base+0x4000);Put(base+0x4060,base+0x4400);
    Put(player+0xcec,inv);Put(inv,player);Put(inv+4,unsigned(linear));Put(inv+8,entries);Put(inv+12,64u);
    Put(base+D::Ref::ManagerRva,manager);Put(manager+12,pool);Put(pool+4,0x100u);Put(pool+8,8u);
    Put(pool+12,roots);Put(pool+16,generations);Put(base+0x9d2640,base+0x30000);
    Put(base+0x300ac,base+0x31000);Put(base+0x362cc,phys);Put(phys+0x11064,199u);
    Put(body,base+0x7e98a4);Put(body+0xa0,base+0x7e9514);Put(base+0x7e9514+0x3c,base+0x6068c0);
    Put(controller,base+0x7cadec);Put(controller+8,player);Put(base+0x7cadec+8,base+0x109bd0);Put(base+0x7cadec+12,base+0x1202e0);
    for(unsigned s:{0u,1u}){Put(Hand(s),base+W::kHandVtableRva);Put(Hand(s)+0x68,W::kHeldAttacherRole[s]);}
    const auto vt=base+W::kFFWeaponVtableRva;
    Put(vt+0x2fc,base+Kl2NativeStartLayout::Standard.reload.getCount);
    Put(vt+W::kTargetSetterSlot,base+W::kTargetSetterRva);Put(vt+0x340,base+W::kFFFireRva);Put(vt+0x254,base+W::kAttachmentRva);
    for(unsigned j=0;j<4;++j){
        const auto at=Gun(j),root=Root(j),model=Model(j),marker=model+0x280,geom=model+0x2a0;
        const unsigned selection=(j<2?j:2)+1,record=reg+0x400+16*selection;
        Put(root+0x60,at);Put(root+0x50,base+0x4000);Put(root+0x24,Vec3{float(j*200+100),0,0});
        Put(at,vt);Put(at+4,root);Put(at+0xc4,model);Put(at+0x5c,unsigned(j<2));Put(at+0x50,1u);
        Put(model,base+W::kFFTemplateVtableRva);Put(model+0xac,j<2?0u:4u);Put(model+0x1a4,marker);
        Put(marker+4,geom);Put(geom+0x60,marker);Put(reg+selection*4,record);Put(record,model);Put(record+4,selection);
        Put(record+8,1u);Put(Slot(selection)-8,selection);Put(Slot(selection)+4,record);Put(at+0xdc,j+11);Put(at+0xe0,j+41);
    }
    Put(Slot(1),Gun(0));Put(Slot(2),Gun(1));Hold(1,Gun(0));Put(player+0xbc8,3u);
    Put(data+0x1648,2u);Put(data+0x164c,Gun(2));Put(data+0x1650,Gun(3));
}
bool __thiscall Collect(void* actor,void* donor,void* row){
    const auto src=To(donor),dst=Get(To(row)+8);
    Check(To(actor)==player&&dst==Gun(2)&&src==Gun(3)&&Get(Hand(0)+0x60)!=src&&
          Get(Hand(1)+0x60)!=src,"pickup consumes only a detached donor");
    T::Rounds ammo;
    Check(T::ReadRounds(src,ammo),"native donor has valid ammo");
    // Emulate native cap to verify reconciliation cannot double-credit.
    SetReserve(T::Ptr(dst),50);
    Put(src+0x5c,0u);Put(src+0x50,2u);
    return true;
}
void StreamPairChecks(bool linear){
    for (unsigned hand : {0u,1u}) {
        Fixture(linear);
        Addr at=0;
        Check(V::Pickup(player,hand,{700,0,0},100,false,at)&&at==Gun(3),"draw duplicate before transition");
        Check(V::Pickup(player,1-hand,{500,0,0},100,false,at)&&at==Gun(2),"draw sibling before transition");
        Hold(hand,Gun(3));Hold(1-hand,Gun(2));
        const VrInventoryKL2::Item lost{Gun(3),5},sibling{Gun(2),4};
        SetCount(T::Ptr(lost.address),5);SetReserve(T::Ptr(lost.address),31);
        SetCount(T::Ptr(sibling.address),7);SetReserve(T::Ptr(sibling.address),43);
        Check(V::Select(player,Gun(2)),"stream keeps one selection");
        const auto oldAdds=adds,oldRemoves=removes;
        if(!hand){
            Check(V::Select(player,Gun(3),sibling)&&Get(Slot(3))==Gun(2)&&adds==oldAdds&&removes==oldRemoves,
                  "offhand twin never removes either item from the primary selector");
            Check(!V::Select(player,Gun(3),{Gun(2),99}),"refuse stale row leader");
        }
        const VrInventoryKL2::Item pair[]={lost,sibling};
        VrWeaponDrawsKL2::MarkHand(1,{sibling,player,Root(2),100,200});
        Check(VrWeaponDrawsKL2::Drawn(player,100,300,pair)==2,"one visible twin is not proof for both");
        Check(!VrWeaponDrawsKL2::Drawn(player,101,300,pair)&&!VrWeaponDrawsKL2::Drawn(player,100,800,pair),
              "old scene or old wrist mesh cannot hide a missing attachment");
        Put(Hand(hand)+0x64,0u);
        Check(V::DisabledLink(player,hand,lost)&&!V::DisabledLink(player,hand,{Gun(3),25})&&
              !V::DisabledLink(player,1-hand,lost)&&!W::HeldBy(base,player,Gun(3),hand,T::ReadBytes),
              "only the matching disabled link can be repaired and it cannot fire");
        Put(Hand(hand)+0x64,1u);
        Put(Gun(3)+0x5c,0u);
        unsigned id=0,selection=0;
        Check(!V::Owned(player,Gun(3),id,selection)&&V::Owned(player,Gun(2),id,selection),
              "second copy temporarily offered as pickup by native inventory");
        Check(V::LooseAttachment(player,hand,lost)&&!V::LooseAttachment(player,1-hand,lost)&&
              !V::LooseAttachment(player,hand,{Gun(3),99})&&!V::LooseAttachment(player,1-hand,sibling),
              "only exact unowned local links may be retired");
        Check(!V::RecoverPair(player,{Gun(3),17},sibling)&&!V::RecoverPair(player,lost,{Gun(2),9}),
              "never reclaim an address reused during streaming");
        Put(Gun(3)+0x5c,9u);
        Check(!V::RecoverPair(player,lost,sibling)&&!V::LooseAttachment(player,hand,lost),"another actor owns this item");
        Put(Gun(3)+0x5c,0u);
        permit=false;
        Check(!V::RecoverPair(player,lost,sibling),"no mutation outside the simulation");
        permit=true;
        if(hand==1){
            Hold(hand,0);
            Check(!V::RecoverPair(player,lost,sibling),"never retrieve a distant world duplicate");
            Put(Root(3)+0x24,Vec3{29,100,10});
        }
        if(!hand){
            Put(Slot(3),0u);
            Put(Hand(hand)+0x64,0u);
            Check(V::LooseAttachment(player,hand,lost),"disabled exact twin can be reclaimed");
        }
        Check(V::RecoverPair(player,lost,sibling)&&V::Owned(player,Gun(3),id,selection)&&id==5,
              "reclaim the exact previously held twin");
        Hold(hand,Gun(3));
        Check(!V::Pickup(player,0,{hand?29.f:700.f,hand?100.f:0.f,hand?10.f:0.f},100,false,at),
              "held duplicate no longer offered as loose");
        Hold(1-hand,0);
        Check(V::Select(player,Gun(3)),"donor is active before shoulder release");
        unsigned moved=0;
        Check(V::StackAmmo(player,lost,sibling,moved)==V::StackResult::Stacked&&moved==36,
              "stack duplicate after transition");
        Check(Get(Slot(3))==Gun(2)&&!Get(Hand(hand)+0x60)&&V::Select(player,Gun(2)),
              "retired donor cannot occupy either native hand");
        Hold(hand,Gun(2));
        VrInventoryKL2::HeldAmmo rendered;
        Check(V::ReadHeldAmmo(player,hand,sibling,rendered)&&rendered.magazine==7&&rendered.reserve==79,
              "survivor retains magazine and reserve in the correct hand");
        Check(V::Select(player,Gun(0))&&V::Select(player,Gun(1))&&V::Select(player,Gun(2)),
              "all remaining selectors can be equipped after stacking");
    }
}
void StackChecks(bool linear){
    Fixture(linear);
    Addr found=0;
    Check(V::Pickup(player,0,{500,0,0},100,false,found)&&found==Gun(2),"take the pocket resident");
    Check(V::Pickup(player,1,{700,0,0},100,false,found)&&found==Gun(3),"take a duplicate through grip");
    Hold(0,Gun(3));Hold(1,Gun(0));
    Check(V::Select(player,Gun(3))&&Get(Slot(3))==Gun(3),"duplicate took over the native row");
    SetCount(T::Ptr(Gun(2)),7);SetReserve(T::Ptr(Gun(2)),43);
    SetCount(T::Ptr(Gun(3)),5);SetReserve(T::Ptr(Gun(3)),31);
    VrInventoryKL2::Item source{Gun(3),5},pocket{Gun(2),4};
    VrInventoryKL2::HeldAmmo display;
    Check(V::ReadHeldAmmo(player,0,source,display)&&display.item==source&&display.magazine==5&&display.reserve==31,
          "read magazine and reserve of the exact attached duplicate");
    Check(!V::ReadHeldAmmo(player,1,source,display),"never show the other attacher's counts");
    unsigned moved=0;
    auto stack=[&](VrInventoryKL2::Item dst){return V::StackAmmo(player,source,dst,moved);};
    Check(V::ReadStoredAmmo(player,pocket,display)&&display.selection==3&&display.reserve==43,
          "read recipient outside the selector");
    T::ammoSetters=false;
    Check(stack(pocket)==V::StackResult::Unchanged&&!moved,"unknown ammo layout preserves both copies");
    Check(stack({Gun(1),3})==V::StackResult::Different&&!moved,"different models do not stack");
    T::ammoSetters=true;
    Check(stack({Gun(2),99})==V::StackResult::Unchanged&&!moved,"retired recipient generation cannot stack");
    SetReserve(T::Ptr(Gun(2)),T::MaxReserve-35);
    Check(stack(pocket)==V::StackResult::Unchanged&&Get(Hand(0)+0x60)==Gun(3),"overflow leaves both weapons intact");
    SetReserve(T::Ptr(Gun(2)),43);
    Check(stack(pocket)==V::StackResult::Stacked&&moved==36,"stack reserve and magazine into the pocket");
    Check(Get(Slot(3))==Gun(2)&&Get(Hand(1)+0x60)==Gun(0),"preserve the pocket model row and the other hand");
    Check((Get(Gun(2)+0xdc)^T::AmmoKey)==7&&(Get(Gun(2)+0xe0)^T::AmmoKey)==79,"keep the recipient magazine");
    Check(Get(Gun(3)+0x50)==2&&!Get(Gun(3)+0x5c)&&!throws&&Get(phys+0x11064)==199,
          "the donor retires without creating a loose body");
    Check(stack(pocket)==V::StackResult::Unchanged&&!moved,"a second release cannot credit the same ammo twice");
    Check(V::Select(player,pocket.address),"redraw the surviving copy");
    Hold(0,pocket.address);
    Check(V::ReadHeldAmmo(player,0,pocket,display)&&display.reserve==79&&display.magazine==7,
          "redraw keeps the increased reserve and original magazine");
    Check(!V::Pickup(player,1,{700,0,0},100,false,found),"consumed gun cannot be picked up again");
}
unsigned impacts=0;
Addr __thiscall NextActor(void* grid,const Vec3* centre,float radius,int* cursor,unsigned mask){
    Check(To(grid)==base+0x56000&&centre->y==100&&radius==250&&mask==UINT32_MAX,
          "use the local projectile actor query");
    if(*cursor==-1){*cursor=0;return player;}
    return *cursor==1?base+0x50000:0;
}
void __thiscall OnImpact(void* target,float momentum,const Vec3* point,const Vec3* direction,void* owner){
    Check(To(target)==base+0x52000&&momentum==14.f&&point->x==99&&direction->z==-1&&To(owner)==player,
          "forward physical hit to actor controller with thrower and direction");
    ++impacts;
}
void ImpactChecks(){
    Fixture(false);
    T::physicsHits=true;
    const auto npc=base+0x50000,control=base+0x52000,root=Root(4),session=base+0x55000;
    Put(base+0x128e598,session);
    Put(npc,base+Kl2NativeStartLayout::Standard.interaction.shieldVictim);
    Put(npc+4,root);Put(root+0x60,npc);Put(npc+0x576,1u);Put(npc+0x77c,control);Put(control+0x40,npc);
    auto hit=[&](){return V::Impact(player,npc,{99,5,4},{0,0,-1},14);};
    Put(data+0x159c,base+0x56000);Put(base+0x56030,base+0x57000);
    Put(base+0x56034,base+0x58000);Put(base+0x56038,2u);
    Vec3 contact{},axis;
    Check(V::SweptActor(player,{-50,100,0},{50,100,0},contact,axis)==npc&&contact.x==0,
          "skip local player and find NPC even when the room ray misses it");
    Check(!V::SweptActor(player,{-50,100,50},{50,100,50},contact,axis),"near miss in actor grid");
    Check(V::SweptActor(player,{-50,100,31},{50,100,31},contact,axis,6.5f)==npc&&
          !V::SweptActor(player,{-50,100,36},{50,100,36},contact,axis,6.5f),
          "knuckle thickness accepts a grazing strike without a distant hit");
    Check(hit()&&impacts==1,"valid physical impact");
    Put(session+0x54,2u);Check(!hit(),"local simulation only");Put(session+0x54,0u);
    Put(npc+0x576,0u);Check(!hit(),"inactive actor");Put(npc+0x576,1u);
    Put(npc+0x774,player);Check(!hit(),"paired action");Put(npc+0x774,0u);
    Put(root+0x3c,0x400u);Check(!hit(),"hidden actor");Put(root+0x3c,0u);
    Put(control+0x40,player);Check(!hit(),"foreign controller");Put(control+0x40,npc);
    Check(!V::Impact(player,npc,{},{},14)&&!V::Impact(player,npc,{},{1,0,0},6),"invalid direction or weak contact");
    Check(!V::Impact(player,player,{},{1,0,0},14)&&impacts==1,"reject self and all invalid hits");
    Vec3 pos;
    Check(V::FlightPosition({Gun(2),4},pos)&&pos.x==500,"track actual released gun pose");
    Check(!V::FlightPosition({Gun(2),5},pos)&&!V::FlightPosition({Gun(1),3},pos),"recycled or owned gun stops tracking");
}
void SharedChecks(bool linear){
    Fixture(linear);
    Addr found=0;
    Check(V::Pickup(player,0,{500,0,0},100,false,found)&&found==Gun(2),"take reserve owner");
    Check(V::Pickup(player,1,{700,0,0},100,false,found)&&found==Gun(3),"take independent magazine");
    using namespace VrInventoryKL2;
    Item held{Gun(3),5},belt{Gun(2),4},other{Gun(0),2},fourth{Gun(1),3};
    Slots slots;slots.hand[0]=held;slots.hand[1]=other;slots.pocket[1]=belt;slots.pocket[0]=fourth;
    for(unsigned i=0;i<4;++i){SetCount(T::Ptr(Gun(i)),i==3?0:int(i+7));SetReserve(T::Ptr(Gun(i)),i==2?100:i==3?0:11);}
    auto reserve=[](Item item){return Get(item.address+0xe0)^T::AmmoKey;};
    auto mag=[](Item item){return Get(item.address+0xdc)^T::AmmoKey;};
    V::AmmoGroups groups;
    Check(V::RouteReserve(player,slots,held,groups,false)&&reserve(held)==100&&!reserve(belt),"empty copy receives all loose rounds across shoulders");
    Check(mag(held)==0&&mag(belt)==9&&reserve(other)==11&&reserve(fourth)==11,"no auto-fill, magazine borrowing or grouping by class");
    Check(!V::RouteReserve(player,slots,held,groups,false),"no repeated credit");
    // Supply and seat through the same physical reload state machine as the game.
    namespace R=PhysicalReloadRuntimeKL2;
    R::Engine engine;R::Frame f;
    engine.Select(player,held.reference,Model(3),4,{int(mag(held)),int(reserve(held)),30,false},100);
    f.valid=true;f.units=100;f.scene=3;f.reference=7;f.tick=1000;
    f.gun.position={200,140,-300};f.receiver=R::Receiver(f.gun,R::ForCategory(4),100);
    f.slide=f.gun;f.slide.position.z+=7;f.palm=f.gun;f.palm.position.x-=70;
    auto tick=[&](unsigned n=1){unsigned events=0;
        for(unsigned i=0;i<n;++i){f.tick+=20;f.sample=f.tick;events|=engine.Tick(f);f.eject=false;}return events;};
    tick(3);f.eject=true;Check(tick()&R::Eject,"manual eject before using shared supply");
    tick();f.grip=1;Check((tick()&R::Take)&&engine.heldRounds==30&&engine.ammo.reserve==70,"manual supply draws exactly 30 from the shared 100");
    f.palm=f.receiver;f.palm.position=Subtract(f.receiver.position,Scale(f.receiver.basis.forward,6.5f));
    tick(15);f.grip=0;tick(10);
    Check(engine.inserted&&engine.ammo.count==30&&engine.ammo.reserve==70,"manual seating preserves reserve");
    SetReserve(T::Ptr(held.address),engine.ammo.reserve);SetCount(T::Ptr(held.address),engine.ammo.count);
    Check(V::RouteReserve(player,slots,held,groups,true)&&!reserve(held)&&reserve(belt)==70,"drop retains unspent pool on the other copy");
    Check(mag(held)==30&&mag(belt)==9,"drop preserves both magazines");
    Check(!V::MoveReserve(player,{belt.address,99},held,groups),"stale generation refused");
    permit=false;Check(!V::MoveReserve(player,belt,held,groups),"foreign callback refused");permit=true;
    Check(!V::MoveReserve(player,other,fourth,groups),"two similar guns alone never authorize sharing");
    T::ammoLists=true;
    const Addr list=base+0x92000;
    Put(list,1u);Put(list+4,2u);
    for(unsigned id:{1u,2u}){Put(base+0x1148a18+4*id,2u);Put(base+0x1148b18+4*id,list);}
    groups.CaptureLive();
    Check(groups.Same(1,2)&&groups.Same(2,1)&&!groups.Same(1,3),"verified selector groups apply in both directions");
    Check(V::RouteReserve(player,slots,other,groups,false)&&reserve(other)==22&&!reserve(fourth)&&reserve(belt)==70,"native alternative selector contributes reserve only");
    View display;display.ammo[1]={other,7,22,0,1};display.stored[0]={fourth,8,0,0,2};
    display.stored[1]={belt,9,70,4,3};display.ammo[0]={held,30,0,4,3};
    groups.Display(display);
    Check(display.ammo[0].reserve==70&&display.stored[1].reserve==70&&display.ammo[1].reserve==22&&display.stored[0].reserve==22&&display.stored[0].magazine==8,"HUD uses each distinct pool and each magazine");
    Put(base+0x1148a18+8,0u);groups.CaptureLive();
    Check(!groups.Same(1,2)&&groups.Same(2,2),"partial native list fails closed");
    T::ammoLists=false;
}
void Test(bool linear){
    SharedChecks(linear);
    StreamPairChecks(linear);
    VrActionGunsKL2::available=true;
    for(bool list:{false,true}){
        Fixture(linear);
        const Addr manager=base+0x33000,record=list?base+0x34800:manager+0x14;
        Put(data+0x1648,0u);Put(data+0x15e0,manager);
        if(list){Put(manager+4,record);Put(manager+8,record+0x68);}
        else Put(manager+0x10,1u);
        Put(Gun(2)+0x50,0u);Put(Root(2)+0x3c,0x200000u);
        Put(Model(2)+0xac,16u);
        Put(record,Gun(2));Put(record+4,Vec3{500,0,0});Put(record+0x44,UINT32_MAX);
        Put(record+0x1c,29u);Put(record+0x64,1u);
        Addr at=0;V::PickupAim aim;VrInventoryKL2::PickupTarget preview;aim.preview=&preview;
        Check(V::Pickup(player,1,{490,0,0},100,false,at,aim)&&preview.item==VrInventoryKL2::Item{Gun(2),4}
            &&!adds,"Y-only sniper gets Grip before a draw or an action");
        NativeCameraMath::CameraPose marker;marker.position={0,0,85};
        Put(Model(2)+0x2a0,marker);Put(Model(2)+0x300,Model(2)+0x280);
        aim.forward={0,-1,0};
        Check(V::Pickup(player,1,{575,80,0},100,false,at,aim)&&preview.item.address==Gun(2)&&preview.position.x==500,
              "point at a rifle barrel while keeping the original HUD pivot");
        aim.clear=[](Addr,Vec3,Vec3,float,Addr){return false;};
        Check(!V::Pickup(player,1,{575,80,0},100,false,at,aim),"a real wall still blocks the barrel");
        aim.clear=nullptr;
        aim.displayed=preview.item;aim.preview=nullptr;
        const auto take=[&]{return V::Pickup(player,1,{490,0,0},100,false,at,aim);};
        Put(record+0x64,0u);Check(!take(),"marker removed between hover and Grip");Put(record+0x64,1u);
        Put(record+0x1c,28u);Check(!take(),"explosives never masquerade as firearms");Put(record+0x1c,29u);
        Put(Gun(2)+0x5c,3u);Check(!take(),"Y list cannot take another owner's rifle");Put(Gun(2)+0x5c,0u);
        Put(Gun(2)+0x50,2u);Check(!take(),"spent stacked gun stays unavailable");Put(Gun(2)+0x50,0u);
        Put(Root(2)+0x3c,0x800u);Check(!take(),"invisible level gun is not interactive");
        Put(Root(2)+0x3c,0x200000u);
        Check(take()&&at==Gun(2)&&adds==1&&Get(Gun(2)+0x5c)==1,"take exact mission rifle from native marker");
    }
    StackChecks(linear);
    Fixture(linear);
    Check(!V::Drop(player,0,Gun(1),{20,30,40},{},100,{Gun(1),77})&&!unstows,
          "ejection rejects a recycled shoulder item");
    Check(V::Drop(player,0,Gun(1),{20,30,40},{},100,{Gun(1),3})&&unstows==1&&
          !Get(Gun(1)+0x5c)&&Get(Hand(1)+0x60)==Gun(0),"eject belt resident without touching primary");
    {
        Fixture(linear);Addr item=0;
        Put(Root(2)+0x24,Vec3{});Put(data+0x1648,1u);
        Check(!V::Pickup(player,0,{0,0,0},100,false,item),"pooled object at world origin remains unavailable");
        rack=true;
        V::PickupAim reach;VrInventoryKL2::PickupTarget preview;reach.preview=&preview;
        Check(V::Pickup(player,0,{490,0,0},100,false,item,reach)&&preview.item.address==Gun(2)&&!adds,
              "a zero local offset on a scaled rack uses the live world position for the hint");
        moveRack=true;
        Check(!V::Pickup(player,0,{490,0,0},100,false,item)&&!adds,"moving locator invalidates the pickup");
        moveRack=false;Put(Root(2)+0x24,Vec3{});
        Check(V::Pickup(player,0,{490,0,0},100,false,item)&&item==Gun(2),"take a script-placed gun by Grip");
        rack=false;Fixture(linear);
        Put(data+0x1648,0u);Put(Root(2)+0x3c,0x200000u);
        reach.scene=713;reach.preview=&preview;
        VrWeaponDrawsKL2::Survey survey;
        survey.generation=1;survey.scene=713;survey.tick=GetTickCount();survey.remaining=2;
        NativeGeometryKL2::Prefix links(1);
        survey.Visit(base,player,Root(2),links,T::ReadBytes,[]{return true;},0);
        Check(V::Pickup(player,1,{500,0,0},100,false,item,reach)&&preview.item==VrInventoryKL2::Item{Gun(2),4}&&
              !Get(Gun(2)+0x5c)&&!adds,"drawn rack gun gets Grip preview without drop list, action or HUD");
        reach.scene=714;
        Check(!V::Pickup(player,1,{500,0,0},100,false,item,reach),"draw from previous scene expires");
        reach.scene=713;reach.reserved[0]=preview.item;
        Check(!V::Pickup(player,1,{500,0,0},100,false,item,reach),"held twin is never offered for pickup");
        reach.reserved[0]={};reach.preview=nullptr;reach.displayed=preview.item;
        Put(generations+6,std::uint16_t{1});
        Check(!V::Pickup(player,1,{500,0,0},100,false,item,reach),"reused rack address invalidates Grip");
        Put(generations+6,std::uint16_t{});Put(Gun(2)+0x5c,8u);
        Check(!V::Pickup(player,1,{500,0,0},100,false,item,reach),"drawn gun acquired by actor cannot be stolen");
        Put(Gun(2)+0x5c,0u);
        Check(V::Pickup(player,1,{500,0,0},100,false,item,reach)&&item==Gun(2)&&adds==1,
              "same drawn rack item can be taken without native prompt");
        Fixture(linear);
        Put(data+0x1648,0u);Put(player+0xcfc,16u);Put(player+0xd04,3u);Put(player+0xd10,4u);
        Put(Root(2)+0x3c,0x200000u);
        Check(!V::Pickup(player,1,{500,0,0},100,false,item),"no stale prompt fallback");
        Put(generations+6,std::uint16_t{1});
        Check(!V::Pickup(player,1,{500,0,0},100,true,item),"stale scripted reference cannot select reused equipment");
        Put(generations+6,std::uint16_t{});
        Put(Root(2)+0x3c,0x400u);
        Check(!V::Pickup(player,1,{500,0,0},100,true,item),"hidden mission prop stays unavailable");
        Put(Root(2)+0x3c,0x200000u);
        Put(Gun(2)+0x50,2u);
        Check(!V::Pickup(player,1,{500,0,0},100,true,item),"inactive pooled gun is not a placed weapon");
        Put(Gun(2)+0x50,1u);
        Check(V::Pickup(player,1,{500,0,0},100,true,item)&&item==Gun(2)&&adds==1,
              "native pickup handle selects an active gun absent from the drop list");
    }
    Fixture(linear);unsigned ref=0,selection=0;Addr found=0;
    Check(V::Owned(player,Gun(0),ref,selection)&&ref==2&&selection==1,"generation-backed identity");
    permit=false;
    Check(!V::Select(player,Gun(1))&&!V::Refresh(player)&&!V::Drop(player,1,Gun(0),{}, {},100),"simulation permission required");
    permit=true;
    Check(V::Select(player,Gun(0))&&!unstows&&V::Select(player,Gun(1))&&unstows==1,"unstow exact reference only");
    Check(!V::Pickup(player,0,{600,0,0},100,true,found),"no distant grab with stale prompt");
    Put(player+0xcfc,16u);Put(player+0xd04,3u);Put(player+0xd10,42u);
    Check(!V::Pickup(player,0,{560,0,0},100,true,found),"no standing grab through a stale target");
    Check(V::Pickup(player,0,{500,115,0},100,false,found)&&found==Gun(2),"standing reach works with no hint and no selector");
    Fixture(linear);
    Put(player+0xcfc,16u);Put(player+0xd04,3u);
    Put(player+0xd10,4u);
    hideAfterPose=true;
    Check(!V::Pickup(player,0,{560,0,0},100,true,found)&&!adds,"recheck active world state after reading poses");
    hideAfterPose=false;Put(Root(2)+0x3c,0u);Put(Root(3)+0x3c,0u);
    Check(V::Pickup(player,0,{560,0,0},100,true,found)&&found==Gun(2)&&adds==1,"standing pickup through native prompt");
    Check(!V::Pickup(player,1,{760,120,0},100,true,found),"duplicate requires accurate lateral aim");
    Check(!V::Pickup(player,1,{705,165,0},100,false,found),"duplicate below reach rejected");
    Check(V::Pickup(player,1,{740,120,0},100,false,found)&&found==Gun(3)&&adds==1,"duplicate pickup bypasses merge");
    unsigned refs[4]{};
    for(unsigned j=0;j<4;++j)Check(V::Owned(player,Gun(j),refs[j],selection)&&refs[j]==2+j,"four guns owned simultaneously");
    Check(!V::Pickup(player,1,{700,0,0},100,false,found),"owned item cannot be taken twice");
    failure=true;
    Check(!V::Select(player,Gun(3))&&Get(Slot(3))==Gun(2),"failed rebind restores prior selector");
    Hold(1,Gun(2));Hold(0,Gun(3));
    Check(V::Select(player,Gun(3))&&V::Refresh(player)&&Get(Slot(3))==Gun(2),"same model follows primary controller");
    T::groupSetter=true;
    Put(body+0x2c,0x43210c02u);
    Put(body+0xf0,7u);
    V::ObservePortableGroup(body,body,false);
    Check(V::Drop(player,1,Gun(3),{130,140,150},{0,3,-4},100)&&throws==1&&lastVelocity.z==-4,"throw offhand using actual attacher");
    Check(Get(body+0x2c)==0x43211c02u,"flight borrows only the portable collision group");
    V::EndPortableContact({Gun(3),5});
    Check(Get(body+0x2c)==0x43210c02u,"ground contact restores gun collision group");
    T::groupSetter=false;
    Check(Get(Slot(3))==Gun(2)&&Get(Hand(1)+0x60)==Gun(2),"other instance remains held");
    Check(!V::Owned(player,Gun(3),ref,selection)&&V::Pickup(player,0,{130,140,150},100,false,found)&&found==Gun(3),"reacquire exact thrown item");
    Hold(0,Gun(3));
    Check(V::Drop(player,0,Gun(2),{100,100,100},{45,0,0},100),"release the primary duplicate");
    Check(std::fabs(lastVelocity.x-ThrowMotion::SpeedLimit)<1e-5f&&Get(Slot(3))==Gun(3),"clamp spike and select survivor");
    wrongBody=true;
    Check(V::Drop(player,1,Gun(3),{120,100,100},{1,0,0},100)&&throws==2,"skip stale body impulse");
    for(unsigned j=0;j<4;++j)Check(Get(Gun(j)+0xdc)==j+11&&Get(Gun(j)+0xe0)==j+41,"per-instance ammo preserved");
    Put(generations+2,std::uint16_t(0xffff));
    Check(!V::Owned(player,Gun(0),ref,selection),"retired generation rejected");
    Put(data+0x1648,553u);
    Check(!V::Pickup(player,1,{100,100,100},100,true,found),"invalid world count rejected");
    Fixture(linear);
    V::PickupAim aim;
    Put(Root(3)+0x24,Vec3{517,18,0});
    aim.forward={0,-1,0};
    VrInventoryKL2::PickupTarget target;
    aim.preview=&target;
    Check(V::Pickup(player,0,{500,30,0},100,false,found,aim)&&target.item.address==Gun(2)&&
          target.selection==3&&target.position.x==500&&!adds,"pointed gun beats the nearer neighbour without equipping");
    aim.preview=nullptr;
    aim.displayed=target.item;
    VrInventoryKL2::PickupTarget taken;
    aim.taken=&taken;
    Check(!V::Pickup(player,0,{517,22,0},100,false,found,aim)&&!adds&&!taken.item,"do not take an adjacent gun behind a stale label");
    Check(V::Pickup(player,0,{500,30,0},100,false,found,aim)&&found==Gun(2),"preview matches the actual Grip transaction");
    Check(taken.item==target.item&&taken.MatchesMarker({500,10,0})&&!taken.MatchesMarker({517,28,0}),
          "retire the original marker of the picked item only");
    Fixture(linear);aim={};
    aim.forward={0,1,0};aim.preview=&target;
    Check(V::Pickup(player,1,{500,27,0},100,false,found,aim)&&target.item.address==Gun(2),
          "nearby gun can enter the hand from behind the pointing ray");
    Check(V::Pickup(player,1,{500,40,0},100,false,found,aim)&&target.item.address==Gun(2),
          "touching a gun does not require pointing the wrist at it");
    aim.contactOnly=true;
    Check(!V::Pickup(player,1,{500,68,0},100,false,found,aim),"foregrip suppresses remote pickup");
    aim.contactOnly=false;
    aim.preview=nullptr;
    aim.forward={.8f,-.6f,0};
    aim.clear=[](Addr,Vec3,Vec3,float,Addr){return false;};
    Check(!V::Pickup(player,0,{340,120,0},100,false,found,aim),"obstructed assisted grab rejected");
    aim.clear=nullptr;
    Check(V::Pickup(player,0,{340,120,0},100,false,found,aim)&&found==Gun(2),"point to reach a ground gun beyond vertical pickup zone");
    Check(!V::Pickup(player,1,{530,128,0},100,false,found,aim),"reach has a hard limit");
    Check(V::Pickup(player,1,{540,120,0},100,false,found,aim)&&found==Gun(3),"other hand can point to a second rifle of the held model");
    Fixture(linear);
    Put(Root(3)+0x24,Vec3{528,0,0});
    aim.forward={0,-1,0};aim.recent[0]={Gun(2),4};
    Check(V::Pickup(player,0,{500,110,0},100,false,found,aim)&&found==Gun(3),"avoid just-dropped empty rifle next to another copy");
    Check(V::Pickup(player,1,{500,110,0},100,false,found,aim)&&found==Gun(2),"just-dropped gun remains recoverable");
    Fixture(linear);
    Put(Root(3)+0x24,Vec3{528,0,0});
    Check(V::Pickup(player,1,{500,5,0},100,false,found,aim)&&found==Gun(2),"direct contact overrides recent-drop preference");
    Fixture(linear);
    Put(Root(3)+0x24,Vec3{540,0,0});
    aim.recent[0]={};
    Put(player+0xcfc,16u);Put(player+0xd04,3u);Put(player+0xd10,4u);
    Check(V::Pickup(player,0,{540,110,0},100,true,found,aim)&&found==Gun(3),"controller ray beats nearby gun under native reticle");
    Fixture(linear);
    Check(V::Pickup(player,0,{500,0,0},100,false,found),"first copy without a prompt");
    Put(player+0xcfc,16u);Put(player+0xd04,3u);Put(player+0xd10,0u);
    Check(V::Pickup(player,1,{765,116,0},100,true,found)&&found==Gun(3)&&Get(Slot(3))==Gun(2)&&adds==1,
          "ammo-only hint with no target admits the nearest physical duplicate");
    Fixture(linear);
    Put(Root(2)+0x24,Vec3{560,0,0});Put(Root(3)+0x24,Vec3{500,0,0});
    Put(player+0xcfc,16u);Put(player+0xd04,3u);Put(player+0xd10,4u);
    Check(V::Pickup(player,0,{500,0,0},100,true,found)&&found==Gun(3),"touch beats farther native target");
    Fixture(linear);
    Put(Root(2)+0x24,Vec3{560,0,0});Put(Root(3)+0x24,Vec3{500,0,0});
    Put(player+0xcfc,16u);Put(player+0xd04,3u);Put(player+0xd10,4u);
    Check(V::Pickup(player,0,{500,115,0},100,true,found)&&found==Gun(2),"exact standing target beats closer unprompted weapon");
}
}
namespace NativeDualKL2 {
bool SimulationCallbackActive(Addr p){return permit&&p==player;}
}
namespace VrInventoryWorldKL2::Detail {
std::uintptr_t TestDispatch(std::uintptr_t rva){
    switch(rva){
        case Kl2NativeStartLayout::Standard.reload.setCount:return reinterpret_cast<Addr>(&SetCount);
        case Kl2NativeStartLayout::Standard.reload.setReserve:return reinterpret_cast<Addr>(&SetReserve);
        case 0x1891f0:return reinterpret_cast<Addr>(&NextActor);
        case 0x372c60:return reinterpret_cast<Addr>(&OnImpact);
        case 0x24730:return reinterpret_cast<Addr>(&Collect);
        case 0x457110:return reinterpret_cast<Addr>(&GetPose);
        case 0x4aacc0:return reinterpret_cast<Addr>(&Add);
        case 0x3ddc30:return reinterpret_cast<Addr>(&::Remove);
        case 0x3982d0:return reinterpret_cast<Addr>(&Take);
        case 0x35e8f0:return reinterpret_cast<Addr>(&Unstow);
        case 0x4d15c0:return reinterpret_cast<Addr>(&Detach);
        case 0x249250:return reinterpret_cast<Addr>(&Update);
        case 0x10d7c0:return reinterpret_cast<Addr>(&Flags);
        case 0x2d7ce0:return reinterpret_cast<Addr>(&Record);
        case 0x155520:return reinterpret_cast<Addr>(&Release);
        case 0xed30:return reinterpret_cast<Addr>(&Group);
        case 0x5fb5b0:return reinterpret_cast<Addr>(&Wake);
        case 0x6068c0:return reinterpret_cast<Addr>(&Speed);
    }
    std::abort();
}
}
int main(int argc,char** argv){
    if(argc>1)Verify(argv[1]);
    base=To(VirtualAlloc(nullptr,0x1300000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    Check(base!=0,"fixture allocation");
    VrInventoryKL2::PickupTarget gun{{1,2},{0,0,4}},prop{{3,4},{0,0,130}};
    Check(!V::PreferPortable(gun,prop,{}),"touching gun beats distant explosive on first press");
    Check(V::PreferPortable(gun,prop,{0,0,126}),"moving hand switches to nearest explosive");
    Check(!V::PreferPortable(gun,{},{})&&V::PreferPortable({},prop,{}),"only existing targets compete");
    ImpactChecks();Test(false);Test(true);
    VirtualFree(T::Ptr(base),0,MEM_RELEASE);
    std::printf("KL2 world inventory: %u checks PASS\n",checks);
}
