#pragma once
#include "native_weapon_kl2_ownership.hpp"

namespace NativeWeaponIntegrationKL2Profile {
namespace Layout=Kl2NativeStartLayout;

constexpr unsigned RigidInnerWorldCall=0x141;
constexpr unsigned FriendlyOriginBlendCall=0x41f,FriendlyOriginFirstShiftCall=0x63a,FriendlyOriginSecondShiftCall=0x654;
constexpr unsigned FriendlyPlayerAimSite=0x6b3,FriendlyEntityAimReturn=0x6e1,FriendlyParametersCall=0xa01;

template<class Read> bool Sites(const Read& read,std::uint32_t base,const Layout::Layout& p){
    using Layout::Bytes;using Layout::DirectCall;using Layout::Pointer;
    const auto& w=p.weapon;
    const auto& i=p.weaponIntegration;
    const auto ff=w.friendlyFire;
    constexpr unsigned char target[]={0x51,0x8b,0x44,0x24,8,0xd9,0x40,4,0xd9,0x5c,0x24,8,0xd9,0x40,8,0xd9,0x1c,0x24};
    constexpr unsigned char pending[]={0xd9,0,0xd9,0x99,0x40,1,0,0},pendingRet[]={0x59,0xc2,4,0};
    constexpr unsigned char pendingUse[]={0xd9,0x96,0x48,1,0,0,0xd9,0x96,0x44,1,0,0,0xd9,0x9e,0x40,1,0,0};
    constexpr unsigned char world[]={0x53,0x8b,0xd9,0x56,0x8b,0x74,0x24,0x0c,0x57,
        0x8d,0x93,0x9c,0,0,0,0x8b,0xfa,0xb9,0x0c,0,0,0,0xf3,0xa5};
    constexpr unsigned char rigid[]={0x8b,0x44,0x24,8,0x81,0xec,0xbc,0,0,0,0x56,0x57,0x8b,0xf9};
    constexpr unsigned char rigidRet[]={0x81,0xc4,0xbc,0,0,0,0xc2,8,0};
    constexpr unsigned char rigidWorld[]={0x8d,0x90,0x80,0,0,0,0x52,0x05,0xe0,0,0,0,0x50,0x8b,0xcb};
    constexpr unsigned char fire[]={0x81,0xec,0x18,1,0,0,0x83,0x3d},fireRest[]={0,0x53,0x55,0x56,0x57};
    constexpr unsigned char ffFire[]={0x81,0xec,0xa0,1,0,0,0x53,0x55,0x56,0x8b,0xf1,0x8b,6,0x8b,0x90,0xc8,2,0,0};
    constexpr unsigned char fireRet[]={0x5f,0x5e,0x5d,0x5b,0x81,0xc4,0x18,1,0,0,0xc3};
    constexpr unsigned char ffRet[]={0x5f,0x5e,0x5d,0x5b,0x81,0xc4,0xa0,1,0,0,0xc3};
    constexpr unsigned char attachment[]={0x57,0x8b,0xf9,0x8b,0x4f,4,0xf7,0x41,0x3c,0,0,0x20,0};
    constexpr unsigned char owner[]={0x8b,0x41,0x5c,0x85,0xc0,0x75,1,0xc3,0x50,0xe8},ownerRet[]={0x83,0xc4,4,0xc3};
    constexpr unsigned char templatePointer[]={0x8b,0xb1,0xc4,0,0,0},templateRet[]={0x8b,0xc6};
    constexpr unsigned char templateSave[]={0x89,0x44,0x24,0x24},marker[]={0x8b,0x88,0xa4,1,0,0};
    constexpr unsigned char category[]={0x8b,0x7c,0x24,0x24,0x8b,0x87,0xac,0,0,0,0xc6,0x44,0x24,0x5c,0,
        0x83,0xf8,7,0x75,5,0xc6,0x44,0x24,0x5c,1,0x83,0xf8,0x0e};
    constexpr unsigned char classLoad[]={0x23,0x05},classCheck[]={0x3b,0x05},classGet[]={0xa1},returnWord[]={0xc3};
    constexpr unsigned char blend[]={0x83,0xec,8,0x53,0x89,0x54,0x24,8,0x89,0x4c,0x24,4,
        0x8b,0x5c,0x24,8,0x8b,0x4c,0x24,0x10,0x8b,0x54,0x24,4};
    constexpr unsigned char shift[]={0x83,0xec,8,0x53,0x89,0x54,0x24,4,0x89,0x4c,0x24,8,
        0x8b,0x5c,0x24,8,0x8b,0x4c,0x24,4,0xd9,1,0xd8,0x4c,0x24,0x10};
    constexpr unsigned char blendRet[]={0x5b,0x83,0xc4,8,0xc2,8,0},shiftRet[]={0x5b,0x83,0xc4,8,0xc2,4,0};
    constexpr unsigned char aim[]={0x81,0xec,0x94,0,0,0,0x56,0x8b,0xf1};
    constexpr unsigned char aimCall[]={0x8d,0x86,0xc8,0,0,0,0x50,0x8b,0xcd},aimEntity[]={0x8b,0x8e,0xfc,0,0,0};
    constexpr unsigned char params[]={0xd9,0x44,0x24,0x0c,0x8b,0xc1,0x8b,0x4c,0x24,4,0xd9,0x58,8};
    constexpr unsigned char paramsRet[]={0xc2,0x4c,0};
    return Bytes(read,w.targetSetter,target)&&Bytes(read,p.camera.bindWorld,world)&&
        Bytes(read,i.rigidBinder,rigid)&&Bytes(read,i.rigidBinder+0x196,rigidRet)&&
        DirectCall(read,i.rigidBinder+RigidInnerWorldCall,p.camera.bindWorld)&&Bytes(read,i.rigidWorldSite,rigidWorld)&&
        DirectCall(read,i.rigidWorldSite+sizeof(rigidWorld),p.camera.cachedWorld)&&
        Bytes(read,w.baseFire,fire)&&Pointer(read,w.baseFire+sizeof(fire),base,i.fireGate)&&
        Bytes(read,w.baseFire+12,fireRest)&&Bytes(read,w.baseFire+0x835,fireRet)&&
        Bytes(read,ff,ffFire)&&Bytes(read,ff+0x12d9,ffRet)&&Bytes(read,w.attachment,attachment)&&
        Bytes(read,i.owner,owner)&&Bytes(read,i.owner+14,ownerRet)&&
        Bytes(read,i.templateGetter+0x2a,templatePointer)&&Bytes(read,i.templateGetter+0xa4,templateRet)&&
        Bytes(read,ff+0x142,templateSave)&&Bytes(read,ff+FriendlyEntityAimReturn,category)&&Bytes(read,ff+0x13c,marker)&&
        Bytes(read,ff+0x7b,classLoad)&&Pointer(read,ff+0x7d,base,i.classMask)&&
        Bytes(read,ff+0x81,classCheck)&&Pointer(read,ff+0x83,base,i.classId)&&Bytes(read,i.playerClassGetter,classGet)&&
        Pointer(read,i.playerClassGetter+1,base,i.playerClass)&&Bytes(read,i.playerClassGetter+5,returnWord)&&
        Bytes(read,i.pendingMuzzle,target)&&Bytes(read,i.pendingMuzzle+sizeof(target),pending)&&
        Bytes(read,i.pendingMuzzle+0x2d,pendingRet)&&Bytes(read,ff+0x1ba,pendingUse)&&
        Bytes(read,i.originBlend,blend)&&Bytes(read,i.originBlend+0x46,blendRet)&&DirectCall(read,ff+FriendlyOriginBlendCall,i.originBlend)&&
        Bytes(read,i.originShift,shift)&&Bytes(read,i.originShift+0x42,shiftRet)&&
        DirectCall(read,ff+FriendlyOriginFirstShiftCall,i.originShift)&&DirectCall(read,ff+FriendlyOriginSecondShiftCall,i.originShift)&&
        Bytes(read,i.playerAim,aim)&&Bytes(read,ff+FriendlyPlayerAimSite,aimCall)&&
        DirectCall(read,ff+FriendlyPlayerAimSite+sizeof(aimCall),i.playerAim)&&Bytes(read,ff+0x6c3,aimEntity)&&
        Bytes(read,i.shotParameters,params)&&Bytes(read,i.shotParameters+0xab,paramsRet)&&
        DirectCall(read,ff+FriendlyParametersCall,i.shotParameters)&&
        Pointer(read,p.skeleton.rigidGeometryType+0x18,base,i.rigidBinder)&&
        Pointer(read,p.player.playerType+0x30,base,i.playerClassGetter)&&
        Pointer(read,w.baseType+0x2cc,base,w.targetSetter)&&Pointer(read,w.friendlyType+0x2cc,base,w.targetSetter)&&
        Pointer(read,w.baseType+0x340,base,w.baseFire)&&Pointer(read,w.friendlyType+0x340,base,ff)&&
        Pointer(read,w.baseType+0x254,base,w.attachment)&&Pointer(read,w.friendlyType+0x254,base,w.attachment)&&
        Pointer(read,w.friendlyType+0x2ec,base,i.templateGetter);
}
}
