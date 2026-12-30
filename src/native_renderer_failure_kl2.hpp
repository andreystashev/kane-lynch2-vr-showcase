#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// Worker-only observation of the native resource-failure state. This never
// invokes native methods, patches instructions, changes pointers, retries a
// resource, dismisses a dialog or changes the renderer's allocation policy.
namespace NativeRendererFailureKL2 {
constexpr std::uint32_t EngineRva=0x9D2640,RendererOffset=0x970;
constexpr std::uint32_t RendererVtableRva=0x797454,RecoverySlot=0x278,RecoveryRva=0x44EB50;
constexpr std::uint32_t GetterRva=0x1F9847,FailureCompareRva=0x44EB85,PreviousCopyRva=0x44EBA7,NotifyRva=0x2C76F0;
constexpr std::uint32_t StateOffset=0x1188,PreviousOffset=0x118C,FailureState=4;

inline bool Address(std::uintptr_t at,std::size_t bytes){
    return at>=0x10000&&bytes&&bytes<=UINT32_MAX&&at<=UINT32_MAX-(bytes-1);
}
template<class Read,class T> bool Value(Read& read,std::uintptr_t at,T& value){
    T local{};if(!Address(at,sizeof(T))||!read(at,&local,sizeof(local)))return false;
    value=local;return true;
}
template<class Read,std::size_t N> bool Match(Read& read,std::uintptr_t at,const unsigned char(&expected)[N]){
    unsigned char local[N]{};return Address(at,N)&&read(at,local,N)&&!std::memcmp(local,expected,N);
}
// The supported-EXE/Steam compatibility gate remains the caller's prerequisite.
// PE32 bounds and exact instructions additionally pin this diagnostic meaning.
// No engine object is needed yet: early startup may still have a null global.
template<class Read> bool Profile(Read read,std::uintptr_t image){
    if(!Address(image,0x40))return false;
    std::uint16_t magic=0;std::uint32_t nt=0;
    if(!Value(read,image,magic)||magic!=0x5A4D||!Value(read,image+0x3C,nt)||nt<0x40||nt>0x100000||!Address(image,nt+88))return false;
    std::uint32_t signature=0,imageBytes=0;std::uint16_t machine=0,optionalBytes=0,optionalMagic=0;
    if(!Value(read,image+nt,signature)||signature!=0x4550||!Value(read,image+nt+4,machine)||machine!=0x14C||
       !Value(read,image+nt+20,optionalBytes)||optionalBytes<64||!Value(read,image+nt+24,optionalMagic)||optionalMagic!=0x10B||
       !Value(read,image+nt+24+56,imageBytes)||imageBytes<=EngineRva+4||imageBytes>64*1024*1024||!Address(image,imageBytes))return false;
    std::uint32_t recovery=0;
    if(!Value(read,image+RendererVtableRva+RecoverySlot,recovery)||recovery!=image+RecoveryRva)return false;
    // mov ecx,[image+9D2640]; mov ecx,[ecx+970]; load vtable+ A4; call.
    unsigned char getter[]={0x8B,0x0D,0,0,0,0,0x8B,0x89,0x70,9,0,0,0x8B,0x11,0x8B,0x82,0xA4,0,0,0,0xFF,0xD0};
    const auto global=std::uint32_t(image+EngineRva);std::memcpy(getter+2,&global,4);
    const unsigned char compare[]={0x83,0xBB,0x88,0x11,0,0,4,0x0F,0x85,0x64,1,0,0};
    const unsigned char previous[]={0x8B,0x83,0x88,0x11,0,0,0x89,0x83,0x8C,0x11,0,0};
    const unsigned char notify[]={0x8B,0x41,0x10,0xC7,0x80,0x88,0x11,0,0,4,0,0,0,0xC3};
    return Match(read,image+GetterRva,getter)&&Match(read,image+FailureCompareRva,compare)&&
        Match(read,image+PreviousCopyRva,previous)&&Match(read,image+NotifyRva,notify);
}
struct Snapshot {
    bool valid=false;
    std::uintptr_t engine=0,renderer=0;
    std::uint32_t state=0,previous=0;
};
// Use only after Profile qualified this same supported image. Values come from
// one complete8-byte state copy; fresh identity reads reject an object switch.
// Invalid/partial reads mean unknown, never a synthetic healthy-state sample.
template<class Read> Snapshot ReadState(Read read,std::uintptr_t image){
    if(!Address(image,EngineRva+4))return {};
    std::uint32_t engine=0,renderer=0,vtable=0,states[2]{},engineAgain=0,rendererAgain=0,vtableAgain=0;
    if(!Value(read,image+EngineRva,engine)||!Address(engine,RendererOffset+4)||
       !Value(read,engine+RendererOffset,renderer)||!Address(renderer,PreviousOffset+4)||
       !Value(read,renderer,vtable)||vtable!=image+RendererVtableRva||
       !read(renderer+StateOffset,states,sizeof(states))||
       !Value(read,image+EngineRva,engineAgain)||engineAgain!=engine||
       !Value(read,engine+RendererOffset,rendererAgain)||rendererAgain!=renderer||
       !Value(read,renderer,vtableAgain)||vtableAgain!=vtable)return {};
    return {true,engine,renderer,states[0],states[1]};
}
struct Episode {
    bool started=false;
    std::uint64_t serial=0,tick=0;
    std::uintptr_t engine=0,renderer=0;
    std::uint32_t state=0,previous=0;
};
class Monitor {
    bool active_=false;
    std::uintptr_t engine_=0,renderer_=0;
    std::uint64_t count_=0;
    Episode last_{};
public:
    Episode Observe(const Snapshot& value,std::uint64_t tick){
        if(!value.valid)return {};
        if(value.state!=FailureState){active_=false;engine_=value.engine;renderer_=value.renderer;return {};}
        if(active_&&engine_==value.engine&&renderer_==value.renderer)return {};
        active_=true;engine_=value.engine;renderer_=value.renderer;
        last_={true,++count_,tick,value.engine,value.renderer,value.state,value.previous};return last_;
    }
    std::uint64_t Count()const{return count_;}
    Episode Last()const{return last_;}
};
}
