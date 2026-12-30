#pragma once
#include <array>
#include <cstdint>
#include <cstring>

// One bounded entry for immutable bone roles/topology. Callers provide fresh
// native ownership, resource headers and parent bytes on every lookup, and
// serialize access. Animated roots/palettes never belong in this cache.
namespace RigMetadataCache {
inline constexpr unsigned MaximumBones=128;
struct Key {
    std::uintptr_t player=0,model=0,rest=0,parents=0;
    unsigned count=0;
    std::uint32_t scene=0;
    std::uint64_t ownership=0;
    std::uintptr_t actorRoot=0;
    // Preserve the native DWORD identity without treating an indexed resource
    // handle as a pointer or inventing a nonzero requirement for that handle.
    std::uint32_t roleResource=0;
    bool Valid()const{return player&&model&&rest&&parents&&actorRoot&&count>=2&&count<=MaximumBones&&ownership;}
};
inline bool Same(const Key& a,const Key& b){
    return a.player==b.player&&a.model==b.model&&a.rest==b.rest&&a.parents==b.parents&&
        a.count==b.count&&a.scene==b.scene&&a.ownership==b.ownership&&
        a.actorRoot==b.actorRoot&&a.roleResource==b.roleResource;
}
template<class Value> class Entry {
    Key key_{};
    std::array<std::uint8_t,MaximumBones> parents_{};
    Value value_{};
    bool valid_=false;
public:
    bool Find(const Key& key,const std::uint8_t* parents,Value& output)const{
        if(!valid_||!key.Valid()||!parents||!Same(key_,key)||
           std::memcmp(parents_.data(),parents,key.count))return false;
        output=value_;return true;
    }
    bool Publish(const Key& key,const std::uint8_t* parents,const Value& value){
        if(!key.Valid()||!parents)return false;
        key_=key;std::memcpy(parents_.data(),parents,key.count);value_=value;valid_=true;return true;
    }
    void Clear(){valid_=false;}
};
}
