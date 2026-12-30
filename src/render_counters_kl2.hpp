#pragma once

#include <atomic>
#include <cstdint>

// These are cumulative diagnostic counters only. One qualified native
// submission can issue tens of thousands of updates on the same thread.
// Other threads and nested consumers retain immediate accounting.
namespace RenderCountersKL2 {
enum Slot : unsigned {
    World, Mesh, NegativeMesh, NegativeHead, Constants, Indexed, ShaderHit,
    OtherShader, Avoided, Draw0, Draw1, Draw2, Draw3, Count
};
inline std::atomic<std::uint64_t> totals[Count]{};
inline std::atomic<std::uint64_t> flushed{0};
struct Local {
    unsigned depth=0;
    bool enabled=false;
    std::uint32_t counts[Count]{};
};
inline thread_local Local local;
inline void Increment(unsigned slot){
    if(local.enabled&&local.depth==1)++local.counts[slot];
    else totals[slot].fetch_add(1,std::memory_order_relaxed);
}
inline std::uint64_t Total(unsigned slot){
    return totals[slot].load(std::memory_order_relaxed);
}
class Submission {
public:
    explicit Submission(bool batch){
        if(!local.depth++)local.enabled=batch;
    }
    ~Submission(){
        if(--local.depth||!local.enabled)return;
        local.enabled=false;
        std::uint64_t n=0;
        for(unsigned i=0;i<Count;++i){
            const auto value=local.counts[i];
            if(!value)continue;
            totals[i].fetch_add(value,std::memory_order_relaxed);
            n+=value;local.counts[i]=0;
        }
        flushed.fetch_add(n,std::memory_order_relaxed);
    }
    Submission(const Submission&)=delete;
    Submission& operator=(const Submission&)=delete;
};
}
