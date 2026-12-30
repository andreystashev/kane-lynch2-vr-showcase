#include "stereo_pair.hpp"
#include "vr_ipc.hpp"
#include "frame_copy.hpp"
#include "gpu_frame_ipc.hpp"
#include "gpu_frame_consumer.hpp"
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <thread>

namespace {
unsigned checks=0;
void Check(bool condition,const char* message) {
    ++checks;
    if(!condition){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}
}
void MatchingPairs() {
    StereoPair::Sequence sequence;
    for(unsigned pair=0;pair<1000;++pair) {
        const auto left=sequence.FrameId();
        Check(sequence.Eye()==0&&(left&1)==0,"left frames are even");
        // Retry/failed capture does not call CompleteEye and keeps the pose ID.
        Check(sequence.FrameId()==left,"uncompleted capture keeps its frame ID");
        sequence.CompleteEye();
        const auto right=sequence.FrameId();
        Check(sequence.Eye()==1&&(right&1)==1,"right frames are odd");
        Check(left/2==right/2,"host accepts left and right from the same pair");
        sequence.CompleteEye();
        Check(sequence.FrameId()>right,"next pair IDs increase monotonically");
    }
}
void GPURingPairs(){
    GPUFrame::PairCandidate c[GPUFrame::SlotCount]{};unsigned selected[2]{};
    for(unsigned i=0;i<4;++i){auto& t=c[i];t.ready=true;t.epoch=4;t.metadata.width=3840;t.metadata.height=2160;t.metadata.stride=15360;t.metadata.tick=200;t.metadata.poseValid=VRIPC::kSceneFrame;}
    c[0].metadata.frameId=102;c[1].metadata.frameId=104;c[2].metadata.frameId=101;c[3].metadata.frameId=103;
    Check(GPUFrame::LatestScenePair(c,99,100,selected)&&selected[0]==0&&selected[1]==3,"mismatched latest eye tokens recover the older COMPLETE 4K pair");
    Check(!GPUFrame::LatestScenePair(c,103,100,selected),"completed pair is never replayed as new content");
    c[2].metadata.frameId=105;
    Check(GPUFrame::LatestScenePair(c,99,100,selected)&&selected[0]==1&&selected[1]==2,"newest complete pair wins over older complete pair");
    c[1].ready=false;Check(GPUFrame::LatestScenePair(c,99,100,selected)&&selected[0]==0,"writing or leased slot cannot be selected");c[1].ready=true;
    for(unsigned test=0;test<6;++test){auto bad=c[2];
        if(test==0)c[2].epoch++;if(test==1)c[2].metadata.width=2048;if(test==2)c[2].metadata.poseValid=VRIPC::kUiFrame;
        if(test==3)c[2].metadata.tick=99;if(test==4)c[2].metadata.stride=16;if(test==5)c[2].metadata.tick=301;
        Check(GPUFrame::LatestScenePair(c,99,100,selected)&&selected[0]==0,"invalid epoch, size, mono, stale, stride or time gap cannot complete a new scene pair");c[2]=bad;
    }
    c[0].ready=c[1].ready=false;Check(!GPUFrame::LatestScenePair(c,99,100,selected),"an absent left eye never becomes a stereo pair");
}
void GPUReadyPanels(){
    GPUFrame::PairCandidate candidates[GPUFrame::SlotCount]{};
    VRIPC::EyeMetadata announced{};announced.width=3840;announced.height=2160;announced.stride=15360;
    announced.tick=200;announced.frameId=102;announced.poseValid=VRIPC::kUiFrame;
    candidates[0]={true,4,announced};candidates[0].metadata.frameId=101;candidates[0].metadata.tick=190;
    candidates[1]={false,4,announced};unsigned selected=99;
    Check(GPUFrame::LatestPanel(candidates,100,100,4,announced,selected)&&selected==0,
          "unfinished newest UI token recovers the older COMPLETED 4K panel without waiting");
    candidates[1].ready=true;
    Check(GPUFrame::LatestPanel(candidates,100,100,4,announced,selected)&&selected==1,
          "newest UI source wins once its ready fence completes");
    Check(!GPUFrame::LatestPanel(candidates,102,100,4,announced,selected),"already consumed panel never becomes new content again");
    auto scene=announced;scene.poseValid=VRIPC::kSceneFrame;
    Check(!GPUFrame::LatestPanel(candidates,100,100,4,scene,selected),"newly announced scene vetoes every older ready UI slot");
    candidates[1].ready=false;
    for(unsigned test=0;test<8;++test){auto saved=candidates[0];
        if(test==0)candidates[0].epoch=5;
        if(test==1)candidates[0].metadata.frameId=103;
        if(test==2)candidates[0].metadata.tick=201;
        if(test==3)candidates[0].metadata.tick=99;
        if(test==4)candidates[0].metadata.width=1920;
        if(test==5)candidates[0].metadata.stride=1;
        if(test==6)candidates[0].metadata.poseValid=VRIPC::kSceneFrame;
        if(test==7)candidates[0].ready=false;
        Check(!GPUFrame::LatestPanel(candidates,100,100,4,announced,selected),
              "wrong epoch, future/unannounced ID/tick, stale, size, stride, kind or unready panel rejected");
        candidates[0]=saved;
    }
    candidates[0].metadata.frameId=0;
    Check(!GPUFrame::LatestPanel(candidates,0,100,4,announced,selected),"uninitialized zero-ID panel is not content");
    candidates[0].metadata=announced;candidates[0].metadata.frameId=101;candidates[0].metadata.tick=0xfffffff0u;
    announced.tick=0x20;
    Check(GPUFrame::LatestPanel(candidates,100,0xffffffe0u,4,announced,selected),"panel publication tick bounds survive GetTickCount wrap");
    auto frames=std::make_unique<VRIPC::SharedFrames>();
    frames->magic=VRIPC::kMagic;frames->version=VRIPC::kVersion;frames->bytes=sizeof(*frames);frames->gamePid=123;
    for(auto& eye:frames->eyes){eye.sequence=2;eye.transport=VRIPC::kGPU;eye.transportEpoch=4;eye.gpuSlot=1;eye.metadata=announced;}
    VRIPC::EyeMetadata read{};
    Check(GPUFrame::ReadPanelAnnouncement(*frames,123,4,read)&&!std::memcmp(&read,&announced,sizeof(read)),
          "same stable GPU UI token in both eyes authorizes completed-panel recovery");
    for(unsigned test=0;test<8;++test){auto& right=frames->eyes[1];
        const auto savedMetadata=right.metadata;const auto savedTransport=right.transport,savedEpoch=right.transportEpoch,savedSlot=right.gpuSlot;
        if(test==0)right.metadata.poseValid=VRIPC::kSceneFrame;
        if(test==1)right.sequence=3;
        if(test==2)right.transportEpoch=5;
        if(test==3)right.transport=VRIPC::kCPU;
        if(test==4)right.metadata.frameId++;
        if(test==5)right.gpuSlot=0;
        if(test==6)frames->gamePid=124;
        if(test==7)frames->magic=0;
        Check(!GPUFrame::ReadPanelAnnouncement(*frames,123,4,read),
              "scene transition, active write, Reset epoch, CPU fallback, mixed token or producer identity change vetoes recovery");
        right.metadata=savedMetadata;right.sequence=2;right.transport=savedTransport;right.transportEpoch=savedEpoch;right.gpuSlot=savedSlot;
        frames->gamePid=123;frames->magic=VRIPC::kMagic;
    }
    Check(!GPUFrame::ReadPanelAnnouncement(*frames,124,4,read)&&!GPUFrame::ReadPanelAnnouncement(*frames,123,5,read),
          "caller must match both the live producer and requested epoch before and after a slot claim");
    for(auto& eye:frames->eyes)eye.gpuSlot=2;
    Check(!GPUFrame::ReadPanelAnnouncement(*frames,123,4,read)&&
          GPUFrame::ReadPanelAnnouncement(*frames,123,4,read,3),"third mono slot is specific to Shared9");
    GPUFrame::PairCandidate dxvk[6]{};
    dxvk[2]={true,4,announced};
    Check(GPUFrame::LatestPanel(dxvk,0,0xffffffe0u,4,announced,selected)&&selected==2,
          "read the third complete DXVK panel even if slots zero and one are pending");
    dxvk[3]=dxvk[2];dxvk[2]={};
    Check(!GPUFrame::LatestPanel(dxvk,0,0xffffffe0u,4,announced,selected),"never borrow right-eye textures");
    for(auto& eye:frames->eyes)eye.gpuSlot=1;
    GPUFrame::Slot slot{};slot.state=GPUFrame::Reading;slot.generation=9;
    GPUFrame::ImageLease::ReleaseSlot(slot,8,GPUFrame::Ready);
    Check(slot.state==GPUFrame::Reading&&slot.generation==9,"discarding an old panel lease cannot free a Reset generation's slot");
    GPUFrame::ImageLease::ReleaseSlot(slot,9,GPUFrame::Ready);
    Check(slot.state==GPUFrame::Ready,"scene-vetoed unused direct panel lease returns its own slot to Ready");
}
void InterruptedPairs() {
    StereoPair::Sequence sequence;
    const auto firstLeft=sequence.FrameId();
    sequence.CompleteEye();
    sequence.Restart();
    Check(sequence.Eye()==0,"recenter cancels the pending right eye");
    Check(sequence.FrameId()/2!=firstLeft/2,"new origin cannot complete the old pair");
    const auto restartedLeft=sequence.FrameId();
    sequence.Restart();
    Check(sequence.FrameId()>restartedLeft,"repeated tracking loss never reuses an ID");
    sequence.CompleteEye();
    const auto stalledRight=sequence.FrameId();
    Check(sequence.FrameId()==stalledRight,"retry keeps the right eye of a partial pair");
    sequence.Restart();
    Check(sequence.FrameId()/2!=stalledRight/2,"timeout starts a new pose pair");
}
void GPUScopeMono(){
    VRIPC::EyeMetadata announced{};announced.width=3840;announced.height=2160;announced.stride=15360;
    announced.tick=200;announced.frameId=102;announced.poseValid=VRIPC::kScopeFrame;
    GPUFrame::PairCandidate candidates[GPUFrame::SlotCount]{};unsigned selected=99;
    candidates[0]={true,4,announced};candidates[0].metadata.frameId=101;candidates[0].metadata.tick=190;
    candidates[1]={false,4,announced};
    Check(GPUFrame::LatestPanel(candidates,100,100,4,announced,selected)&&selected==0,"GPU scope recovers newest COMPLETED mono source when the latest scope fence is pending");
    candidates[1].ready=true;Check(GPUFrame::LatestPanel(candidates,100,100,4,announced,selected)&&selected==1,"ready newest native optic replaces older completed optic");
    auto ui=announced;ui.poseValid=VRIPC::kUiFrame;
    Check(!GPUFrame::LatestPanel(candidates,100,100,4,ui,selected),"a UI announcement cannot recover an older scope image as a menu");
    candidates[0].metadata.poseValid=candidates[1].metadata.poseValid=VRIPC::kUiFrame;
    Check(!GPUFrame::LatestPanel(candidates,100,100,4,announced,selected),"a scope announcement cannot recover an older UI image as an optic");
    candidates[0].metadata.poseValid=VRIPC::kScopeFrame;candidates[1].ready=false;
    Check(!GPUFrame::LatestPanel(candidates,100,191,4,announced,selected),"switching kind can advance minimum tick and exclude a prior scope episode");
    for(unsigned kind:{VRIPC::kSceneFrame,VRIPC::kContextFrame,0u}){auto unsupported=announced;unsupported.poseValid=kind;
        Check(!GPUFrame::LatestPanel(candidates,0,100,4,unsupported,selected),"scene/context/unknown kind cannot authorize the mono scope ring");}
    unsigned pair[2]{};candidates[2]={true,4,announced};candidates[2].metadata.frameId=103;
    Check(!GPUFrame::LatestScenePair(candidates,0,100,pair),"two optic frames cannot become a tracked stereo pair");
    auto frames=std::make_unique<VRIPC::SharedFrames>();frames->magic=VRIPC::kMagic;frames->version=VRIPC::kVersion;frames->bytes=sizeof(*frames);frames->gamePid=123;
    for(auto& eye:frames->eyes){eye.sequence=2;eye.transport=VRIPC::kGPU;eye.transportEpoch=4;eye.gpuSlot=1;eye.metadata=announced;}
    VRIPC::EyeMetadata read{};
    Check(GPUFrame::ReadPanelAnnouncement(*frames,123,4,read)&&read.poseValid==VRIPC::kScopeFrame,"matching stable scope token authorizes one-image GPU mono acquisition");
    for(unsigned test=0;test<5;++test){auto& right=frames->eyes[1];const auto saved=right.metadata;
        if(test==0)right.metadata.poseValid=VRIPC::kUiFrame;if(test==1)right.metadata.poseValid=VRIPC::kSceneFrame;
        if(test==2)right.metadata.frameId++;if(test==3)right.sequence=3;if(test==4)right.transportEpoch++;
        Check(!GPUFrame::ReadPanelAnnouncement(*frames,123,4,read),"mixed scope/UI/scene frame, active write or changed epoch cannot create a mono announcement");
        right.metadata=saved;right.sequence=2;right.transportEpoch=4;
    }
    Check(!GPUFrame::PanelWithinAnnouncement(announced,ui)&&!GPUFrame::PanelWithinAnnouncement(ui,announced),"post-claim kind changes veto a scope lease before it reaches compositor");
}
}

void PickupIntentChecks(){
    auto* f=new VRIPC::SharedFrames{};f->magic=VRIPC::kMagic;f->version=VRIPC::kVersion;f->bytes=sizeof(*f);
    f->gamePid=123;f->captureEnabled=f->hostReady=1;f->inputContext=VRIPC::kInputGame;
    VRIPC::PublishHudIntent(*f,false,90,false,2,true);
    Check(VRIPC::ReadVaultIntent(*f,90).pressed&&!VRIPC::ReadHudIntent(*f,90)&&!VRIPC::ReadSecondaryFireIntent(*f,90).pressed,"vault uses independent filtered host bit without changing HUD/fire");
    Check(!VRIPC::ReadVaultIntent(*f,191).valid&&!VRIPC::ReadVaultIntent(*f,89).valid,"stale and future vault requests are rejected");
    f->inputContext=VRIPC::kInputMenu;Check(!VRIPC::ReadVaultIntent(*f,90).valid,"menu cannot authorize native traversal");f->inputContext=VRIPC::kInputGame;
    VRIPC::PublishHudIntent(*f,false,91);Check(!VRIPC::ReadVaultIntent(*f,91).pressed,"release clears vault immediately");
    VRIPC::PublishHudIntent(*f,true,91,false,2,false,0,true);
    Check(VRIPC::ReadRecoveryIntent(*f,91)&&VRIPC::ReadHudIntent(*f,91)&&!VRIPC::ReadVaultIntent(*f,91).pressed,
          "recovery has its own fresh gameplay intent");
    f->inputContext=VRIPC::kInputMenu;Check(!VRIPC::ReadRecoveryIntent(*f,91),"menu cannot authorize recovery");
    f->inputContext=VRIPC::kInputGame;Check(!VRIPC::ReadRecoveryIntent(*f,192),"stale recovery expires");
    for(unsigned hand=0;hand<2;++hand){
        VRIPC::PublishHudIntent(*f,true,100,true,hand);const auto p=VRIPC::ReadPickupIntent(*f,100);
        Check(p.valid&&p.hand==hand&&VRIPC::ReadSecondaryFireIntent(*f,100).pressed&&VRIPC::ReadHudIntent(*f,100),"hand pickup metadata shares one coherent host publication with HUD and independent fire");
        Check(!VRIPC::ReadPickupIntent(*f,201).valid&&!VRIPC::ReadPickupIntent(*f,99).valid,"stale/future pickup input cannot select a hand");
    }
    for(unsigned hand=0;hand<2;++hand){
        VRIPC::PublishHudIntent(*f,true,100,true,2,false,0,false,hand);
        const auto press=VRIPC::ReadPickupIntent(*f,101);
        Check(press.valid&&press.hand==2&&press.eject==hand&&VRIPC::ReadSecondaryFireIntent(*f,101).pressed,
              "eject hand is independent of promotion and fire");
        Check(!VRIPC::ReadPickupIntent(*f,201).valid,"stale eject expired");
        f->inputContext=VRIPC::kInputMenu;
        Check(!VRIPC::ReadPickupIntent(*f,101).valid,"menu cancels direct eject");
        f->inputContext=VRIPC::kInputGame;
    }
    f->hudFlags=VRIPC::kEjectLeft|VRIPC::kEjectRight;
    Check(!VRIPC::ReadPickupIntent(*f,100).valid,"reject ambiguous eject");
    f->hudFlags=12;Check(!VRIPC::ReadPickupIntent(*f,100).valid,"ambiguous both-hand intent fails closed");
    VRIPC::PublishHudIntent(*f,false,200,false,0);f->inputContext=VRIPC::kInputMenu;
    Check(!VRIPC::ReadPickupIntent(*f,200).valid,"menu cannot authorize pickup hand routing");
    f->inputContext=VRIPC::kInputGame;++f->hudSequence;
    Check(!VRIPC::ReadPickupIntent(*f,200).valid,"torn host publication cannot become pickup permission");
    delete f;
}

void HudIntentChecks(){
    auto* f=new VRIPC::SharedFrames{};f->magic=VRIPC::kMagic;f->version=VRIPC::kVersion;f->bytes=sizeof(*f);f->gamePid=123;f->captureEnabled=1;f->hostReady=1;
    Check(!VRIPC::ReadHudIntent(*f,100),"unpublished HUD intent is hidden");
    VRIPC::PublishHudIntent(*f,true,100);
    Check(VRIPC::ReadHudIntent(*f,100)&&VRIPC::ReadHudIntent(*f,200),"fresh held HUD intent includes100ms boundary");
    Check(!VRIPC::ReadHudIntent(*f,201)&&!VRIPC::ReadHudIntent(*f,99),"stale or future HUD intent is hidden");
    ++f->hudSequence;Check(!VRIPC::ReadHudIntent(*f,120),"torn HUD publication is rejected");++f->hudSequence;
    f->hudFlags=256;Check(!VRIPC::ReadHudIntent(*f,120),"unknown host HUD flags are rejected");f->hudFlags=1;
    f->version=12;Check(!VRIPC::ReadHudIntent(*f,120),"older host cannot authorize HUD intent");f->version=VRIPC::kVersion;
    f->hostReady=0;Check(!VRIPC::ReadHudIntent(*f,120),"disconnected host hides HUD");f->hostReady=1;
    f->shutdown=1;Check(!VRIPC::ReadHudIntent(*f,120),"shutting-down host hides HUD");f->shutdown=0;
    VRIPC::PublishHudIntent(*f,false,130);Check(!VRIPC::ReadHudIntent(*f,130),"button release clears HUD immediately");
    VRIPC::PublishHudIntent(*f,true,0xfffffffcu);Check(VRIPC::ReadHudIntent(*f,5),"HUD freshness survives tick wrap");
    delete f;
}
void SecondaryFireChecks(){
    auto f=std::make_unique<VRIPC::SharedFrames>();f->magic=VRIPC::kMagic;f->version=VRIPC::kVersion;f->bytes=sizeof(*f);
    f->gamePid=123;f->captureEnabled=1;f->hostReady=1;f->inputContext=VRIPC::kInputGame;
    auto read=[&](DWORD now){return VRIPC::ReadSecondaryFireIntent(*f,now);};
    Check(!read(100).valid,"unpublished filtered trigger cannot authorize native secondary fire");
    VRIPC::PublishHudIntent(*f,false,100,true);auto input=read(100);
    Check(input.valid&&input.pressed&&input.tick==100&&!VRIPC::ReadHudIntent(*f,100),"filtered secondary trigger is independent of HUD flag");
    VRIPC::PublishHudIntent(*f,true,101,true);
    Check(read(101).valid&&read(101).pressed&&VRIPC::ReadHudIntent(*f,101),"flags3 means HUD plus filtered secondary, no ABI change");
    VRIPC::PublishHudIntent(*f,true,102);
    Check(read(102).valid&&!read(102).pressed&&VRIPC::ReadHudIntent(*f,102),"legacy three-argument publication releases secondary while retaining HUD");
    VRIPC::PublishHudIntent(*f,false,103,false);
    Check(read(103).valid&&!read(103).pressed&&!VRIPC::ReadHudIntent(*f,103),"filtered release is a valid fresh input, distinct from missing host");
    VRIPC::PublishHudIntent(*f,false,104,true);
    Check(read(204).valid&&!read(205).valid&&!read(103).valid,"trigger accepts100ms boundary, rejects stale/future publication");
    ++f->hudSequence;Check(!read(105).valid,"active odd host write cannot authorize fire");++f->hudSequence;
    f->hudFlags=256;Check(!read(105).valid&&!VRIPC::ReadHudIntent(*f,105),"unknown intent bits invalidate both consumers");f->hudFlags=2;
    f->magic=0;Check(!read(105).valid,"foreign mapping magic rejected");f->magic=VRIPC::kMagic;
    f->version=12;Check(!read(105).valid,"old host layout cannot authorize secondary fire");f->version=VRIPC::kVersion;
    f->bytes--;Check(!read(105).valid,"mapping byte-count mismatch rejected");f->bytes=sizeof(*f);
    f->gamePid=0;Check(!read(105).valid,"unidentified session cannot authorize secondary fire");f->gamePid=123;
    f->captureEnabled=0;Check(!read(105).valid,"capture stop immediately invalidates filtered trigger");f->captureEnabled=1;
    f->hostReady=0;Check(!read(105).valid,"host restart/disconnect cannot retain old held trigger");f->hostReady=1;
    f->shutdown=1;Check(!read(105).valid,"shutdown cannot retain old held trigger");f->shutdown=0;
    for(LONG context:{VRIPC::kInputUnknown,VRIPC::kInputMenu,VRIPC::kInputSuspended,VRIPC::kInputInventory,VRIPC::kInputMap}){
        f->inputContext=context;Check(!read(105).valid,"menu/map/inventory/unknown context cannot authorize gameplay secondary fire");}
    f->inputContext=VRIPC::kInputGame;
    VRIPC::PublishHudIntent(*f,false,0xFFFFFFFCu,true);Check(read(5).valid&&read(5).pressed,"filtered fire freshness survives DWORD tick wrap");
    VRIPC::PublishHudIntent(*f,true,1000,false);
    std::atomic<bool> done{false};std::thread producer([&](){for(unsigned i=0;i<20000;++i){const bool secondary=(i&1)!=0;
        VRIPC::PublishHudIntent(*f,!secondary,1000+unsigned(secondary),secondary);}done=true;});
    bool coherent=true;unsigned accepted=0;
    do{const auto state=VRIPC::Detail::ReadHostIntent(*f,1001);
        if(state.valid){++accepted;if((state.tick==1000&&state.flags!=1)||(state.tick==1001&&state.flags!=2))coherent=false;}
    }while(!done.load());producer.join();
    const auto final=VRIPC::Detail::ReadHostIntent(*f,1001);if(final.valid)++accepted;
    Check(accepted&&coherent&&final.valid&&final.flags==2&&final.tick==1001,"concurrent host seqlock never mixes filtered trigger and HUD timestamps");
    Check(offsetof(VRIPC::SharedFrames,hudSequence)==236&&offsetof(VRIPC::SharedFrames,hudFlags)==244&&VRIPC::kVersion==15,
        "filtered trigger retains header words in the v14 full-resolution CPU layout");
}
int main() {
    HudIntentChecks();PickupIntentChecks();SecondaryFireChecks();
    MatchingPairs();InterruptedPairs();GPURingPairs();GPUReadyPanels();GPUScopeMono();
    Check(VRIPC::kVersion==15,"full-resolution CPU images require the matching IPC host");
    Check(VRIPC::ValidImageDimensions(3840,2160,VRIPC::kGPU)&&VRIPC::ValidImageDimensions(3840,2160,VRIPC::kCPU),"both GPU and compatibility paths preserve full4K");
    Check(!VRIPC::ValidImageDimensions(4097,2160,VRIPC::kGPU)&&!VRIPC::ValidImageDimensions(1920,1080,3),"oversized GPU and unknown transport rejected");
    const auto gpu=FrameCopy::Fit(3840,2160,VRIPC::kMaxGPUWidth,VRIPC::kMaxGPUHeight);
    const auto cpu=FrameCopy::Fit(3840,2160,VRIPC::kMaxWidth,VRIPC::kMaxHeight);
    Check(gpu.width==3840&&gpu.height==2160&&cpu.width==3840&&cpu.height==2160,"CPU capture no longer downscales4K to2048x1152");
    Check(VRIPC::kMaxImageBytes==33177600,"bounded full4K CPU arena");
    Check(!VRIPC::ValidImageDimensions(3841,2160,VRIPC::kCPU)&&!VRIPC::ValidImageDimensions(3840,2161,VRIPC::kCPU),"oversized CPU images remain rejected");
    Check(offsetof(VRIPC::SharedFrames,gameplaySequence)==224&&offsetof(VRIPC::SharedFrames,gameplayFlags)==232,
          "cover and weapon-controller feedback reuses header padding in both ABIs");
    Check(offsetof(VRIPC::EyeFrame,transport)==4&&offsetof(VRIPC::EyeFrame,gpuSlot)==12,"GPU tokens reuse eye header padding in both ABIs");
    Check(offsetof(VRIPC::SharedFrames,nativeMenuReadyTick)==204,"native menu mailbox has identical x86/x64 ABI");
    Check(offsetof(VRIPC::SharedFrames,menuCommand)==220,"native menu payload has identical x86/x64 ABI");
    Check(offsetof(VRIPC::SharedFrames,trackingTurnYaw)==200,"virtual yaw has identical x86/x64 ABI");
    Check(offsetof(VRIPC::SharedFrames,trackingSensorTime)==192,"clock has identical x86/x64 ABI");
    Check(offsetof(VRIPC::SharedFrames,eyes)==256,"both eyes retain cache-line alignment");
    std::printf("Stereo pairing and IPC ABI: %u checks passed (%u-bit).\n",checks,unsigned(sizeof(void*)*8));
}
