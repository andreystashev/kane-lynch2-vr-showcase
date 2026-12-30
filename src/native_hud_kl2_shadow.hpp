#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>
#include <algorithm>

// A bounded copy of bytes the native dynamic-buffer writers actually filled.
// Begin invalidates before a native write; Commit runs before native Unlock.
// GPU reads require complete coverage and the same COM/device/format/size.
namespace NativeHudKL2Shadow {
enum class Kind { Vertex,Index16,Index32 };
inline bool InterfaceVertexWriter(std::uint32_t rva){return rva==0x43C7D1||rva==0x43C939;}
inline bool CaptureWriter(Kind kind,std::uint32_t stride,std::uint32_t rva,bool bypassesShadow) {
    if(kind==Kind::Vertex)return !bypassesShadow&&stride==32&&InterfaceVertexWriter(rva);
    return !(bypassesShadow&&kind==Kind::Index16&&stride==2&&rva==0x6C2C);
}
struct Identity {
    std::uintptr_t resource=0,device=0,control=0;
    std::uint32_t capacity=0;
    Kind kind=Kind::Vertex;
};
struct Allocation {
    Identity identity{};
    std::uint32_t offset=0,bytes=0;
    bool discard=false;
    std::uint32_t provenance=0;
    std::uint32_t tick=0;
};
struct ControlHeader {std::uint32_t wrapper=0,mapped=0,capacity=0,end=0;};
template<class Reader> bool ReadControlHeader(std::uintptr_t at,Reader read,ControlHeader& output,bool* fullWindow=nullptr){
    if(fullWindow)*fullWindow=false;
    if(at>UINT32_MAX-sizeof(ControlHeader))return false;
    ControlHeader next;
    if(read(at,&next,sizeof(next))){if(fullWindow)*fullWindow=true;output=next;return true;}
    // A partial failed read never supplies fields. Preserve the original
    // narrow reader when unused bytes cross an inaccessible page.
    if(!read(at,&next.wrapper,4)||!read(at+4,&next.mapped,4)||
       !read(at+8,&next.capacity,4)||!read(at+12,&next.end,4))return false;
    output=next;return true;
}
class Cache {
public:
    static constexpr unsigned MaximumResources=6,MaximumRanges=64;
    static constexpr std::uint32_t MaximumResourceBytes=2*1024*1024;
    static constexpr std::uint32_t MaximumTotalBytes=6*1024*1024;
    // Called under the caller's cache lock before validating a new writer.
    // Only cancels in-flight commits; completed readable spans do not change.
    // False proves there is no resource identity/coverage to invalidate.
    bool RetirePendingWrite(std::uintptr_t resource){
        if(!resource)return false;
        for(auto& slot:slots_)if(slot.identity.resource==resource){
            if(!++serial_)++serial_;slot.serial=serial_;return true;
        }
        return false;
    }
    // Negative-only observation. An uncached resource needs no COM query;
    // an existing resource requires a fresh known device and exact identity
    // to preserve disjoint spans. Unknown/mismatched identities clear it.
    // This never allocates, copies bytes, establishes identity or grants read.
    void InvalidateWrite(const Allocation& allocation){
        const auto& id=allocation.identity;
        if(!id.resource)return;
        for(auto& slot:slots_)if(slot.identity.resource==id.resource){
            if(!id.device||!id.control||!id.capacity||id.capacity>MaximumResourceBytes||!allocation.bytes||
               std::uint64_t(allocation.offset)+allocation.bytes>id.capacity||
               slot.identity.device!=id.device||slot.identity.control!=id.control||slot.identity.capacity!=id.capacity||slot.identity.kind!=id.kind){slot.Reset();return;}
            if(!++serial_)++serial_;slot.serial=serial_;
            if(allocation.discard)slot.count=0;else slot.Invalidate(allocation.offset,allocation.offset+allocation.bytes);
            return;
        }
    }
    std::uint64_t Begin(const Allocation& allocation,bool capture=true) {
        const auto& id=allocation.identity;
        if(!id.resource||!id.device||!id.control||!id.capacity||id.capacity>MaximumResourceBytes||
           !allocation.bytes||std::uint64_t(allocation.offset)+allocation.bytes>id.capacity)return 0;
        Slot* slot=nullptr;
        for(auto& candidate:slots_)if(candidate.identity.resource==id.resource){slot=&candidate;break;}
        if(slot&&!Same(slot->identity,id))slot->Reset();
        // Unknown/unused writers still invalidate any old covered bytes, but
        // must not allocate a multi-megabyte CPU mirror or copy their payload.
        if(!capture) {
            if(slot) {
                if(!++serial_)++serial_;
                slot->serial=serial_;
                if(allocation.discard)slot->count=0;
                else slot->Invalidate(allocation.offset,allocation.offset+allocation.bytes);
            }
            return 0;
        }
        if(!slot)for(auto& candidate:slots_)if(!candidate.identity.resource){slot=&candidate;break;}
        if(!slot){slot=&Oldest();slot->Reset();}
        if(!slot->identity.resource) {
            while(TotalBytes()+id.capacity>MaximumTotalBytes) {
                auto& old=Oldest();if(!old.identity.resource)return 0;old.Reset();
            }
            slot->data.resize(id.capacity);slot->identity=id;
        }
        if(!++serial_)++serial_;
        slot->serial=serial_;
        if(allocation.discard)slot->count=0;
        else slot->Invalidate(allocation.offset,allocation.offset+allocation.bytes);
        return serial_;
    }
    bool Commit(const Allocation& allocation,std::uint64_t token,const void* bytes,std::size_t count) {
        if(!token||!bytes||count!=allocation.bytes)return false;
        return Capture(allocation,token,[&](unsigned char* destination,std::size_t size){
            std::memcpy(destination,bytes,size);return true;
        });
    }
    // Begin already retired this exact destination span. A failed/partial
    // native read may change its bytes, but cannot restore readable coverage.
    // The caller holds its exclusive cache lock across this synchronous read;
    // reader must not retain the destination or reenter/mutate this cache.
    template<class Reader> bool Capture(const Allocation& allocation,std::uint64_t token,Reader reader) {
        if(!token||!allocation.bytes)return false;
        for(auto& slot:slots_)if(Same(slot.identity,allocation.identity)&&slot.serial==token) {
            if(std::uint64_t(allocation.offset)+allocation.bytes>slot.data.size())return false;
            // Retire again even if this token was already committed or its
            // selected span changed. A retry must never partially overwrite
            // bytes that a previous successful capture made readable.
            slot.Invalidate(allocation.offset,allocation.offset+allocation.bytes);
            if(!reader(slot.data.data()+allocation.offset,allocation.bytes))return false;
            slot.Validate(allocation.offset,allocation.offset+allocation.bytes,allocation.provenance,allocation.tick);return true;
        }
        return false;
    }
    bool Read(std::uintptr_t resource,std::uintptr_t device,Kind kind,std::uint32_t capacity,
              std::uint32_t offset,std::uint32_t count,std::vector<unsigned char>& output,
              std::uint32_t* provenance=nullptr,std::uint32_t* tick=nullptr) const {
        if(!count||std::uint64_t(offset)+count>capacity)return false;
        for(const auto& slot:slots_) {
            if(slot.identity.resource!=resource||slot.identity.device!=device||
               slot.identity.kind!=kind||slot.identity.capacity!=capacity)continue;
            for(unsigned i=0;i<slot.count;++i)if(slot.ranges[i].begin<=offset&&
                slot.ranges[i].end>=std::uint64_t(offset)+count) {
                // All identity/coverage checks precede output mutation. Reuse
                // a caller's capacity instead of allocating and discarding a
                // second vector on every successful native UI draw.
                output.resize(count);
                std::memcpy(output.data(),slot.data.data()+offset,count);
                if(provenance)*provenance=slot.ranges[i].provenance;
                if(tick)*tick=slot.ranges[i].tick;
                return true;
            }
        }
        return false;
    }
    std::uint32_t TotalBytes() const {
        std::uint32_t total=0;for(const auto& slot:slots_)total+=slot.identity.capacity;return total;
    }
    void Clear(){for(auto& slot:slots_)slot.Reset();}
private:
    struct Range {std::uint32_t begin=0,end=0,provenance=0,tick=0;};
    struct Slot {
        Identity identity{};
        std::uint64_t serial=0;
        std::vector<unsigned char> data;
        std::array<Range,MaximumRanges> ranges{};
        unsigned count=0;
        void Reset(){identity={};serial=0;count=0;std::vector<unsigned char>().swap(data);}
        void Invalidate(std::uint32_t begin,std::uint32_t end) {
            if(!count||ranges[count-1].end<=begin||ranges[0].begin>=end)return;
            std::array<Range,MaximumRanges> next{};unsigned size=0;bool overflow=false;
            const auto append=[&](Range range){if(size==MaximumRanges)overflow=true;else next[size++]=range;};
            for(unsigned i=0;i<count;++i) {
                const auto range=ranges[i];
                if(range.end<=begin||range.begin>=end)append(range);
                else {
                    if(range.begin<begin)append({range.begin,begin,range.provenance,range.tick});
                    if(range.end>end)append({end,range.end,range.provenance,range.tick});
                }
            }
            if(overflow){count=0;return;}
            ranges=next;count=size;
        }
        void Validate(std::uint32_t begin,std::uint32_t end,std::uint32_t provenance,std::uint32_t tick) {
            // Native dynamic buffers usually append until DISCARD. The
            // existing prefix is already sorted and merged.
            if(!count||ranges[count-1].end<=begin) {
                if(count&&ranges[count-1].end==begin&&ranges[count-1].provenance==provenance) {
                    auto& last=ranges[count-1];
                    last.end=end;
                    if(static_cast<std::int32_t>(tick-last.tick)<0)last.tick=tick;
                } else {
                    if(count==MaximumRanges)count=0;
                    ranges[count++]={begin,end,provenance,tick};
                }
                return;
            }
            std::array<Range,MaximumRanges+1> all{};
            for(unsigned i=0;i<count;++i)all[i]=ranges[i];
            all[count]={begin,end,provenance,tick};
            std::sort(all.begin(),all.begin()+count+1,[](Range a,Range b){return a.begin<b.begin;});
            unsigned size=0;
            for(unsigned i=0;i<count+1;++i) {
                if(size&&all[i].begin<=ranges[size-1].end&&all[i].provenance==ranges[size-1].provenance) {
                    ranges[size-1].end=std::max(ranges[size-1].end,all[i].end);
                    if(static_cast<std::int32_t>(all[i].tick-ranges[size-1].tick)<0)ranges[size-1].tick=all[i].tick;
                }
                else {
                    if(size==MaximumRanges) {
                        // Retire old fragmentation without dropping the
                        // freshly observed allocation about to be drawn.
                        ranges[0]={begin,end,provenance,tick};count=1;return;
                    }
                    ranges[size++]=all[i];
                }
            }
            count=size;
        }
    };
    static bool Same(const Identity& a,const Identity& b) {
        return a.resource&&a.resource==b.resource&&a.device==b.device&&a.control==b.control&&
            a.capacity==b.capacity&&a.kind==b.kind;
    }
    Slot& Oldest() {
        Slot* result=&slots_[0];
        for(auto& slot:slots_)if(slot.identity.resource&&(!result->identity.resource||slot.serial<result->serial))result=&slot;
        return *result;
    }
    std::array<Slot,MaximumResources> slots_{};
    std::uint64_t serial_=0;
};
}
