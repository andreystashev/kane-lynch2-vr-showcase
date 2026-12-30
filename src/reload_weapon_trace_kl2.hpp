#pragma once
// Included in the private adapter namespace. Producers only copy fixed records;
// the settings worker drains them through the existing bounded log sink.
enum class WeaponTraceEvent : unsigned {Input,Fire,NativeStart,NativeEnd,Geometry,CountGuard,Prepared,SlideGrip,Label,NativeLoaded,Magwell,LabelFailure,NativeCleanup,ReloadRequest,MagazineRecovery,CylinderMotion};
struct WeaponTraceRow {
    WeaponTraceEvent event=WeaponTraceEvent::Input;
    std::uintptr_t player=0,item=0,model=0,root=0,caller=0,action=0;
    std::uint32_t tick=0,scene=0,reference=0,ack=UINT32_MAX,inputTick=0,resource=0,primitive=0,bone=0;
    unsigned category=UINT32_MAX,phase=0,reason=0,events=0,keys=0,flags=0,part=0;
    int count=-1,reserve=-1,capacity=0,heldRounds=0,state=-1,burst=-1,mode=-1,desiredCount=-1,startCount=-1,startReserve=-1;
    std::uint32_t nativeClock=0,inputBits=0,currentAction=0,weaponController=0;
    std::uint32_t actionVtable=0,actionHand=0;int actionCode=-1;
    std::uint32_t controllerVtable=0,controllerItem=0,controllerModel=0;int controllerRequests=-1,fireBlocker0=0,fireBlocker1=0;
    std::uint8_t fireLatch=0,fireLatch2=0,inputLatch=0;float inputThreshold=0,inputTime=0;
    float grip[2]{},trigger[2]{},travel=0,nextFire=0;
    std::uint8_t triggerRequest=0,disabled=0,fireState=0,decrement=0,skip0=0,skip1=0;
    bool nativeValid=false;
    Vec3 beltLocal{};float wellGap=-1;unsigned beltMask=0;
    Vec3 palm{},receiver{},slide{},half{},centre{};Basis basis{};
    Vec3 cavityLocal{},palmLocal{};Basis cavityBasis{};
    char name[36]{};
    ReloadWeaponLabelKL2::Trace labelTrace{};
    std::uintptr_t recoveryItem=0,recoveryModel=0;std::uint32_t recoveryReference=0;
};
SRWLOCK weaponTraceLock=SRWLOCK_INIT;
WeaponTraceRow weaponTraceRows[256]{};
unsigned weaponTraceRead=0,weaponTraceWrite=0;
SRWLOCK weaponTraceGeometryLock=SRWLOCK_INIT;
std::atomic<std::uint64_t> weaponTraceDropped{0};
std::uint64_t weaponTraceDropLogged=0;
void PushWeaponTrace(const WeaponTraceRow& row);
struct WeaponTraceLabel {std::uintptr_t player=0,item=0,model=0;std::uint32_t reference=0,scene=0;ReloadWeaponLabelKL2::Label label{};};
WeaponTraceLabel weaponTraceLabels[64]{};unsigned weaponTraceLabelCursor=0;SRWLOCK weaponTraceLabelLock=SRWLOCK_INIT;
struct WeaponLabelFailure {std::uintptr_t item=0;std::uint32_t reference=0,scene=0;DWORD tick=0;};WeaponLabelFailure weaponLabelFailures[16]{};unsigned weaponLabelFailureCursor=0;
void CaptureWeaponLabel(std::uintptr_t player,std::uintptr_t item,std::uintptr_t model,std::uint32_t reference,std::uintptr_t instance){
    if(!partProbeEnabled.load(std::memory_order_relaxed)||!TryAcquireSRWLockShared(&weaponTraceLabelLock))return;
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    bool known=false;for(const auto& slot:weaponTraceLabels)if(slot.player==player&&slot.item==item&&slot.model==model&&slot.reference==reference&&slot.scene==scene){known=true;break;}
    bool failedBefore=false;DWORD failedTick=0;for(const auto& failure:weaponLabelFailures)if(failure.item==item&&failure.reference==reference&&failure.scene==scene){failedBefore=true;failedTick=failure.tick;break;}
    ReleaseSRWLockShared(&weaponTraceLabelLock);if(known)return;
    if(failedBefore&&GetTickCount()-failedTick<2000)return;
    ReloadWeaponLabelKL2::Label label;ReloadWeaponLabelKL2::Trace diagnostic;
    if(!ReloadWeaponLabelKL2::CaptureInstance(image,instance,Read,label,&diagnostic)){
        if(TryAcquireSRWLockExclusive(&weaponTraceLabelLock)){WeaponLabelFailure* slot=nullptr;for(auto& failure:weaponLabelFailures)if(failure.item==item&&failure.reference==reference&&failure.scene==scene){slot=&failure;break;}
            if(!slot)slot=&weaponLabelFailures[weaponLabelFailureCursor++%std::size(weaponLabelFailures)];*slot={item,reference,scene,GetTickCount()};ReleaseSRWLockExclusive(&weaponTraceLabelLock);}
        if(!failedBefore){WeaponTraceRow row;row.event=WeaponTraceEvent::LabelFailure;row.tick=GetTickCount();row.scene=scene;row.player=player;row.item=item;row.model=model;row.reference=reference;row.labelTrace=diagnostic;PushWeaponTrace(row);}return;
    }
    if(!TryAcquireSRWLockExclusive(&weaponTraceLabelLock))return;
    // A second draw can have resolved this label while native reads ran.
    for(const auto& slot:weaponTraceLabels)if(slot.player==player&&slot.item==item&&slot.model==model&&slot.reference==reference&&slot.scene==scene){ReleaseSRWLockExclusive(&weaponTraceLabelLock);return;}
    weaponTraceLabels[weaponTraceLabelCursor++%std::size(weaponTraceLabels)]={player,item,model,reference,scene,label};ReleaseSRWLockExclusive(&weaponTraceLabelLock);
    WeaponTraceRow row;row.event=WeaponTraceEvent::Label;row.tick=GetTickCount();row.scene=scene;row.player=player;row.item=item;row.model=model;row.reference=reference;PushWeaponTrace(row);
}
void PushWeaponTrace(const WeaponTraceRow& row){
    if(!partProbeEnabled.load(std::memory_order_relaxed))return;
    if(!TryAcquireSRWLockExclusive(&weaponTraceLock)){++weaponTraceDropped;return;}
    if(weaponTraceWrite-weaponTraceRead==std::size(weaponTraceRows)){++weaponTraceRead;++weaponTraceDropped;}
    weaponTraceRows[weaponTraceWrite++%std::size(weaponTraceRows)]=row;
    ReleaseSRWLockExclusive(&weaponTraceLock);
}
void ReadWeaponTraceNative(WeaponTraceRow& row){
    std::uint32_t reference=0,after=0,raw[2]{},clock=0,owner=0;
    if(!row.item||!O::HeldBy(image,row.player,row.item,1,Read)||!Value(row.item+0x54,reference)||reference!=row.reference)return;
    if(!Read(row.item+0xDC,raw,sizeof(raw)))return;
    row.count=int(raw[0]^0xBEEBBEEBu);row.reserve=int(raw[1]^0xBEEBBEEBu);
    // Read-only fields qualified by native Update88AD0/State4A3510 and
    // PrepareBurst3D3360. They are diagnostic evidence, never chamber inputs.
    Value(row.item+0x50,row.state);Value(row.item+0xE4,row.triggerRequest);Value(row.item+0xE8,row.burst);
    Value(row.item+0xED,row.disabled);Value(row.item+0xEF,row.fireState);Value(row.item+0xF0,row.nextFire);
    Value(row.item+0x104,row.mode);Value(row.item+0x134,row.decrement);Value(row.item+0x136,row.skip0);Value(row.item+0x137,row.skip1);
    if(Value(image+0x9D2640,clock)&&clock)Value(clock+0x48,row.nativeClock);
    Value(row.player+0x818,row.inputBits);Value(row.player+0x27AC,row.weaponController);
    Value(row.player+0x979,row.fireLatch);Value(row.player+0x97A,row.fireLatch2);Value(row.player+0x95A,row.inputLatch);
    Value(row.player+0x95C,row.inputThreshold);Value(row.player+0x960,row.inputTime);Value(row.player+0xBBC,row.fireBlocker0);Value(row.player+0xD5C,row.fireBlocker1);
    if(row.weaponController&&Value(row.weaponController,row.controllerVtable)&&row.controllerVtable==image+0x7CADEC){
        Value(row.weaponController+0xC,row.controllerRequests);Value(row.weaponController+0x10,row.controllerItem);Value(row.weaponController+0x14,row.controllerModel);}
    if(Value(row.player+0x19C,owner)&&owner)Value(owner+4,row.currentAction);
    if(row.currentAction&&Value(row.currentAction,row.actionVtable)&&row.actionVtable==image+0x7A61B4){
        std::uint32_t actionOwner=0;if(Value(row.currentAction+8,actionOwner)&&actionOwner==row.player){Value(row.currentAction+4,row.actionCode);Value(row.currentAction+0xC,row.actionHand);}}
    row.nativeValid=Value(row.item+0x54,after)&&after==reference;
}
WeaponTraceRow WeaponTraceBase(WeaponTraceEvent event,const Context& c){
    WeaponTraceRow row;row.event=event;row.tick=GetTickCount();row.player=c.player;row.item=c.item;row.model=c.model;row.root=c.root;
    row.reference=c.reference;row.category=c.category;row.scene=NativeWeaponKL2::RecoilSceneGeneration();row.reason=rejectReason.load();
    ReadWeaponTraceNative(row);return row;
}
unsigned WeaponTraceKeys(){return ((GetAsyncKeyState('R')&0x8000)?1u:0u)|((GetAsyncKeyState('E')&0x8000)?2u:0u)|((GetAsyncKeyState(VK_LBUTTON)&0x8000)?4u:0u);}
void TraceWeaponInput(const Context& c,const NativeHandsKL2::VisualFrame& hands,const M::Frame& input,const NativePartContacts& parts,bool manual,unsigned events){
    if(!partProbeEnabled.load(std::memory_order_relaxed))return;
    auto row=WeaponTraceBase(WeaponTraceEvent::Input,c);row.phase=unsigned(engine.phase);row.events=events;row.keys=WeaponTraceKeys();
    row.flags=(manual?1u:0u)|(input.valid?2u:0u)|(engine.inserted?4u:0u)|(engine.chamber?8u:0u)|(engine.held?16u:0u)|
        (parts.frame?32u:0u)|(parts.receiver?64u:0u)|(parts.slide?128u:0u)|(input.allowSupply?256u:0u)|
        (requestedItem==c.item?512u:0u)|(binding.valid?1024u:0u)|(input.slideAvailable?2048u:0u)|(input.readyOnInsert?4096u:0u)|(parts.meshMouth?16384u:0u)|
        (input.supportGripHeld?32768u:0u)|(input.slideBoxValid?65536u:0u)|(input.ejectOnly?131072u:0u)|
        (input.beltClaim?262144u:0u)|(engine.supplyBlocked?524288u:0u)|(engine.consumed?1048576u:0u);
    row.capacity=c.ammo.capacity;row.heldRounds=engine.heldRounds;row.travel=engine.slideTravel;row.ack=input.reference;row.inputTick=hands.inputTick;
    row.part=binding.valid?1-binding.hand:2;
    AcquireSRWLockShared(&lock);if(row.part<2&&fingerAnchors.player==c.player&&fingerAnchors.rig==hands.model&&fingerAnchors.rest==hands.rest&&fingerAnchors.valid[row.part])row.flags|=8192u;ReleaseSRWLockShared(&lock);
    for(unsigned i=0;i<2;++i){row.grip[i]=hands.grip[i];row.trigger[i]=hands.trigger[i];}
    if(input.valid){row.palm=Scale(NativeWeaponKL2Math::Inverse(input.gun.basis,Subtract(input.palm.position,input.gun.position)),1.f/input.units);
        row.receiver=Scale(NativeWeaponKL2Math::Inverse(input.gun.basis,Subtract(input.receiver.position,input.gun.position)),1.f/input.units);
        row.slide=Scale(NativeWeaponKL2Math::Inverse(input.gun.basis,Subtract(input.slide.position,input.gun.position)),1.f/input.units);}
    static WeaponTraceRow previous;static bool havePrevious=false;static DWORD heartbeat=0;
    const auto pressed=[](float value){return value>.55f;};
    const bool edge=!havePrevious||row.player!=previous.player||row.item!=previous.item||row.reference!=previous.reference||row.scene!=previous.scene||row.ack!=previous.ack||
        row.phase!=previous.phase||row.flags!=previous.flags||row.reason!=previous.reason||row.keys!=previous.keys||row.count!=previous.count||row.reserve!=previous.reserve||
        row.state!=previous.state||row.disabled!=previous.disabled||row.currentAction!=previous.currentAction||row.weaponController!=previous.weaponController||
        row.triggerRequest!=previous.triggerRequest||row.fireState!=previous.fireState||row.burst!=previous.burst||row.mode!=previous.mode||row.skip0!=previous.skip0||row.skip1!=previous.skip1||row.inputBits!=previous.inputBits||
        row.decrement!=previous.decrement||(double(row.nativeClock)>=double(row.nextFire)*1000)!=(double(previous.nativeClock)>=double(previous.nextFire)*1000)||
        row.fireLatch!=previous.fireLatch||row.fireLatch2!=previous.fireLatch2||row.inputLatch!=previous.inputLatch||row.controllerRequests!=previous.controllerRequests||row.controllerItem!=previous.controllerItem||row.fireBlocker0!=previous.fireBlocker0||row.fireBlocker1!=previous.fireBlocker1||
        pressed(row.grip[0])!=pressed(previous.grip[0])||pressed(row.grip[1])!=pressed(previous.grip[1])||pressed(row.trigger[0])!=pressed(previous.trigger[0])||pressed(row.trigger[1])!=pressed(previous.trigger[1]);
    const bool active=row.keys||pressed(row.grip[0])||pressed(row.grip[1])||pressed(row.trigger[0])||pressed(row.trigger[1]);
    if(edge||events||(active&&row.tick-heartbeat>=1000)){
        if(row.part<2&&VrInventoryKL2::Enabled()){
            const auto inv=VrInventoryKL2::Snapshot();
            if(inv.player==c.player&&inv.tick&&row.tick-inv.tick<=150){
                row.beltLocal=inv.beltLocal[row.part];
                row.beltMask=1u|((inv.freeHands&(1u<<row.part))?2u:0u)|
                    (ReloadBodyPocketKL2::BeltReach(row.beltLocal,true)?4u:0u)|
                    (inv.beltClaim[row.part]?8u:0u)|(inv.target[row.part].item?16u:0u);
            }
        }
        if(input.valid&&input.magazineValid){
            const auto gap=Subtract(input.magazine.position,input.receiver.position);
            row.wellGap=std::sqrt(Dot(gap,gap))/input.units;
        }
        PushWeaponTrace(row);heartbeat=row.tick;
    }
    previous=row;havePrevious=true;
}
void TraceNativeAction(WeaponTraceEvent event,const NativeAction& owned,bool suppressedAction){
    if(!partProbeEnabled.load(std::memory_order_relaxed))return;
    Context c;c.player=owned.player;c.item=owned.item;c.reference=owned.itemReference;std::uint32_t model=0,root=0;
    if(Value(c.item+0xC4,model)){c.model=model;Value(model+0xAC,c.category);}Value(c.item+4,root);c.root=root;
    auto row=WeaponTraceBase(event,c);row.action=owned.action;row.flags=suppressedAction?1u:0u;row.keys=WeaponTraceKeys();row.startCount=owned.beginCount;row.startReserve=owned.beginReserve;PushWeaponTrace(row);
}
void TraceWeaponFire(std::uintptr_t player,std::uintptr_t item,const PhysicalReloadKL2::Visual& v,std::uint32_t reference,std::uintptr_t caller,bool blocked){
    if(!partProbeEnabled.load(std::memory_order_relaxed))return;
    Context c;c.player=player;c.item=item;c.reference=reference;c.category=v.category;std::uint32_t model=0,root=0;
    if(v.item!=item||v.player!=player)Value(item+0x54,c.reference);
    if(Value(item+0xC4,model))Value(model+0xAC,c.category);Value(item+4,root);c.model=model;c.root=root;
    auto row=WeaponTraceBase(WeaponTraceEvent::Fire,c);row.caller=caller;row.phase=unsigned(v.phase);
    row.flags=(blocked?1u:0u)|(v.gunValid?2u:0u)|(v.inserted?4u:0u)|(!v.fireBlocked?8u:0u)|((v.item==item&&v.player==player)?16u:0u);row.travel=v.slideTravel;row.ack=v.reference;row.keys=WeaponTraceKeys();PushWeaponTrace(row);
}
void TraceWeaponGeometry(std::uintptr_t item,std::uint32_t reference,const ReloadPartsKL2::Part& part,const ReloadPartsKL2::Trace& trace){
    if(!partProbeEnabled.load(std::memory_order_relaxed))return;
    struct Key{std::uintptr_t item=0;std::uint32_t reference=0,resource=0,primitive=0;unsigned bone=0,kind=0;};static Key keys[128]{};static unsigned cursor=0;
    if(!TryAcquireSRWLockExclusive(&weaponTraceGeometryLock)){++weaponTraceDropped;return;}
    for(const auto& key:keys)if(key.item==item&&key.reference==reference&&key.resource==trace.resourceId&&key.primitive==trace.primitiveId&&key.bone==part.bone&&key.kind==unsigned(part.kind)){ReleaseSRWLockExclusive(&weaponTraceGeometryLock);return;}
    keys[cursor++%std::size(keys)]={item,reference,trace.resourceId,trace.primitiveId,part.bone,unsigned(part.kind)};
    ReleaseSRWLockExclusive(&weaponTraceGeometryLock);
    WeaponTraceRow row;row.event=WeaponTraceEvent::Geometry;row.tick=GetTickCount();row.scene=NativeWeaponKL2::RecoilSceneGeneration();row.item=item;row.reference=reference;row.resource=trace.resourceId;row.primitive=trace.primitiveId;
    row.bone=part.bone;row.part=unsigned(part.kind);row.flags=(part.contactValid?1u:0u)|(part.bindValid?2u:0u);row.centre=part.centre;row.half=part.half;row.basis=part.bindPose.basis;
    std::memcpy(row.name,trace.name,sizeof(row.name));PushWeaponTrace(row);
}
void FlushWeaponTrace(){
    if(!reloadLog)return;
    static bool legend=false;if(!legend){legend=true;reloadLog("KL2 weapon trace schema=1: keys R=1 E/action=2 mouseFire=4; input flags manual=1 tracked=2 inserted=4 chamber=8 held=10 frame=20 clip=40 slide=80 supply=100 pendingReload=200 binding=400 slideAvailable=800 readyOnInsert=1000 measuredFingers=2000 (hex); fire flags blocked=1 tracked=2 inserted=4 mechanismReady=8 matchingView=10; native action flag suppressed=1; events follow Eject/Take/Latch/Insert/Back/Forward/Drop/Impact/ActionTake/Recovered/RoundEject/DryFire/Stow bit order. Geometry centre/half in native units; palm/well/slide and slide_grip in gun-local metres. Native preparedGate is separate from the manual chamber and controller trigger.");}
    for(unsigned i=0;i<256;++i){WeaponTraceRow row;AcquireSRWLockExclusive(&weaponTraceLock);
        if(weaponTraceRead==weaponTraceWrite){ReleaseSRWLockExclusive(&weaponTraceLock);break;}
        row=weaponTraceRows[weaponTraceRead++%std::size(weaponTraceRows)];ReleaseSRWLockExclusive(&weaponTraceLock);
        char label[192]="unresolved";AcquireSRWLockShared(&weaponTraceLabelLock);
        for(const auto& slot:weaponTraceLabels)if(slot.item==row.item&&slot.reference==row.reference&&slot.scene==row.scene&&(!row.player||slot.player==row.player)&&(!row.model||slot.model==row.model)){std::memcpy(label,slot.label.text,sizeof(label));break;}
        ReleaseSRWLockShared(&weaponTraceLabelLock);label[sizeof(label)-1]=0;
        char text[2500];
        if(row.event==WeaponTraceEvent::Geometry){char name[37]{};for(unsigned n=0;n<36&&row.name[n];++n){const unsigned char c=row.name[n];name[n]=c>=32&&c<127?char(c):'?';}
            std::snprintf(text,sizeof(text),"KL2 weapon geometry: tick=%lu item=%08lx ref=%lu weaponAsset=%s resource=%08lx primitive=%08lx bone=%lu kind=%u flags=%x name=%s centre=(%.5g,%.5g,%.5g) half=(%.5g,%.5g,%.5g) bindR=(%.5g,%.5g,%.5g) bindU=(%.5g,%.5g,%.5g) bindF=(%.5g,%.5g,%.5g)",
                (unsigned long)row.tick,(unsigned long)row.item,(unsigned long)row.reference,label,(unsigned long)row.resource,(unsigned long)row.primitive,(unsigned long)row.bone,row.part,row.flags,name,
                double(row.centre.x),double(row.centre.y),double(row.centre.z),double(row.half.x),double(row.half.y),double(row.half.z),
                double(row.basis.right.x),double(row.basis.right.y),double(row.basis.right.z),double(row.basis.up.x),double(row.basis.up.y),double(row.basis.up.z),double(row.basis.forward.x),double(row.basis.forward.y),double(row.basis.forward.z));
        }else if(row.event==WeaponTraceEvent::LabelFailure){
            std::snprintf(text,sizeof(text),"KL2 weapon label failure: tick=%lu item=%08lx ref=%lu stage=%s instance=%08lx vt=%08lx name=%08lx raw=%s",(unsigned long)row.tick,(unsigned long)row.item,(unsigned long)row.reference,ReloadWeaponLabelKL2::StageName(row.labelTrace.stage),(unsigned long)row.labelTrace.instance,(unsigned long)row.labelTrace.vtable,(unsigned long)row.labelTrace.name,row.labelTrace.raw);
        }else if(row.event==WeaponTraceEvent::CylinderMotion){
            std::snprintf(text,sizeof(text),"KL2 cylinder native motion: tick=%lu item=%08lx ref=%lu model=%08lx ready=%u cached=%u samples=%d peakMetricM=%.5f",(unsigned long)row.tick,(unsigned long)row.item,(unsigned long)row.reference,(unsigned long)row.model,row.flags&1u,(row.flags>>1)&1u,row.count,double(row.travel));
        }else if(row.event==WeaponTraceEvent::MagazineRecovery){
            std::snprintf(text,sizeof(text),"KL2 magazine recovery: tick=%lu player=%08lx selectedItem=%08lx selectedRef=%lu selectedModel=%08lx sourceItem=%08lx sourceRef=%lu sourceModel=%08lx rounds=%d queuedForSource=%u selectedReserve=%d",(unsigned long)row.tick,(unsigned long)row.player,(unsigned long)row.item,(unsigned long)row.reference,(unsigned long)row.model,(unsigned long)row.recoveryItem,(unsigned long)row.recoveryReference,(unsigned long)row.recoveryModel,row.heldRounds,row.flags&1u,row.reserve);
        }else if(row.event==WeaponTraceEvent::Magwell){
            std::snprintf(text,sizeof(text),"KL2 weapon mesh magwell: tick=%lu item=%08lx ref=%lu weaponAsset=%s resource=%08lx profile=%s mouthGunM=(%.5g,%.5g,%.5g) seatedGunM=(%.5g,%.5g,%.5g) travelM=%.5g",(unsigned long)row.tick,(unsigned long)row.item,(unsigned long)row.reference,label,(unsigned long)row.resource,row.name,double(row.receiver.x),double(row.receiver.y),double(row.receiver.z),double(row.slide.x),double(row.slide.y),double(row.slide.z),double(row.travel));
        }else if(row.event==WeaponTraceEvent::Label){
            std::snprintf(text,sizeof(text),"KL2 weapon label: tick=%lu player=%08lx item=%08lx ref=%lu template=%08lx weaponAsset=%s",(unsigned long)row.tick,(unsigned long)row.player,(unsigned long)row.item,(unsigned long)row.reference,(unsigned long)row.model,label);
        }else if(row.event==WeaponTraceEvent::SlideGrip){
            std::snprintf(text,sizeof(text),"KL2 weapon slide_grip: tick=%lu item=%08lx ref=%lu hand=%u measured=%u fitted=%u nativePose=%u wristGunM=(%.5g,%.5g,%.5g) halfM=(%.5g,%.5g,%.5g) R=(%.5g,%.5g,%.5g) U=(%.5g,%.5g,%.5g) F=(%.5g,%.5g,%.5g) cavityLocalM=(%.5g,%.5g,%.5g) palmLocalM=(%.5g,%.5g,%.5g) cavityR=(%.5g,%.5g,%.5g) cavityU=(%.5g,%.5g,%.5g) cavityF=(%.5g,%.5g,%.5g)",
                (unsigned long)row.tick,(unsigned long)row.item,(unsigned long)row.reference,row.part,unsigned((row.flags&1)!=0),unsigned((row.flags&2)!=0),unsigned((row.flags&4)!=0),double(row.centre.x),double(row.centre.y),double(row.centre.z),double(row.half.x),double(row.half.y),double(row.half.z),double(row.basis.right.x),double(row.basis.right.y),double(row.basis.right.z),double(row.basis.up.x),double(row.basis.up.y),double(row.basis.up.z),double(row.basis.forward.x),double(row.basis.forward.y),double(row.basis.forward.z),
                double(row.cavityLocal.x),double(row.cavityLocal.y),double(row.cavityLocal.z),double(row.palmLocal.x),double(row.palmLocal.y),double(row.palmLocal.z),double(row.cavityBasis.right.x),double(row.cavityBasis.right.y),double(row.cavityBasis.right.z),double(row.cavityBasis.up.x),double(row.cavityBasis.up.y),double(row.cavityBasis.up.z),double(row.cavityBasis.forward.x),double(row.cavityBasis.forward.y),double(row.cavityBasis.forward.z));
        }else{constexpr const char* eventNames[]={"input","fire","native_start","native_end","geometry","count_guard","prepared","slide_grip","label","native_loaded","magwell","label_failure","native_cleanup","reload_request"};
            std::snprintf(text,sizeof(text),"KL2 weapon trace: tick=%lu event=%s player=%08lx item=%08lx ref=%lu template=%08lx root=%08lx category=%u weaponAsset=%s supportHand=%u scene=%lu ack=%lu inputTick=%lu phase=%u reason=%s flags=%x events=%x keys=%x count=%d reserve=%d capacity=%d desiredCount=%d heldRounds=%d grip=(%.3f,%.3f) trigger=(%.3f,%.3f) travel=%.4f palmGunM=(%.4f,%.4f,%.4f) wellGunM=(%.4f,%.4f,%.4f) slideGunM=(%.4f,%.4f,%.4f) caller=%08lx action=%08lx nativeValid=%u state=%d preparedGate=%u burst=%d disabled=%u fireState=%u nextFire=%.5g clockMs=%lu mode=%d decrement=%u skip=(%u,%u) inputBits=%08lx nativeAction=%08lx controller=%08lx actionVt=%08lx chamberActionCode=%d actionHand=%08lx startAmmo=(%d,%d) fireLatches=(%u,%u,%u) inputThreshold=%.5g inputTime=%.5g fireBlockers=(%d,%d) controllerVt=%08lx controllerItem=%08lx controllerTemplate=%08lx controllerRequests=%d",
                (unsigned long)row.tick,eventNames[unsigned(row.event)],(unsigned long)row.player,(unsigned long)row.item,(unsigned long)row.reference,(unsigned long)row.model,(unsigned long)row.root,row.category,label,row.part,(unsigned long)row.scene,(unsigned long)row.ack,(unsigned long)row.inputTick,row.phase,PhysicalRejectName(row.reason),row.flags,row.events,row.keys,row.count,row.reserve,row.capacity,row.desiredCount,row.heldRounds,
                double(row.grip[0]),double(row.grip[1]),double(row.trigger[0]),double(row.trigger[1]),double(row.travel),double(row.palm.x),double(row.palm.y),double(row.palm.z),double(row.receiver.x),double(row.receiver.y),double(row.receiver.z),double(row.slide.x),double(row.slide.y),double(row.slide.z),
                (unsigned long)row.caller,(unsigned long)row.action,unsigned(row.nativeValid),row.state,unsigned(row.triggerRequest),row.burst,unsigned(row.disabled),unsigned(row.fireState),double(row.nextFire),(unsigned long)row.nativeClock,row.mode,unsigned(row.decrement),unsigned(row.skip0),unsigned(row.skip1),(unsigned long)row.inputBits,(unsigned long)row.currentAction,(unsigned long)row.weaponController,(unsigned long)row.actionVtable,row.actionCode,(unsigned long)row.actionHand,row.startCount,row.startReserve,unsigned(row.fireLatch),unsigned(row.fireLatch2),unsigned(row.inputLatch),double(row.inputThreshold),double(row.inputTime),row.fireBlocker0,row.fireBlocker1,(unsigned long)row.controllerVtable,(unsigned long)row.controllerItem,(unsigned long)row.controllerModel,row.controllerRequests);
        }
        if(row.event==WeaponTraceEvent::Input&&row.beltMask){
            const auto length=std::strlen(text);
            std::snprintf(text+length,sizeof(text)-length," beltM=(%.3f,%.3f,%.3f) beltMask=%x tipGapM=%.3f",
                double(row.beltLocal.x),double(row.beltLocal.y),double(row.beltLocal.z),row.beltMask,double(row.wellGap));
        }
        reloadLog(text);
    }
    const auto dropped=weaponTraceDropped.load();if(dropped!=weaponTraceDropLogged){weaponTraceDropLogged=dropped;char text[112];std::snprintf(text,sizeof(text),"KL2 weapon trace queue: dropped=%llu (bounded queue or busy producer)",(unsigned long long)dropped);reloadLog(text);}
}
