#pragma once
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>

namespace NativePostprocessKL2Math {
enum class Pass { Other, MovementHistory, FinalLens, SmearLens, CensorLens, Flare, WindowRefraction, FlareAlpha, FlareColour };
constexpr unsigned kDrawSlots[4]={81,82,83,84};
constexpr std::uintptr_t kMovementCallerRva=0x10F1E;
constexpr std::uintptr_t kFinalCallerRva=0x10BF7;
constexpr std::uintptr_t kSmearCallerRva=0x3C37BC;
constexpr std::uintptr_t kMovementShaderRva=0x7965B0;
constexpr std::uintptr_t kFinalShaderRva=0x7956B8;
constexpr std::uintptr_t kSmearShaderRva=0x7942A8;
constexpr std::uintptr_t kCensorShaderRva=0x796848;
constexpr std::uintptr_t kFlareShaderRva=0x794B10;
constexpr std::uintptr_t kFlareAlphaShaderRva=0x7916D0,kFlareColourShaderRva=0x7970A8;
constexpr std::size_t kMovementShaderBytes=0x294;
constexpr std::size_t kFinalShaderBytes=0xA58;
constexpr std::size_t kSmearShaderBytes=0x864;
constexpr std::size_t kCensorShaderBytes=0x30C;
constexpr std::size_t kFlareShaderBytes=832;
constexpr std::size_t kMaximumShaderBytes=4096;

inline Pass AtCaller(std::uintptr_t rva) {
    return rva==kMovementCallerRva?Pass::MovementHistory:
           rva==kFinalCallerRva?Pass::FinalLens:
           rva==kSmearCallerRva?Pass::SmearLens:Pass::Other;
}
inline std::uintptr_t ShaderRva(Pass pass) {
    return pass==Pass::MovementHistory?kMovementShaderRva:
           pass==Pass::FinalLens?kFinalShaderRva:
           pass==Pass::SmearLens?kSmearShaderRva:
           pass==Pass::CensorLens?kCensorShaderRva:pass==Pass::Flare?kFlareShaderRva:
           pass==Pass::FlareAlpha?kFlareAlphaShaderRva:pass==Pass::FlareColour?kFlareColourShaderRva:0;
}
inline std::size_t ShaderBytes(Pass pass) {
    return pass==Pass::MovementHistory?kMovementShaderBytes:
           pass==Pass::FinalLens?kFinalShaderBytes:
           pass==Pass::SmearLens?kSmearShaderBytes:
           pass==Pass::CensorLens?kCensorShaderBytes:pass==Pass::Flare?kFlareShaderBytes:pass==Pass::FlareAlpha?636:pass==Pass::FlareColour?616:0;
}
inline Pass SizeCandidate(std::size_t size) {
    return size==kMovementShaderBytes?Pass::MovementHistory:
           size==kFinalShaderBytes?Pass::FinalLens:
           size==kSmearShaderBytes?Pass::SmearLens:
           size==kCensorShaderBytes?Pass::CensorLens:Pass::Other;
}
// GetFunction may retain, strip or rewrite CTAB/debug comments. They are not
// executable tokens. Compare every version/instruction/operand/constant/END
// word while allowing only well-bounded COMMENT blocks to differ. Never infer
// a pass from a shader size, partial polynomial, name or diagnostic hash.
inline bool EquivalentShader(const void* left,std::size_t leftBytes,const void* right,std::size_t rightBytes) {
    if(!left||!right||leftBytes<8||rightBytes<8||leftBytes%4||rightBytes%4||
       leftBytes>kMaximumShaderBytes||rightBytes>kMaximumShaderBytes)return false;
    const auto word=[](const void* data,std::size_t at){std::uint32_t value;std::memcpy(&value,
        static_cast<const unsigned char*>(data)+at*4,4);return value;};
    if(word(left,0)!=0xffff0300u||word(right,0)!=0xffff0300u)return false;
    const std::size_t leftWords=leftBytes/4,rightWords=rightBytes/4;std::size_t a=1,b=1;
    const auto skip=[&](const void* data,std::size_t words,std::size_t& at){
        while(at<words&&(word(data,at)&0xffffu)==0xfffeu){
            const auto token=word(data,at);
            if(token&0x80000000u)return false;
            const auto count=std::size_t((token>>16)&0x7fffu);
            if(count>words-at-1)return false;at+=count+1;
        }
        return at<words;
    };
    for(;;){
        if(!skip(left,leftWords,a)||!skip(right,rightWords,b))return false;
        const auto token=word(left,a);
        if(token!=word(right,b))return false;
        if(token==0x0000ffffu)return a+1==leftWords&&b+1==rightWords;
        if((token&0xffffu)==0xffffu)return false;
        const auto count=std::size_t((token>>24)&0xfu)+1;
        if(count>leftWords-a||count>rightWords-b)return false;
        for(std::size_t n=1;n<count;++n)if(word(left,a+n)!=word(right,b+n))return false;
        a+=count;b+=count;
    }
}
inline Pass ClassifyBytes(const void* actual,std::size_t size,const void* expected,Pass candidate) {
    return candidate!=Pass::Other&&EquivalentShader(actual,size,expected,ShaderBytes(candidate))?candidate:Pass::Other;
}
inline std::uint64_t Fingerprint(const void* code,std::size_t size) {
    const auto* bytes=static_cast<const unsigned char*>(code);
    std::uint64_t result=14695981039346656037ULL;
    for(std::size_t n=0;n<size;++n){result^=bytes[n];result*=1099511628211ULL;}
    return result;
}
struct ShaderClass {Pass pass=Pass::Other;std::uint32_t bytes=0;std::uint64_t fingerprint=0;};

// The access policy owns COM retain/release in production. Keeping a ref to
// each cached identity prevents an allocator from reusing it for new bytecode.
// External locking covers both lookup and mutations. A late classification
// cannot insert into a different device epoch after Reset/teardown.
template<class Access,std::size_t Capacity=64> class ShaderCache {
public:
    using Identity=typename Access::Identity;
    explicit ShaderCache(Access& access):access_(access) {static_assert(Capacity>0,"nonempty shader cache");}
    ShaderCache(const ShaderCache&)=delete;
    ShaderCache& operator=(const ShaderCache&)=delete;
    ~ShaderCache(){Clear();}
    void SetDevice(std::uintptr_t device) {if(device_!=device){Clear();device_=device;}}
    // A front entry never owns a COM reference. Retire its revision before
    // releasing any retained identity, including on device replacement.
    std::uint64_t Revision() const {return revision_.load(std::memory_order_acquire);}
    void Clear() {
        revision_.fetch_add(1,std::memory_order_release);
        for(auto& entry:entries_)if(entry.identity){access_.Release(entry.identity);entry={};}
        for(auto& slot:index_)slot=0;
        count_=0;device_=0;++epoch_;
    }
    std::uint64_t Epoch() const{return epoch_;}
    std::uintptr_t Device() const{return device_;}
    std::size_t Count() const{return count_;}
    bool Find(std::uintptr_t device,Identity identity,ShaderClass& result) {
        if(!device||device!=device_||!identity)return false;
        const auto slot=Lookup(identity);if(slot==IndexCapacity)return false;
        auto& entry=entries_[index_[slot]-1];entry.used=++clock_;result=entry.value;return true;
    }
    bool Put(std::uintptr_t device,std::uint64_t epoch,Identity identity,ShaderClass value,bool& evicted) {
        evicted=false;
        if(!device||device!=device_||epoch!=epoch_||!identity)return false;
        const auto slot=Lookup(identity);
        if(slot!=IndexCapacity){
            revision_.fetch_add(1,std::memory_order_release);
            auto& entry=entries_[index_[slot]-1];entry.used=++clock_;entry.value=value;return true;
        }
        Entry* oldest=&entries_[0];
        for(auto& entry:entries_) {
            if(!entry.identity){oldest=&entry;break;}
            if(entry.used<oldest->used)oldest=&entry;
        }
        access_.Retain(identity);
        if(oldest->identity){
            revision_.fetch_add(1,std::memory_order_release);
            Erase(oldest->identity);access_.Release(oldest->identity);evicted=true;
        }else ++count_;
        *oldest={identity,value,++clock_};Insert(static_cast<std::size_t>(oldest-entries_));return true;
    }
private:
    struct Entry {Identity identity{};ShaderClass value{};std::uint64_t used=0;};
    static constexpr std::size_t IndexSize(){std::size_t n=2;while(n<Capacity*2)n*=2;return n;}
    static constexpr std::size_t IndexCapacity=IndexSize();
    // Exact retained COM identities, not a shader-bytecode hash. At most half
    // full; collisions always compare the identity. LRU/ref/epoch policy stays
    // unchanged, but every native primitive no longer scans up to 512 entries.
    static std::size_t Bucket(Identity identity){
        auto key=std::hash<Identity>{}(identity);key^=key>>4;key*=std::size_t(0x9E3779B1u);key^=key>>16;
        return key&(IndexCapacity-1);
    }
    std::size_t Lookup(Identity identity)const{
        auto slot=Bucket(identity);
        for(std::size_t n=0;n<IndexCapacity;++n,slot=(slot+1)&(IndexCapacity-1)){
            const auto entry=index_[slot];if(!entry)return IndexCapacity;
            if(entries_[entry-1].identity==identity)return slot;
        }
        return IndexCapacity;
    }
    void Insert(std::size_t entry){
        auto slot=Bucket(entries_[entry].identity);while(index_[slot])slot=(slot+1)&(IndexCapacity-1);
        index_[slot]=entry+1;
    }
    void Erase(Identity identity){
        auto slot=Lookup(identity);if(slot==IndexCapacity)return;
        index_[slot]=0;
        // Reinsert the following collision cluster. No tombstones accumulate
        // across long sessions or repeated LRU evictions.
        for(slot=(slot+1)&(IndexCapacity-1);index_[slot];slot=(slot+1)&(IndexCapacity-1)){
            const auto entry=index_[slot]-1;index_[slot]=0;Insert(entry);
        }
    }
    Access& access_;
    Entry entries_[Capacity]{};
    std::size_t index_[IndexCapacity]{};
    std::size_t count_=0;
    std::uintptr_t device_=0;
    std::uint64_t clock_=0,epoch_=0;
    std::atomic<std::uint64_t> revision_{1};
};

// One table per render thread for ordinary draws only. GetPixelShader has
// already acquired a live reference. Compare integer keys only and never
// use this table to authorize a correction or a draw on another device.
struct OrdinaryShaders {
    struct Tag {
        std::uintptr_t device=0,shader=0;
        std::uint64_t revision=0;
        ShaderClass value{};
    };
    Tag tags[128]{};
    Tag& Slot(std::uintptr_t shader){return tags[((shader>>4)^(shader>>12))&127];}
    bool Find(std::uintptr_t device,std::uintptr_t shader,std::uint64_t revision,ShaderClass& value){
        const auto& t=Slot(shader);
        if(!shader||t.shader!=shader||t.device!=device||t.revision!=revision)return false;
        value=t.value;return true;
    }
    void Remember(std::uintptr_t device,std::uintptr_t shader,std::uint64_t revision,ShaderClass value){
        if(value.pass==Pass::Other)Slot(shader)={device,shader,revision,value};
    }
};

class DrawScope {
public:
    explicit DrawScope(bool& active):active_(active),entered_(!active){if(entered_)active_=true;}
    ~DrawScope(){if(entered_)active_=false;}
    bool Entered() const{return entered_;}
    DrawScope(const DrawScope&)=delete;
    DrawScope& operator=(const DrawScope&)=delete;
private:
    bool& active_;bool entered_;
};

enum class HistoryFailure {None,Texture,Constant,Setup};
// Same transaction is used by the CPU helper and actual device draw path.
// Texture getters hand the scope owned refs, including partial-failure refs.
template<class Access> class HistoryState {
public:
    using Texture=typename Access::Texture;
    explicit HistoryState(Access& access):access_(access){}
    HistoryState(const HistoryState&)=delete;
    HistoryState& operator=(const HistoryState&)=delete;
    ~HistoryState(){Finish();if(current_)access_.Release(current_);if(previous_)access_.Release(previous_);}
    bool Begin() {
        if(begun_)return false;begun_=true;failure_=HistoryFailure::Texture;
        if(!access_.ReadTexture(0,current_)||!current_||!access_.ReadTexture(1,previous_)||!previous_||
           current_==previous_||!access_.ValidTexture(current_)||!access_.ValidTexture(previous_))return false;
        failure_=HistoryFailure::Constant;
        if(!access_.ReadConstants(refresh_))return false;
        for(float value:refresh_)if(!std::isfinite(value))return false;
        float reset[4];std::memcpy(reset,refresh_,sizeof(reset));reset[0]=1.f;
        failure_=HistoryFailure::Setup;restore_=true;
        if(!access_.WriteTexture(1,current_)||!access_.WriteConstants(reset))return false;
        failure_=HistoryFailure::None;return true;
    }
    void Finish() {
        if(!restore_)return;restore_=false;
        const bool constants=access_.WriteConstants(refresh_);
        const bool sampler=access_.WriteTexture(1,previous_);
        if(!constants||!sampler)access_.RestoreFailed();
    }
    HistoryFailure Failure() const{return failure_;}
private:
    Access& access_;Texture current_{},previous_{};
    float refresh_[4]{};bool begun_=false,restore_=false;
    HistoryFailure failure_=HistoryFailure::None;
};

struct UV {float u,v;};
// Literal polynomial in the pinned texSmear shader. SmearBuffer applies
// the same warp to each native scan sample. c0.xy have other meanings.
inline UV Warp(UV uv,const float (&c0)[4]) {
    return {uv.u+c0[3]*uv.v*(uv.v-1.f)*(uv.u-.5f),
            uv.v+c0[2]*uv.u*(uv.u-1.f)*(uv.v-.5f)};
}
inline bool NeutralConstants(const float (&source)[4],float (&result)[4]) {
    for(float value:source)if(!std::isfinite(value))return false;
    std::memcpy(result,source,sizeof(result));
    result[2]=0.f;result[3]=0.f;
    return true;
}

// Access reads/writes exactly ONE pixel constant register (c0) and reports
// failed restoration. Even a failed write can have changed device state.
// Restore before fallback drawing; on success restore after the native draw.
template<class Access> class LensConstants {
public:
    explicit LensConstants(Access& access):access_(access) {}
    LensConstants(const LensConstants&)=delete;
    LensConstants& operator=(const LensConstants&)=delete;
    ~LensConstants(){Finish();}
    bool Begin() {
        if(begun_)return false;
        begun_=true;
        if(!access_.Read(original_)||!NeutralConstants(original_,neutral_))return false;
        captured_=true;
        identity_=original_[2]==0.f&&original_[3]==0.f;
        if(identity_)return true;
        restore_=true;
        applied_=access_.Write(neutral_);
        return applied_;
    }
    void Finish() {
        if(!restore_)return;
        restore_=false;
        if(!access_.Write(original_))access_.RestoreFailed();
    }
    bool Captured() const{return captured_;}
    bool Identity() const{return identity_;}
    bool Applied() const{return applied_;}
    const float* Original() const{return original_;}
private:
    Access& access_;
    float original_[4]{},neutral_[4]{};
    bool begun_=false,captured_=false,identity_=false,restore_=false,applied_=false;
};
}
