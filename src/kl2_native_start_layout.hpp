#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace Kl2NativeStartLayout {
struct Camera {
    std::uint32_t copy,copyReturn,gpuSetter,gpuReturn,cachedWorld,bindWorld;
    std::uint32_t cacheEntry,gpuIndex,playerGetter,cameraGetter;
    std::uint32_t cameraType,entryType,cpuIndex;
};
struct VirtualMethod { std::uint32_t slot,entry; };
struct Stereo {
    VirtualMethod bind,emit,build;
    std::uint32_t bindSite,emitSite;
    std::uint32_t viewType,drawType,postType,addCamera,removeCamera;
};
struct Fence {
    std::uint32_t dispatch,wake,skip,consumer,workerCall,globals,signalImport;
};
struct LocalPlayer { std::uint32_t data,dataType,playerType; };
struct Weapon {
    std::uint32_t handType,targetSetter;
    std::uint32_t baseType,friendlyType,baseFire,friendlyFire,attachment;
    std::uint32_t baseTemplate,friendlyTemplate;
};
struct Movement { std::uint32_t integrate,coverType,groundType; };
struct Menu {
    std::uint32_t getElements,checkDepth,compareDepth,close,dispatch,elementsType;
};
struct Loading {
    std::uint32_t state,beginSlot,endSlot,begin,end,setActive,setComplete,clear;
};
struct Throwable {
    std::uint32_t actionType,componentType,readOnlyEnd;
    std::uint32_t launch,carry,physics,pickup,carryCall,phaseSet,windupCall,releaseCall,launchCall;
    std::uint32_t initialPoseCall,releasePoseCall,scalePosition,scaleFactor;
};
struct Skeleton {
    std::uint32_t modelSpace,bonesType,paletteBinder[3],boneLookup,boneRoleTable,boneByName;
    std::uint32_t paletteConsumer,paletteStore,lastPalette,paletteScratch;
    std::uint32_t geometryType,geometryBinder[3],secondaryGeometryType,rigidGeometryType;
    std::uint32_t appendAttachment,attachActor;
};
struct Interaction {
    std::uint32_t airlockEnter,airlockComplete,airlockAbort,kickDoor,vault;
    std::uint32_t shieldVictim,shieldVictimState,shieldVictimMethod;
};
struct Reload {
    std::uint32_t actionType,start,update,end;
    std::uint32_t getCount,setCount,setFriendlyCount,capacity,setReserve,setFriendlyReserve;
    std::uint32_t fireCall;
};
struct ManualReload {
    std::uint32_t readyGetter,readySetter,complete,completeFriendly,resolveFriendly,notifyFriendly;
    std::uint32_t request,schedule,postAction,prepareRequest,latchRequest,clearGate;
};
struct ReloadRender {
    std::uint32_t packetTypes[2],packetDraw[2],layerType,layerApply,materialType,renderGlobal,fallback;
    std::uint32_t descriptor,descriptorPool;
};
struct Collision {
    std::uint32_t roomRay,queryInit,projectileQuerySite,referenceManager;
    std::uint32_t roomTypes[3],backend,backendTypes[2],backendRay;
};
struct WeaponIntegration {
    std::uint32_t rigidBinder,rigidWorldSite,owner,templateGetter,pendingMuzzle;
    std::uint32_t originBlend,originShift,playerAim,shotParameters,fireGate,playerClassGetter,playerClass,classMask,classId;
};
struct Layout {
    const char* name;
    Camera camera;
    Stereo stereo;
    Fence fence;
    LocalPlayer player;
    Weapon weapon;
    Movement movement;
    Menu menu;
    Loading loading;
    Throwable throwable;
    Skeleton skeleton;
    Interaction interaction;
    Reload reload;
    ManualReload manualReload;
    ReloadRender reloadRender;
    Collision collision;
    std::uint32_t playerControl;
    WeaponIntegration weaponIntegration;
};
inline constexpr Layout Standard{
    "standard",
    {0x47E340,0x278E80,0x316520,0x3C1E80,0x4A1E90,0x442FA0,0x1500C0,0xAF4D80,0x260B00,0x2A0500,
        0x79BEB4,0x79A048,0xAF4D7C},
    {{0x79755C,0x26B570},{0x79A058,0x278DA0},{0x799DF4,0x3C1610},0x3C1DEB,0x3C184E,
        0x799D3C,0x799DB4,0x799AF4,0x395520,0x44C720},
    {0x26E55D,0x161373,0x1613AC,0x3C1C30,0x161399,0x9D2640,0x7100FC},
    {0x9D265C,0x7BEE6C,0x7B45F4},
    {0x72A6C0,0x136DC0,0x7A3E6C,0x7C042C,0x355A60,0x0CB7A0,0x3CB080,0x7A4CE4,0x7BF61C},
    {0x371C70,0x7B5B6C,0x7B56BC},
    {0x2629E,0x2632A,0x5EBF8,0x0BBEF,0x4CAC93,0x7B7DC8},
    {0xB64638,0x799B64,0x799B68,0x165500,0x1E2080,0x165542,0x1658CE,0x1E2092},
    {0x7B5224,0x7C823C,0x8DA000,
        0x161A10,0x2EA500,0x5FE8D0,0x714D,0x14E22C,0x2D0748,0x2D0795,0x2D0C5B,0x2D0C85,
        0x2D0886,0x2D0C2F,0x8CF0,0x729010},
    {0x43DC10,0x799FD0,{0x9FC10,0x3E04F0,0x389190},0x1575A0,0x9DA798,0x1A7E20,
        0x3D56C5,0x3D56E4,0xB1BE48,0xB1B248,
        0x799ED4,{0x1500C0,0x4731F0,0x4B2BC0},0x799F94,0x79A00C,0x1670D0,0x3E06C0},
    {0x7B50EC,0x7B5154,0x7B5120,0x7B50B8,0x7B5188,0x7B3BAC,0x2A5E20,0x3DA000},
    {0x7B5534,0x1455F0,0x135010,0x340300,0x111F50,0x477A00,0x2F4F30,0x2C93D0,0x94180,0x4BE2C0,0x88C38},
    {0x41C1A0,0x402320,0x259AD0,0x49E040,0x4CCDE0,0x40290,0x18AF50,0x25F270,0x25F2EE,0x3E5600,0x34C040,0x261EA0},
    {{0x7982A4,0x797E3C},{0x6F520,0xFD10},0x797D48,0x4E7370,0x797A84,0xB144B8,0x363A10,0x170B50,0xAAC7B0},
    {0x228A0,0x27100,0xCD603,0xA0FF90,{0x7A0764,0x7A0A6C,0x7A131C},0xF8C868,{0x79A13C,0x79A1D4},0x3DAA80},
    0x1E95B0,
    {0x1195D0,0x0A4AFC,0x2EE930,0x2ED320,0x77650,0x1F8FB0,0x2B8200,
        0x2DD830,0x348900,0x11351E8,0x0A7C60,0x1148C7C,0x113A89C,0x113A898}
};
// Edition-specific addresses for the supplied Low Violence executable.
inline constexpr Layout LowViolence{
    "low_violence",
    {0x1A9A10,0x262250,0x21A130,0x48E230,0x1E1850,0x23C3A0,0x2C82C0,0xAF4D88,0x1A9830,0x428A40,
        0x79BF84,0x79A118,0xAF4D84},
    {{0x79762C,0x1BA9C0},{0x79A128,0x262170},{0x799EC4,0x133E90},0x48E19B,0x1340CE,
        0x799E0C,0x799E84,0x799BC4,0x395060,0x4E45A0},
    {0x44109D,0x197283,0x1972BC,0x48DFE0,0x1972A9,0x9D2648,0x7100FC},
    {0x9D2664,0x7BEF2C,0x7B46BC},
    {0x72E058,0x278FB0,0x7A3F3C,0x7C04EC,0x45DFE0,0x08C330,0x25F1E0,0x7A4DB4,0x7BF6DC},
    {0x09C310,0x7B5C3C,0x7B5784},
    {0x1D63BE,0x1D644A,0x277808,0x21AE2F,0x4579B3,0x7B7E98},
    {0xB64648,0x799C34,0x799C38,0x3FBCD0,0x45CBF0,0x3FBD12,0x3FC09E,0x45CC02},
    {0x7B52F0,0x7C82FC,0x8D7000,
        0x2D8C20,0x237600,0x5FE980,0xC0ED,0x1B5BCC,0xC508,0xC555,0xCA1B,0xCA45,
        0xC646,0xC9EF,0x107540,0x75BCD0},
    {0x0D9670,0x79A0A0,{0x28ED20,0x1CC680,0x3E8F40},0x0E1400,0x9DA7A0,0x06E7A0,
        0x2E5D15,0x2E5D34,0xB1BE58,0xB1B258,
        0x799FA4,{0x2C82C0,0x0620E0,0x3EC470},0x79A064,0x79A0DC,0x3D96A0,0x304250},
    {0x7B51B8,0x7B5220,0x7B51EC,0x7B5184,0x7B5254,0x7B3C74,0x23CE10,0x1FA7D0},
    {0x7B55FC,0x3993F0,0x42F3F0,0x2A3E70,0x4498B0,0x301240,0x39EB40,0x3B8150,0x23D460,0x242D90,0x3BC418},
    {0x308040,0x0F7D50,0x4FE110,0x1B3B00,0x250D30,0x28C020,0x18550,0x155830,0x1558AE,0x4A92E0,0x49B850,0x2A12E0},
    {{0x798374,0x797F0C},{0x7CF30,0x15DB40},0x797E18,0x2C7DC0,0x797B54,0xB144C8,0x3C9ED0,0x47E350,0xAAC7B8},
    {0x17F410,0x30D80,0x2201A3,0xA0FF98,{0x7A0834,0x7A0B3C,0x7A13EC},0xF8C878,{0x79A20C,0x79A2A4},0x37DE40},
    0x358E50,
    {0x211120,0x26E35C,0x17E0D0,0x502370,0x56D20,0x3C5420,0x4FE460,
        0x4AD000,0x123730,0x11351F8,0x106DC0,0x1148C8C,0x113A8AC,0x113A8A8}
};
inline constexpr const char* LowViolenceSha256="af2cc87512d9adf2f5ab0e2793e4c5b12771abd60c2dcdd68abf0abec0a2d88b";

template<class Identity>
const Layout* Find(const Identity& identity){
    if(identity.Supported())return &Standard;
    if(identity.IsLowViolence()&&identity.valveSignatureValid&&identity.lowViolenceLayoutMatched)
        return &LowViolence;
    return nullptr;
}

template<class Read,std::size_t N>
bool Bytes(const Read& read,std::uint32_t rva,const unsigned char (&expected)[N]){
    unsigned char actual[N]{};
    return read(rva,actual,N)&&!std::memcmp(actual,expected,N);
}
template<class Read>
bool Pointer(const Read& read,std::uint32_t at,std::uint32_t base,std::uint32_t rva){
    std::uint32_t value=0;
    return read(at,&value,sizeof(value))&&std::uint64_t(value)==std::uint64_t(base)+rva;
}
template<class Read>
bool DirectCall(const Read& read,std::uint32_t at,std::uint32_t target){
    unsigned char opcode=0;std::int32_t displacement=0;
    return read(at,&opcode,1)&&opcode==0xe8&&read(at+1,&displacement,sizeof(displacement))&&
        std::int64_t(at)+5+displacement==target;
}
template<class Read>
bool CameraCore(const Read& read,std::uint32_t base,const Camera& p){
    constexpr unsigned char copy[]={0x51,0x53,0x55,0x56,0x8b,0xf1,0x57,0x8b,0x7c,0x24,0x18,0x8d,0x5e,0x24,0x53,0x89,0xbe,0x4c,1,0,0};
    constexpr unsigned char gpu[]={0x83,0xec,8,0x8b,0x44,0x24,0x0c,0xd9,0x40,4};
    constexpr unsigned char cached[]={0x56,0x8b,0x74,0x24,8,0x8b,0xc1,0x57,0x8d,0xb8,0x9c,0,0,0,0xb9,0x0c,0,0,0,0xf3,0xa5};
    constexpr unsigned char bind[]={0x53,0x8b,0xd9,0x56,0x8b,0x74,0x24,0x0c,0x57,0x8d,0x93,0x9c,0,0,0};
    constexpr unsigned char mov[]={0xa1}, tail[]={0x83,0xec,0x30};
    return Bytes(read,p.copy,copy)&&DirectCall(read,p.copyReturn-5,p.copy)&&
        Bytes(read,p.gpuSetter,gpu)&&DirectCall(read,p.gpuReturn-5,p.gpuSetter)&&
        Bytes(read,p.cachedWorld,cached)&&Bytes(read,p.bindWorld,bind)&&
        Bytes(read,p.cacheEntry,mov)&&Pointer(read,p.cacheEntry+1,base,p.gpuIndex)&&Bytes(read,p.cacheEntry+5,tail);
}
template<class Read>
bool CameraAnchors(const Read& read,const Camera& p){
    constexpr unsigned char player[]={0x8b,0x44,0x24,4,0x8a,0x84,8,0x98,8,0,0,0x3c,0xff};
    constexpr unsigned char camera[]={0x8b,0x81,0xd0,0x0b,0,0,0xc3};
    return Bytes(read,p.playerGetter,player)&&Bytes(read,p.cameraGetter,camera);
}
template<class Read>
bool StereoSites(const Read& read,const Stereo& p){
    constexpr unsigned char bind[]={0x8b,0x13,0x8b,0x82,8,1,0,0,0x8b,0xcb,0x89,0x7c,0x24,0x14,0xff,0xd0};
    constexpr unsigned char emit[]={0x55,0x8d,0x84,0x24,0xd8,0x2c,2,0,0x50,0x6a,0,0x53,0xff,0xd2};
    return Bytes(read,p.bindSite,bind)&&Bytes(read,p.emitSite,emit);
}
template<class Read>
bool StereoSlots(const Read& read,std::uint32_t base,const Stereo& p){
    return Pointer(read,p.bind.slot,base,p.bind.entry)&&Pointer(read,p.emit.slot,base,p.emit.entry)&&Pointer(read,p.build.slot,base,p.build.entry);
}
template<class Read>
bool StereoRegistration(const Read& read,std::uint32_t base,const Layout& p){
    const auto& stereo=p.stereo;
    constexpr unsigned char addCamera[]={0x8b,0xf1,0x8b,0xbc,0x24,0x9c,0,0,0,0x8b,0x47,4,0x8b,0x16,0x50,0x8b,0x42,0x34,0xff,0xd0};
    constexpr unsigned char removeCamera[]={0x56,0x57,0x8b,0xf9,0x8b,0x4f,0x74,0x33,0xf6,0x85,0xc9,0x74,0x58,0x8b,0x54,0x24,0x0c,0x8d,0x47,0x78,0x39,0x10};
    constexpr unsigned char returnCamera[]={0xc2,4,0};
    if(stereo.drawType+0x40!=stereo.build.slot||p.camera.entryType+0x10!=stereo.emit.slot||
       !Pointer(read,stereo.viewType+0x58,base,stereo.bind.entry)||!Pointer(read,stereo.postType+0x10,base,stereo.bind.entry)||
       !Bytes(read,stereo.addCamera+0x2b,addCamera)||!Bytes(read,stereo.addCamera+0xa7,returnCamera)||
       !Bytes(read,stereo.removeCamera,removeCamera)||!Bytes(read,stereo.removeCamera+0x22,returnCamera))return false;
    constexpr unsigned char dirtyCurve[]={0x8b,0x54,0x24,4,0x83,0xea,0,0xb8,1,0,0,0};
    constexpr unsigned char commitTable[]={0x56,0x8b,0xf1,0x8b,6,0x8b,0x50,0x30,0x57,0x33,0xff,0xff,0xd2};
    for(unsigned channel=0;channel<3;++channel){
        std::uint32_t entry=0;unsigned char dirtyFlag=0;
        if(!read(stereo.postType+0x34+4*channel,&entry,sizeof(entry))||entry<base||
           !Bytes(read,entry-base,dirtyCurve)||!read(entry-base+24,&dirtyFlag,1)||dirtyFlag!=0xed+channel)return false;
    }
    std::uint32_t commit=0;
    return read(stereo.postType+0x58,&commit,sizeof(commit))&&commit>=base&&Bytes(read,commit-base,commitTable);
}
template<class Read>
bool RendererFenceSites(const Read& read,std::uint32_t base,const Fence& p){
    constexpr unsigned char dispatch[]={0x8b,0x8e,0xd4,0x11,0,0,0x51,0xc6,0x86,0xb4,0x11,0,0,0,0xc6,0x86,0xb6,0x11,0,0,0,0xff,0x15};
    constexpr unsigned char wake[]={0xff,0xd3,0x8a,0x86,0xa8,0x11,0,0,0x84,0xc0,0x75,0x2d};
    constexpr unsigned char skip[]={0x8a,0x96,0xaa,0x11,0,0,0x84,0xd2,0x75,0x14,0x8b,0x86,0xc4,0x11,0,0};
    constexpr unsigned char mov[]={0xa1},entry[]={0x81,0xec,0xb4,9,0,0,0x53};
    constexpr unsigned char workerTail[]={0x8b,0x8e,0xc4,0x11,0,0};
    return Bytes(read,p.dispatch,dispatch)&&Pointer(read,p.dispatch+sizeof(dispatch),base,p.signalImport)&&
        Bytes(read,p.wake,wake)&&Bytes(read,p.skip,skip)&&Bytes(read,p.consumer,mov)&&
        Pointer(read,p.consumer+1,base,p.globals)&&Bytes(read,p.consumer+5,entry)&&
        DirectCall(read,p.workerCall,p.consumer)&&Bytes(read,p.workerCall+5,workerTail);
}
}
