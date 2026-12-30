#pragma once
#include <cstdint>

// The attachment checks walk the same parent chain, bounded to eight
// nodes in one immutable rig generation. Never authorize a positive with
// cached links. The actual owner must be verified again on the live path.
namespace NativeGeometryKL2 {
// Only immutable links from one submitted stereo transaction can be
// shared. Reusing a tracking pair or a pose slot alone is insufficient.
struct StereoScope {
    std::uint64_t transaction=0,pair=0,epoch=0;
    std::uintptr_t actor=0,model=0,rest=0;
    std::uint32_t scene=0,reference=0,slot=2;
    bool Valid()const{return transaction&&actor&&model&&rest&&slot<=1;}
    bool Matches(const StereoScope& b) const {
        return Valid()&&transaction==b.transaction&&pair==b.pair&&epoch==b.epoch&&
            actor==b.actor&&model==b.model&&rest==b.rest&&
            scene==b.scene&&reference==b.reference&&slot==b.slot;
    }
};
struct StereoDraw {
    StereoScope scope;
    std::uint64_t draw=0,stamp=0;
    unsigned eye=2;
    void Begin(StereoScope next,std::uint64_t generation,unsigned side){
        if(!generation||side>1||eye>side||!next.Matches(scope))
            stamp=side==0&&next.Valid()?generation:0;
        scope=next;draw=generation;eye=side;
    }
    std::uint64_t Tag(std::uint64_t generation,std::uint32_t index,std::uint64_t ownership,std::uint32_t scene)const{
        return stamp&&generation==draw&&scope.slot==index&&scope.epoch==ownership&&scope.scene==scene?
            stamp:generation;
    }
};
struct Prefix {
    struct Link { std::uintptr_t geometry; std::uint32_t parent,owner; };
    Link nodes[8];
    unsigned count=0;
    bool usable=true;
    const std::uint64_t generation;
    explicit Prefix(std::uint64_t id):generation(id){}
    Prefix(const Prefix&)=delete;
    void Discard(){count=0;usable=false;}

    template<class Reader> bool Capture(std::uintptr_t geometry,std::uint32_t& parent,Reader read){
        std::uint32_t words[5];
        if(!usable||count>=8||geometry<0x10000||geometry>UINT32_MAX-0x64||
           (count&&nodes[count-1].parent!=geometry)||!read(geometry+0x50,words,sizeof words)){
            Discard();
            return false;
        }
        nodes[count++]={geometry,words[0],words[4]};
        parent=words[0];
        return true;
    }
    // A complete, unrelated parent chain can rule out other attachments
    // for this draw. A partial read, potential match or new draw always
    // falls back to the live ownership walk.
    struct DrawLinks {
        struct Record { Link link; std::uint64_t generation; };
        Record entries[2048]{};
        Record& For(std::uintptr_t p){return entries[((p>>4)^(p>>15))&2047];}
    };
    template<class Reader> void Complete(std::uintptr_t geometry,Reader read,DrawLinks* draw=nullptr) {
        if(!usable||(count&&nodes[0].geometry!=geometry))return;
        if(!generation)draw=nullptr;
        if(draw)for(unsigned i=0;i<count;++i)draw->For(nodes[i].geometry)={nodes[i],generation};
        if(count)geometry=nodes[count-1].parent;
        while(geometry&&count<8){
            for(unsigned i=0;i<count;++i)if(nodes[i].geometry==geometry){Discard();return;}
            if(draw){
                const auto& cached=draw->For(geometry);
                if(cached.generation==generation&&cached.link.geometry==geometry){
                    nodes[count++]=cached.link;
                    geometry=cached.link.parent;
                    continue;
                }
            }
            std::uint32_t parent=0;
            if(!Capture(geometry,parent,read))return;
            if(draw)draw->For(geometry)={nodes[count-1],generation};
            geometry=parent;
        }
    }
    bool Excludes(std::uintptr_t geometry,std::uintptr_t root,std::uint64_t id) const {
        if(!root||!usable||!count||(count<8&&nodes[count-1].parent)||!At(0,geometry,id))return false;
        for(unsigned i=0;i<count;++i)if(nodes[i].geometry==root)return false;
        return true;
    }
    const Link* At(unsigned depth,std::uintptr_t geometry,std::uint64_t id) const {
        return id&&generation==id&&depth<count&&nodes[depth].geometry==geometry?&nodes[depth]:nullptr;
    }
};
}
