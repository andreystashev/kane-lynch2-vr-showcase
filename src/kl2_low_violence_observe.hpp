#pragma once
#include "kl2_native_start_layout.hpp"
#include "native_camera_kl2_anchor.hpp"
#include "native_locomotion_kl2_ownership.hpp"
#include "native_loading_kl2.hpp"
#include "native_menu_kl2.hpp"
#include "native_throwable_kl2_ownership.hpp"
#include "native_reload_kl2_profile.hpp"
#include "native_projectile_kl2_collision.hpp"

namespace Kl2LowViolenceRun {
using Word=std::uint32_t;
struct Sample {
    bool data=false,player=false,camera=false,geometry=false,pose=false;
    bool renderer=false,draw=false,leftView=false,rightView=false,viewOwnsCamera=false;
    bool leftHand=false,rightHand=false,leftItem=false,rightItem=false;
    bool weaponBacklink=false,weaponMethods=false,actionOwner=false,heldThrowable=false;
    bool rig=false,shotSource=false,collisionRoom=false,throwAction=false,loadingComplete=false;
    Word playerIdentity=0,cameraIdentity=0,itemIdentity=0,itemSerial=0,throwIdentity=0;
    int loadingActive=-1,menuDepth=-1,movementId=-1,ammo=-1,reserve=-1;
    Word drawType=0,playerType=0,movementType=0,itemType=0,actionType=0;
    NativeCameraMath::Vec3 position{};
};

template<class Reader>
Sample Observe(Word base,const Reader& read,
               const Kl2NativeStartLayout::Layout& profile=Kl2NativeStartLayout::LowViolence){
    namespace Ownership=NativeWeaponKL2Ownership;
    Sample s;
    const auto at=[&](std::uint64_t address,auto& value){return read(address,&value,sizeof(value));};
    const auto field=[&](Word object,Word offset,auto& output){return object&&at(std::uint64_t(object)+offset,output);};
    const auto rva=[&](Word value){return value>=base+0x710000&&value<base+0x8D7000?value-base:0;};
    const auto type=[&](Word object){Word table=0;return at(object,table)?rva(table):0;};
    Word data=0,system=0,renderer=0,draw=0,backend=0,device=0;
    const auto loading=NativeLoadingKL2::Observe(base,read,0,profile.loading);
    if(loading.valid){s.loadingActive=loading.active;s.loadingComplete=loading.resourcesComplete;}
    if(&profile==&Kl2NativeStartLayout::LowViolence)
        s.renderer=at(base+0xB144B0,backend)&&field(backend,4,device)&&device;
    if(at(base+profile.fence.globals,system)&&field(system,0x970,renderer)&&field(renderer,0xFC,draw)){
        s.drawType=type(draw);s.draw=s.drawType==profile.stereo.drawType;
    }
    Word engine=0,room=0,roomTable=0,method=0;
    s.collisionRoom=field(system,0xAC,engine)&&field(engine,0x8C,room)&&field(room,0,roomTable)&&
        NativeProjectileKL2Collision::RoomType(base,roomTable,profile.collision)&&
        field(roomTable,0x264,method)&&method==base+profile.collision.roomRay;
    if(!at(base+profile.player.data,data)||type(data)!=profile.player.dataType)return s;
    s.data=true;
    Word manager=0,count=0;
    const auto menu=NativeMenuKL2::Observe(base,read,profile);
    if(menu.valid)s.menuDepth=static_cast<int>(menu.depth);
    std::int8_t slot=-1;Word player=0;
    if(!field(data,0x898,slot)||slot<0||slot>=28||!field(data,0x828+4*unsigned(slot),player))return s;
    s.playerType=type(player);s.player=s.playerType==profile.player.playerType;
    if(!s.player)return s;
    s.playerIdentity=player;
    Word camera=0,geometry=0,owner=0;
    s.camera=field(player,0xBD0,camera)&&type(camera)==profile.camera.cameraType;
    s.geometry=field(player,4,geometry)&&field(geometry,0x60,owner)&&owner==player;
    NativeCameraKL2Anchor::Anchor anchor;
    if(s.camera&&NativeCameraKL2Anchor::Current(base,camera,100.f,1700,read,anchor,profile)&&anchor.player==player){
        s.pose=true;s.cameraIdentity=camera;s.position=anchor.playerWorld.position;
    }
    if(s.draw&&field(draw,0x88,count)&&count<=32){
        for(unsigned i=0;i<count;++i){
            Word view=0,viewRenderer=0,priority=0,bound=0;
            if(!field(draw,0x8C+4*i,view)||type(view)!=profile.stereo.viewType||
               !field(view,0x48,viewRenderer)||viewRenderer!=renderer||!field(view,0x70,priority))continue;
            s.leftView|=priority==0x40;s.rightView|=priority==0x41;
            if(priority==0x40&&s.camera&&field(view,0x78,bound)&&bound==camera)s.viewOwnsCamera=true;
        }
    }
    Word rig=0,bones=0,parents=0,rest=0;
    if(field(player,0x70,rig)&&field(rig,0x4A0,bones)&&bones>=2&&bones<=128&&
       field(rig,0x10,parents)&&parents&&field(rig,4,rest)&&rest){
        unsigned char topology[128]{};
        if(read(parents,topology,bones)){
            s.rig=true;
            for(unsigned i=1;i<bones;++i)if(topology[i]>=i){s.rig=false;break;}
        }
    }
    Word movement=0;
    if(field(player,0x6B4,movement)){
        s.movementType=type(movement);
        NativeLocomotionKL2Ownership::State state;
        if(s.movementType&&NativeLocomotionKL2Ownership::Capture(base,player,movement,read,state,profile.movement)&&state.id<256){
            s.movementId=static_cast<int>(state.id);
        }
    }
    Word item=0;
    const auto hand=[&](Word offset,Word role,bool& typed,bool& backed,Word& held){
        const auto object=player+offset;
        typed=type(object)==profile.weapon.handType;
        Word observed=0,actualRole=0;unsigned char enabled=0;
        backed=typed&&field(object,0x60,observed)&&observed&&field(object,0x64,enabled)&&enabled==1&&
            field(object,0x68,actualRole)&&actualRole==role&&type(observed);
        if(backed)held=observed;
    };
    hand(Ownership::kHandOffset[0],Ownership::kHeldAttacherRole[0],s.leftHand,s.leftItem,item);
    hand(Ownership::kHandOffset[1],Ownership::kHeldAttacherRole[1],s.rightHand,s.rightItem,item);
    s.itemType=type(item);
    if(s.itemType==profile.weapon.baseType||s.itemType==profile.weapon.friendlyType){
        const Word table=base+s.itemType;const bool friendly=s.itemType==profile.weapon.friendlyType;
        const auto method=[&](Word offset,Word expected){Word actual=0;return field(table,offset,actual)&&actual==base+expected;};
        Word root=0;
        s.weaponBacklink=field(item,4,root)&&field(root,0x60,owner)&&owner==item;
        s.weaponMethods=method(0x254,profile.weapon.attachment)&&Ownership::Firearm(base,item,read,profile.weapon)&&
            method(0x340,friendly?profile.weapon.friendlyFire:profile.weapon.baseFire);
        Word ammo[2]{},again[2]{};
        if(s.weaponBacklink&&NativeReloadKL2Profile::AmmoSlots(base,table,read,profile)&&
           field(item,0xDC,ammo)&&field(item,0xDC,again)&&ammo[0]==again[0]&&ammo[1]==again[1]){
            const auto mag=ammo[0]^0xBEEBBEEBu,spare=ammo[1]^0xBEEBBEEBu;
            if(mag<=512&&spare<=100000){
                s.ammo=static_cast<int>(mag);s.reserve=static_cast<int>(spare);
                if(field(item,0x54,s.itemSerial)&&s.itemSerial)s.itemIdentity=item;
            }
        }
        Ownership::ShotSource source;
        s.shotSource=s.weaponMethods&&s.weaponBacklink&&Ownership::CaptureShotSource(base,item,read,source,profile.weapon);
    }
    Word action=0;
    if(field(player,0x19C,manager)&&field(manager,4,action)){
        s.actionType=type(action);s.actionOwner=s.actionType&&field(action,8,owner)&&owner==player;
    }
    NativeThrowableKL2Ownership::Snapshot throwable;
    s.heldThrowable=NativeThrowableKL2Ownership::Capture(base,player,read,throwable,false,profile);
    if(s.heldThrowable)s.throwIdentity=static_cast<Word>(throwable.item);
    if(s.actionOwner&&s.actionType==profile.throwable.actionType&&
       NativeThrowableKL2Ownership::Capture(base,player,read,throwable,true,profile)){
        s.throwAction=true;s.throwIdentity=static_cast<Word>(throwable.item);
    }
    Word finalData=0,finalPlayer=0;
    if(!at(base+profile.player.data,finalData)||finalData!=data||
       !field(data,0x828+4*unsigned(slot),finalPlayer)||finalPlayer!=player)return {};
    return s;
}

}
