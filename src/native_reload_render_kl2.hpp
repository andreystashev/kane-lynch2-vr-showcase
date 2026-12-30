#pragma once
// Included inside the reload adapter's private namespace. These callbacks
// replay rigid magazine primitives inside a freshly owned native draw pass.
// Every cached packet is requalified through its inventory generation and
// the exact resource/material graph; no render state survives its own pass.
using PacketDraw=void(__thiscall*)(void*,void*);
using LayerApply=void(__thiscall*)(void*,std::uintptr_t,std::uintptr_t,std::uintptr_t,void*);
using SetWorld=void(__thiscall*)(void*,const CameraPose*);
PacketDraw originalPacket[2]{};LayerApply originalLayer=nullptr;
SetWorld renderWorld=nullptr;
std::atomic<bool> nativeRenderReady{false};
struct ClipPacket {std::uintptr_t extra=0,player=0,item=0,model=0;CameraPose source{},tip{};DWORD tick=0;std::uint32_t reference=0,root=0;};
struct LayerPacket {void* layer=nullptr;std::uintptr_t material=0,bindings=0,extra=0;void* state=nullptr;};
thread_local ClipPacket clipPacket;
thread_local LayerPacket layerPacket;
thread_local bool replayingClip=false;
struct RecentClip {ClipPacket packet{};};
thread_local RecentClip recentClips[64];
thread_local unsigned recentClipCursor=0;
// A gun can contain several clip primitives/material layers. Keeping only
// the most recently visited WORLD loses the other pieces of its magazine.
void RememberClipPacket(const ClipPacket& packet){
    for(auto& recent:recentClips)if(recent.packet.extra==packet.extra){recent.packet=packet;return;}
    recentClips[recentClipCursor++%std::size(recentClips)].packet=packet;
}
ClipPacket CurrentClipPacket(std::uintptr_t extra){
    if(clipPacket.extra==extra)return clipPacket;
    for(const auto& recent:recentClips)if(recent.packet.extra==extra&&GetTickCount()-recent.packet.tick<=150)return recent.packet;
    return {};
}
struct PersistentClip {
    ClipPacket packet{};LayerPacket layer{};
    NativeDualKL2Ownership::ReferenceToken lifetime{};
    std::uint64_t graph=0,generation=0;std::uint32_t scene=0;
    unsigned index=0;bool shadow=false,valid=false;
};
thread_local PersistentClip persistentClips[128];
thread_local unsigned persistentClipCursor=0;
struct ClipProbe {std::uintptr_t extra=0,layer=0,material=0,bindings=0;std::uint32_t scene=0;DWORD tick=0;};
thread_local ClipProbe clipProbes[64];thread_local unsigned clipProbeCursor=0;
struct ClipPass {std::uintptr_t state=0;std::uint64_t pair=0,generation=0;bool shadow=false;};
thread_local ClipPass lastForeignClipPass;
std::atomic<std::uintptr_t> renderedClipModel{0};
std::atomic<DWORD> renderedClipTick{0};

// The native extra/mesh are not copied and never gain an invented lifetime.
// The source must still be an owned inventory entry, with the original pool
// generation. A scene transition, deleted/reused item or changed render graph
// retires the record before any native callback is used.
bool ClipInventorySource(ClipPacket& packet,NativeDualKL2Ownership::ReferenceToken& lifetime,const NativeDualKL2Ownership::Inventory* sharedInventory=nullptr){
    namespace S=NativeDualKL2Ownership;S::Inventory inventory;
    std::uint32_t model=0,root=0,reference=0,owner=0,playerRoot=0,playerReference=0;
    if(!packet.player)return false;if(sharedInventory)inventory=*sharedInventory;
    else if(!S::CaptureInventory(image,packet.player,Read,inventory,nativeLayout->player))return false;
    // Native switching can replace the item wrapper while retaining its
    // generation-checked geometry/reference. Resolve that exact identity in
    // today's inventory; an old wrapper address is not a lifetime token.
    std::uintptr_t resolved=0;
    for(unsigned n=0;n<inventory.count;++n){const auto item=inventory.slots[n][2];
        if(!item||!Value(item+0xC4,model)||model!=packet.model||!Value(item+4,root)||root!=packet.root||
           !Value(item+0x54,reference)||reference!=packet.reference)continue;
        if(resolved&&resolved!=item)return false;resolved=item;
    }
    if(!resolved)return false;packet.item=resolved;
    return
        O::Firearm(image,packet.item,Read,nativeLayout->weapon)&&Value(packet.item+0xC4,model)&&model==packet.model&&
        Value(packet.item+4,root)&&root==packet.root&&Value(packet.item+0x54,reference)&&reference==packet.reference&&
        S::Reference(image,packet.item,packet.root,Read,reference,&lifetime,nativeLayout->collision.referenceManager)&&
        Value(packet.player+4,playerRoot)&&S::Reference(image,packet.player,playerRoot,Read,playerReference,nullptr,nativeLayout->collision.referenceManager)&&
        Value(packet.item+0x5C,owner)&&owner==playerReference;
}
bool ClipGraph(const ClipPacket& packet,const LayerPacket& layer,unsigned index,std::uint64_t& output){
    std::uint64_t hash=1469598103934665603ull;
    const auto mix=[&](std::uint32_t value){hash^=value;hash*=1099511628211ull;};
    const auto field=[&](std::uintptr_t at,std::uint32_t& value){if(!Value(at,value))return false;mix(value);return true;};
    std::uint32_t vt=0,entry=0,mesh=0,geometry=0;
    if(index>1||!field(packet.extra,vt)||vt!=image+nativeLayout->reloadRender.packetTypes[index]||
       !field(packet.extra+4,mesh)||!field(packet.extra+0xC,entry)||!field(entry+0x198,geometry))return false;
    // Prove this descendant still belongs to the same item, without requiring
    // that stored inventory weapon to occupy the currently selected hand.
    std::uintptr_t seen[8]{};bool rootFound=false;
    for(unsigned n=0;n<std::size(seen)&&geometry;++n){
        for(unsigned p=0;p<n;++p)if(seen[p]==geometry)return false;seen[n]=geometry;
        if(geometry==packet.root){std::uint32_t owner=0;if(!Value(geometry+0x60,owner)||owner!=packet.item)return false;rootFound=true;break;}
        std::uint32_t parent=0;if(!field(geometry+0x50,parent))return false;geometry=parent;
    }
    if(!rootFound)return false;
    std::uint32_t actualGeometry=0;if(!Value(entry+0x198,actualGeometry))return false;
    ReloadPartsKL2::Part part;ReloadPartsKL2::Trace trace;
    if(!ReloadPartsKL2::Inspect(image,entry,packet.extra,actualGeometry,Read,part,&trace)||part.kind!=ReloadPartsKL2::Kind::Magazine)return false;
    for(const auto value:{trace.primitiveId,trace.primitive,trace.resourceId,trace.resource,trace.namesId,trace.names,trace.bindId,trace.bind,trace.bone})mix(value);
    // Native6F520/FD10 read index ranges at mesh+1C/+28, NumVertices
    // at+38 and a vertex-source argument at+3C. Native19FEC0 consumes
    // the ranges and NumVertices; its other two arguments are unused.
    std::uint32_t ranges=0,rangeCount=0,gpu=0;
    if(!field(mesh+0x1C,rangeCount)||!rangeCount||rangeCount>64||!field(mesh+0x28,ranges)||
       !field(mesh+0x38,gpu)||!gpu||!field(mesh+0x3C,gpu))return false;
    for(unsigned n=0;n<rangeCount*2;++n)if(!field(ranges+n*4,gpu))return false;
    std::uint32_t layerFields[4]{};
    if(!Read(reinterpret_cast<std::uintptr_t>(layer.layer),layerFields,sizeof(layerFields))||layerFields[0]!=image+nativeLayout->reloadRender.layerType)return false;
    for(auto value:layerFields)mix(value);mix(std::uint32_t(layer.material));mix(std::uint32_t(layer.bindings));
    std::uint32_t renderer=0,device=0,apply=0;
    if(!field(layerFields[3]+0x14,renderer)||!field(renderer+0x14,device)||!field(device,vt)||
       !field(vt+0x104,apply)||apply<image||apply>image+0x700000)return false;
    // Validate both bounded callback lists traversed by native4E7370.
    const auto callbacks=[&](std::uintptr_t countAt,std::uintptr_t listAt){
        std::uint32_t count=0,list=0,object=0,objectVt=0,apply=0;
        if(!field(countAt,count)||count>64||!field(listAt,list))return false;
        for(unsigned n=0;n<count;++n)if(!field(list+n*4,object)||!field(object,objectVt)||
            objectVt<image||objectVt>image+0x900000||!field(objectVt+4,apply)||apply<image||apply>image+0x700000)return false;
        return true;
    };
    if(!callbacks(layer.bindings+0x10,layer.bindings+0x14))return false;
    std::uint8_t branch=0;std::uint32_t definition=0,material=0;
    if(!O::Read(layerFields[2]+0x82,branch,Read)||branch>16)return false;mix(branch);
    if(!field(layerFields[2]+0xC+branch*4,definition)||!field(definition+8,material)||
       !callbacks(material+0x10,material+0x14))return false;
    // NAME objects identify the original material instance, not state+14,
    // which is overwritten by ApplyLayer for every primitive.
    std::uint32_t name=0;if(!field(layer.material,vt)||vt!=image+nativeLayout->reloadRender.materialType||!field(layer.material+4,name))return false;
    output=hash;return true;
}
void RememberPersistentClip(const ClipPacket& packet,const LayerPacket& layer,unsigned index,bool shadow){
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    std::uint64_t pair=0,generation=0;if(!NativeHandsKL2::DrawFrameActive(pair,&generation)||!pair||!generation)return;
    for(auto& cached:persistentClips)if(cached.valid&&cached.packet.extra==packet.extra&&cached.packet.model==packet.model&&
        cached.packet.root==packet.root&&cached.packet.reference==packet.reference&&cached.packet.player==packet.player&&
        cached.layer.layer==layer.layer&&cached.layer.material==layer.material&&cached.layer.bindings==layer.bindings&&
        cached.shadow==shadow&&cached.scene==scene){
        cached.packet=packet;cached.generation=generation;return;
    }
    for(const auto& probe:clipProbes)if(probe.extra==packet.extra&&probe.layer==reinterpret_cast<std::uintptr_t>(layer.layer)&&
        probe.material==layer.material&&probe.bindings==layer.bindings&&probe.scene==scene&&GetTickCount()-probe.tick<1000)return;
    clipProbes[clipProbeCursor++%std::size(clipProbes)]={packet.extra,reinterpret_cast<std::uintptr_t>(layer.layer),layer.material,layer.bindings,scene,GetTickCount()};
    PersistentClip next;next.packet=packet;next.layer=layer;next.layer.state=nullptr;next.index=index;next.shadow=shadow;
    next.scene=scene;next.generation=generation;
    if(!ClipInventorySource(next.packet,next.lifetime)||!ClipGraph(next.packet,layer,index,next.graph))return;
    next.valid=true;
    for(auto& cached:persistentClips)if(cached.valid&&cached.packet.extra==packet.extra&&cached.layer.layer==layer.layer&&
        cached.layer.material==layer.material&&cached.layer.bindings==layer.bindings&&cached.shadow==shadow){cached=next;return;}
    persistentClips[persistentClipCursor++%std::size(persistentClips)]=next;
}

CameraPose Grasp(const CameraPose& palm,unsigned hand,float units){
    CameraPose out;
    // MCP frame: right=fingers, up=thumb, forward=palm normal. Its normal
    // was previously (incorrectly) treated as the magazine's long axis.
    out.basis={palm.basis.up,palm.basis.right,palm.basis.forward};
    out.position=Add(palm.position,Scale(Add(Scale(palm.basis.right,.018f),Scale(palm.basis.forward,hand?.012f:-.012f)),units));
    return out;
}
CameraPose Feed(const CameraPose& grip,float units,float length=.065f){auto pose=grip;pose.position=Add(pose.position,Scale(pose.basis.forward,length*units));return pose;}
CameraPose FingerLocal(const NativeHandsKL2::VisualFrame& hands,unsigned side){
    auto local=Grasp(PalmLocal(hands,side),side,hands.unitsPerMetre);
    AcquireSRWLockShared(&lock);if(side<2&&fingerAnchors.player==hands.player&&fingerAnchors.rig==hands.model&&fingerAnchors.rest==hands.rest&&fingerAnchors.valid[side]){
        local=fingerAnchors.metres[side];local.position=Scale(local.position,hands.unitsPerMetre);}ReleaseSRWLockShared(&lock);return local;
}
CameraPose SafeFingerLocal(const NativeHandsKL2::VisualFrame& hands,unsigned side,Vec3 half){
    auto local=FingerLocal(hands,side);CameraPose safe;
    if(GripFingersKL2::ClearContact(local,PalmLocal(hands,side),half,hands.unitsPerMetre,safe))local=safe;return local;
}
CameraPose CavityWorld(const NativeHandsKL2::VisualFrame& hands,unsigned side,const CameraPose& wrist){return NativeWeaponKL2Math::ToWorld(wrist,FingerLocal(hands,side));}
CameraPose MagazineGrip(const NativeHandsKL2::VisualFrame& hands,unsigned side,const CameraPose& wrist,const NativePartContacts& parts){
    const auto local=parts.receiver?SafeFingerLocal(hands,side,parts.magHalf):FingerLocal(hands,side);return NativeWeaponKL2Math::ToWorld(wrist,local);
}
void LateHands(PhysicalReloadKL2::Visual& out,std::uintptr_t actualState=0){
    NativeHandsKL2::VisualFrame hands;
    const bool shadow=actualState&&NativeCameraKL2::OwnShadowCasterDraw(actualState);
    const bool haveHands=shadow?NativeHandsKL2::SnapshotShadowVisual(actualState,hands):(NativeHandsKL2::SnapshotDrawVisual(hands)||NativeHandsKL2::SnapshotVisual(hands));
    if(!out.gunValid||!haveHands||hands.player!=out.player||hands.recenterAck!=out.reference||
       hands.weaponHand!=1-out.hand||GetTickCount()-hands.tick>150||!hands.tracked[hands.weaponHand])return;
    const auto& wrist=hands.finalWrist[hands.weaponHand];const auto remap=[&](const CameraPose& pose){return NativeWeaponKL2Math::ToWorld(wrist,NativeWeaponKL2Math::ToLocal(out.weaponWrist,pose));};
    out.receiver=remap(out.receiver);out.slide=remap(out.slide);out.gun=remap(out.gun);
    if(out.held){if(out.phase==PhysicalReloadKL2::Phase::Finishing||out.phase==PhysicalReloadKL2::Phase::Seated)out.magazine=remap(out.magazine);
        else if(hands.controllerValid[out.hand]){const auto hand=hands.tracked[out.hand]?hands.finalWrist[out.hand]:hands.controllerWrist[out.hand];
            NativePartContacts parts;AcquireSRWLockShared(&lock);parts=partContacts;ReleaseSRWLockShared(&lock);
            if(parts.item!=out.item)parts={};out.magazine=Feed(MagazineGrip(hands,out.hand,hand,parts),out.units,parts.receiver?parts.feedLength:.065f);}}
    out.weaponWrist=wrist;
}
unsigned ClipCopies(const ClipPacket& packet,const PhysicalReloadKL2::Visual& v,CameraPose* poses){
    unsigned count=0;
    const auto add=[&](const CameraPose& tip){if(count<26&&ValidatePose(tip,.05f))poses[count++]=NativeWeaponKL2Math::ToWorld(tip,NativeWeaponKL2Math::ToLocal(packet.tip,packet.source));};
    if(v.inserted)poses[count++]=packet.source;
    if(v.held)add(v.magazine);
    for(const auto& world:v.world)if(world.valid&&world.model==packet.model)add(world.pose);
    return count;
}
void __fastcall ApplyLayer(void* self,void*,std::uintptr_t material,std::uintptr_t bindings,std::uintptr_t extra,void* state){
    originalLayer(self,material,bindings,extra,state);
    layerPacket={self,material,bindings,extra,state};
}
// Mesh remapping and the deferred packet can run on opposite sides of
// an eject/insert tick. Latch one visual for this draw pair. Tracking is
// still applied late to a local copy, independently for each eye.
const PhysicalReloadKL2::Visual& MagazineVisual(std::uintptr_t actual){
    struct Snapshot {
        std::uint64_t pair=0,generation=0;
        std::uint32_t itemRef=0,owner=0;
        PhysicalReloadKL2::Visual visual{};
    };
    thread_local Snapshot cache;
    std::uint64_t pair=0,generation=0;
    const bool drawing=actual&&NativeHandsKL2::DrawFrameActive(pair,&generation)&&pair&&generation;
    AcquireSRWLockShared(&lock);
    auto& v=cache.visual;
    if(!drawing||cache.pair!=pair||cache.generation!=generation||!v.gunValid||!view.gunValid||
       v.player!=view.player||v.item!=view.item||v.scene!=view.scene||v.reference!=view.reference||
       v.otherCylinder!=view.otherCylinder||v.otherGeneration!=view.otherGeneration||
       cache.itemRef!=viewItemReference||cache.owner!=supplyGeneration||GetTickCount()-v.tick>150){
        cache.pair=drawing?pair:0;cache.generation=generation;cache.owner=supplyGeneration;
        cache.itemRef=viewItemReference;v=view;
    }
    ReleaseSRWLockShared(&lock);
    return v;
}
void DrawStoredMagazines(void* state,const LayerPacket& restoreLayer){
    const auto actual=reinterpret_cast<std::uintptr_t>(state);
    const bool shadow=NativeCameraKL2::OwnShadowCasterDraw(actual);
    if(replayingClip||!nativeRenderReady||!renderWorld||!Permission()||
       (!shadow&&!NativeCameraKL2::OwnEyeDraw(actual)))return;
    const auto& v=MagazineVisual(actual);
    bool haveWorld=false;for(const auto& magazine:v.world)if(magazine.valid){haveWorld=true;break;}
    if(!haveWorld)return;
    std::uint64_t pair=0,generation=0;std::uintptr_t player=0;
    if(!v.player||GetTickCount()-v.tick>150||!O::CurrentPlayer(image,Read,player,nativeLayout->player)||player!=v.player||
       !NativeHandsKL2::DrawFrameActive(pair,&generation)||!pair||!generation||
       restoreLayer.state!=state||!restoreLayer.layer)return;
    if(lastForeignClipPass.state==actual&&lastForeignClipPass.pair==pair&&
       lastForeignClipPass.generation==generation&&lastForeignClipPass.shadow==shadow)return;
    lastForeignClipPass={actual,pair,generation,shadow};
    std::uint32_t currentModel=0;if(v.item)Value(v.item+0xC4,currentModel);
    bool any=false;for(const auto& cached:persistentClips)if(cached.valid&&cached.shadow==shadow&&cached.packet.model!=currentModel){
        for(const auto& magazine:v.world)if(magazine.valid&&magazine.model==cached.packet.model){any=true;break;}if(any)break;
    }
    if(!any)return;
    NativeDualKL2Ownership::Inventory inventory;if(!NativeDualKL2Ownership::CaptureInventory(image,v.player,Read,inventory,nativeLayout->player))return;
    CameraPose before;if(!Read(actual+0x9C,&before,sizeof(before)))return;
    replayingClip=true;bool changed=false;
    struct SourceProof {ClipPacket packet{};NativeDualKL2Ownership::ReferenceToken lifetime{};bool valid=false;};
    SourceProof sources[24]{};unsigned sourceCount=0;
    for(auto& cached:persistentClips){
        if(!cached.valid||cached.shadow!=shadow)continue;
        if(cached.scene!=v.scene||cached.packet.player!=v.player){cached.valid=false;continue;}
        // Selected-weapon pieces already draw through their ordinary native
        // pass. Only the dropped magazines of a stored weapon need this path.
        if(cached.packet.model==currentModel)continue;
        std::uint64_t latest=0;for(const auto& piece:persistentClips)if(piece.valid&&piece.shadow==shadow&&piece.scene==cached.scene&&
            piece.packet.player==cached.packet.player&&piece.packet.model==cached.packet.model&&piece.packet.reference==cached.packet.reference&&
            piece.packet.root==cached.packet.root)latest=std::max(latest,piece.generation);
        // One coherent last native draw includes all simultaneously visible
        // plastic/metal pieces. Previously seen alternative LODs stay out.
        if(cached.generation!=latest)continue;
        bool needed=false;for(const auto& magazine:v.world)if(magazine.valid&&magazine.model==cached.packet.model){needed=true;break;}
        if(!needed)continue;
        const SourceProof* proof=nullptr;
        for(unsigned n=0;n<sourceCount;++n)if(sources[n].packet.model==cached.packet.model&&sources[n].packet.root==cached.packet.root&&
            sources[n].packet.reference==cached.packet.reference){proof=&sources[n];break;}
        if(!proof&&sourceCount<std::size(sources)){auto& next=sources[sourceCount++];next.packet=cached.packet;
            next.valid=ClipInventorySource(next.packet,next.lifetime,&inventory);proof=&next;}
        std::uint64_t graph=0;
        if(proof&&proof->valid)cached.packet.item=proof->packet.item;
        if(!proof||!proof->valid||!NativeDualKL2Ownership::Same(proof->lifetime,cached.lifetime)||
           !ClipGraph(cached.packet,cached.layer,cached.index,graph)||graph!=cached.graph){cached.valid=false;continue;}
        if(shadow&&!NativeCameraKL2::GuardTrackedShadow(actual))continue;
        // Camera, projection and all other pass data stay current. The
        // packet's own submesh supplies the native draw range.
        for(const auto& magazine:v.world)if(magazine.valid&&magazine.model==cached.packet.model&&ValidatePose(magazine.pose,.05f)){
            const auto pose=NativeWeaponKL2Math::ToWorld(magazine.pose,NativeWeaponKL2Math::ToLocal(cached.packet.tip,cached.packet.source));
            renderWorld(state,&pose);originalLayer(cached.layer.layer,cached.layer.material,cached.layer.bindings,cached.layer.extra,state);
            originalPacket[cached.index](reinterpret_cast<void*>(cached.packet.extra),state);changed=true;
        }
    }
    if(changed){renderWorld(state,&before);originalLayer(restoreLayer.layer,restoreLayer.material,restoreLayer.bindings,restoreLayer.extra,state);}
    replayingClip=false;
}
void DrawMagazinePacket(void* self,void* state,unsigned index){
    const auto native=[&](){originalPacket[index](self,state);};
    const auto packet=CurrentClipPacket(reinterpret_cast<std::uintptr_t>(self));const auto layer=layerPacket;const auto actual=reinterpret_cast<std::uintptr_t>(state);
    const auto ordinary=[&](){native();DrawStoredMagazines(state,layer);};
    if(replayingClip||!nativeRenderReady||!renderWorld||!Permission()||packet.extra!=reinterpret_cast<std::uintptr_t>(self)||layer.extra!=packet.extra||layer.state!=state||GetTickCount()-packet.tick>150||
       (!NativeCameraKL2::OwnEyeDraw(actual)&&!NativeCameraKL2::OwnShadowCasterDraw(actual))||!O::HeldBy(image,packet.player,packet.item,1,Read,*nativeLayout)){ordinary();return;}
    std::uint32_t vt=0;if(!Value(packet.extra,vt)||vt!=image+nativeLayout->reloadRender.packetTypes[index]){ordinary();return;}
    std::uint32_t model=0,reference=0,root=0;
    if(!Value(packet.item+0xC4,model)||model!=packet.model||!Value(packet.item+0x54,reference)||reference!=packet.reference||
       !Value(packet.item+4,root)||root!=packet.root){ordinary();return;}
    if(!VrInventoryKL2::Visible(packet.player,packet.item)){
        DrawStoredMagazines(state,layer);
        return;
    }
    auto v=MagazineVisual(actual);
    if(!v.gunValid||v.item!=packet.item||!PhysicalReloadKL2::Supported(v.category)||GetTickCount()-v.tick>150){ordinary();return;}
    // Detached copies must obey the same map border as tracked hands/gun.
    // On an unsupported target retain only an actually inserted native clip.
    if(NativeCameraKL2::OwnShadowCasterDraw(actual)&&!NativeCameraKL2::GuardTrackedShadow(actual)){
        if(v.inserted)native();return;
    }
    CaptureWeaponLabel(packet.player,packet.item,packet.model,packet.reference,layer.material);
    RememberPersistentClip(packet,layer,index,NativeCameraKL2::OwnShadowCasterDraw(actual));
    LateHands(v,actual);
    CameraPose poses[26],before;const auto count=ClipCopies(packet,v,poses);
    if(!count){DrawStoredMagazines(state,layer);return;}
    if(!Read(actual+0x9C,&before,sizeof(before))){ordinary();return;}
    replayingClip=true;
    const auto world=renderWorld;
    for(unsigned i=0;i<count;++i){
        world(state,&poses[i]);originalLayer(layer.layer,layer.material,layer.bindings,layer.extra,state);native();
    }
    world(state,&before);originalLayer(layer.layer,layer.material,layer.bindings,layer.extra,state);
    replayingClip=false;renderedClipModel=packet.model;renderedClipTick=GetTickCount();
    DrawStoredMagazines(state,layer);
}
void __fastcall DrawStandardPacket(void* self,void*,void* state){DrawMagazinePacket(self,state,0);}
void __fastcall DrawOldPacket(void* self,void*,void* state){DrawMagazinePacket(self,state,1);}
bool InstallMagazineRendering(){
    const auto readRva=[](std::uint32_t rva,void* out,std::size_t bytes){
        if(!Read(image+rva,out,bytes))return false;
        NativeOriginalView::Normalize(reinterpret_cast<const void*>(image+rva),out,bytes);
        return true;
    };
    if(!NativeReloadKL2Profile::RenderSites(readRva,static_cast<std::uint32_t>(image),*nativeLayout))return false;
    const auto& p=nativeLayout->reloadRender;
    const std::uintptr_t targets[]={image+p.packetDraw[0],image+p.packetDraw[1],image+p.layerApply};
    void* detours[]={reinterpret_cast<void*>(&DrawStandardPacket),reinterpret_cast<void*>(&DrawOldPacket),reinterpret_cast<void*>(&ApplyLayer)};
    void** original[]={reinterpret_cast<void**>(&originalPacket[0]),reinterpret_cast<void**>(&originalPacket[1]),reinterpret_cast<void**>(&originalLayer)};
    unsigned made=0;for(;made<3;++made)if(MH_CreateHook(reinterpret_cast<void*>(targets[made]),detours[made],original[made])!=MH_OK)break;
    bool good=made==3;for(unsigned i=0;good&&i<3;++i)good=MH_QueueEnableHook(reinterpret_cast<void*>(targets[i]))==MH_OK;if(good)good=MH_ApplyQueued()==MH_OK;
    if(!good)for(unsigned i=0;i<made;++i){MH_DisableHook(reinterpret_cast<void*>(targets[i]));MH_RemoveHook(reinterpret_cast<void*>(targets[i]));}
    nativeRenderReady=good;return good;
}
