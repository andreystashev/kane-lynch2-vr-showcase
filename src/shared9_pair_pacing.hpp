#pragma once
#include "gpu_shared9_ipc.hpp"
#include "cpu_timer.hpp"

namespace SharedD3D9 {
// Only the producer touches this record, under gpuLock. Reserving the second
// texture does not issue a copy or expose metadata to the consumer.
struct PairReservation {
    unsigned right=Slots,generation=0,epoch=0;
    // A failed right reservation also surfaces as a left capture miss.
    // Record the actual failed half. All fields stay producer-local.
    struct Rejections {
        std::uint64_t left=0,right=0,fresh=0,contended=0,writing=0,reading=0,mixed=0,other=0;
    } rejected;
    LONG previous=Free;
    VRIPC::EyeMetadata left{};

    void Cancel(Shared& shared){
        if(right<Slots)Change(shared.slots[right],generation,Writing,previous);
        right=Slots;
    }
    unsigned Finish(Shared& shared,unsigned id,unsigned transport,const VRIPC::EyeMetadata& eye){
        if(right<Slots&&generation==id&&epoch==transport&&left.frameId+1==eye.frameId&&
           eye.poseValid==VRIPC::kSceneFrame&&eye.width==left.width&&eye.height==left.height&&
           SamePose(left,eye)&&Load(shared.slots[right].state)==Writing&&shared.slots[right].generation==id){
            const unsigned slot=right;right=Slots;return slot;
        }
        Cancel(shared);return Slots;
    }
    // Prefer unused textures, then stale copies. Give the last freshly
    // completed image a full 120 Hz host tick before recycling it. Without
    // this, Poll can complete a query and immediately overwrite the image.
    unsigned Acquire(Shared& shared,unsigned id,const bool* pending,unsigned side,
                            unsigned cursor,std::uint64_t now,LONG& previous){
        const auto start=side*PerEye;
        unsigned oldest=Slots,available=0;
        for(unsigned n=0;n<PerEye;++n){
            const auto i=start+(cursor+n)%PerEye;
            const auto& s=shared.slots[i];
            if(pending[i]||s.generation!=id)continue;
            const auto state=Load(s.state);
            if(state==Free&&Change(shared.slots[i],id,Free,Writing)){previous=Free;return i;}
            if(state!=Ready)continue;
            ++available;
            if(oldest==Slots||s.serial<shared.slots[oldest].serial)oldest=i;
        }
        if(oldest==Slots){
            // Observe occupancy only on a miss. The host can release a slot
            // during this snapshot. Never change ownership for diagnostics.
            unsigned producer=0,consumer=0;
            for(unsigned i=start;i<start+PerEye;++i){
                const LONG state=Load(shared.slots[i].state);
                if(pending[i]||state==Writing)++producer;
                else if(state==Reading||state==ReadPending)++consumer;
            }
            if(producer==PerEye)++rejected.writing;
            else if(consumer==PerEye)++rejected.reading;
            else if(producer+consumer==PerEye)++rejected.mixed;
            else ++rejected.other;
            return Slots;
        }
        auto& s=shared.slots[oldest];
        if(available==1&&s.readyCounter&&s.metadata.poseValid==VRIPC::kSceneFrame&&
           FrameMetrics::ElapsedMicroseconds(s.readyCounter,now)<8400){++rejected.fresh;return Slots;}
        if(!Change(s,id,Ready,Writing)){++rejected.contended;return Slots;}
        previous=Ready;return oldest;
    }
    unsigned Begin(Shared& shared,unsigned id,unsigned transport,const bool* pending,const unsigned* cursor,
                   const VRIPC::EyeMetadata& eye,std::uint64_t now){
        Cancel(shared);
        LONG from=Free;
        const auto first=Acquire(shared,id,pending,0,cursor[0],now,from);
        if(first==Slots){++rejected.left;return Slots;}
        right=Acquire(shared,id,pending,1,cursor[1],now,previous);
        if(right==Slots){++rejected.right;Change(shared.slots[first],id,Writing,from);return Slots;}
        generation=id;epoch=transport;left=eye;
        return first;
    }
};

// Pace the start of the next native stereo update, before sampling tracking.
// No catch-up burst after a stall, nor an extra period after a slow Present.
struct PairClock {
    std::uint64_t last=0;
    unsigned hz=0;
    unsigned Delay(std::uint64_t now,unsigned target){
        if(!last||hz!=target||target<60||target>144||now<last){
            last=now;hz=target;return 0;
        }
        const unsigned period=(1000000+target/2)/target;
        const auto due=last+period;
        // Keep phase across small timer overshoots. A variable-cost scene
        // may use up to 1.5 ms of its previous overrun on a faster frame.
        // Never build a backlog over long frames or a loading transition.
        if(now>=due){
            const auto late=now-due;
            last=late>period/2?now:now-(late<1500?late:1500);
            return 0;
        }
        const unsigned delay=unsigned(due-now);
        if(delay<200){last=now;return 0;}
        last=due;
        return delay;
    }
};
}
