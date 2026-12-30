#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include "native_draw_census_kl2.hpp"

// Bounded observation of the exact native cdecl command consumer. No native
// function is called and no queue, event, index or engine state is changed.
// A matching queue hash is evidence about reads, never replay permission.
namespace NativeConsumerKL2Probe {
constexpr unsigned KindCount=0x7a,MaximumCommands=512,MaximumQueueBytes=64*1024;
constexpr std::uint32_t ConsumerRva=0x3c1c30,GpuReturnRva=0x3c1e80;
constexpr std::uint32_t AsyncReturnRva=0x16139e,SyncReturnRva=0x26e548;
constexpr unsigned OuterReturnOffset=0x9d0,OuterArgumentOffset=0x9d4;
struct Observation {
    bool profileKnown=false,stackKnown=false,known=false,stableBounds=false;
    bool histogramComplete=false,hashKnown=false;
    bool byteLimitReached=false,commandLimitReached=false,invalidHeader=false;
    bool threadingKnown=false;unsigned separateProducer=0,asynchronousBackend=0;
    std::uint32_t callerRva=0,renderer=0,input=0,selector=0,queue=0,begin=0,end=0;
    unsigned bytes=0,commands=0,unknownKinds=0,readCalls=0,readBytes=0;
    std::uint64_t byteHash=0;
    std::array<unsigned,KindCount> kinds{};
    NativeDrawCensusKL2::Census drawCensus;
};
inline bool Address(std::uintptr_t at,std::size_t bytes){return at>=0x10000&&bytes&&bytes<=UINT32_MAX&&at<=UINT32_MAX-bytes;}
template<class Read> class Reader {
    Read& read_;Observation& result_;
public:
    Reader(Read& read,Observation& result):read_(read),result_(result){}
    bool Bytes(std::uintptr_t at,void* output,std::size_t bytes){
        if(!Address(at,bytes))return false;
        ++result_.readCalls;result_.readBytes+=static_cast<unsigned>(bytes);return read_(at,output,bytes);
    }
    bool Word(std::uintptr_t at,std::uint32_t& output){return Bytes(at,&output,sizeof(output));}
    template<std::size_t N> bool Signature(std::uintptr_t at,const unsigned char (&expected)[N]){
        unsigned char bytes[N];return Bytes(at,bytes,N)&&!std::memcmp(bytes,expected,N);
    }
};
template<class Read> bool Profile(Reader<Read>& read,std::uintptr_t image){
    // These spans establish the exact native frame/stack layout and both
    // allowed parents. The ordinary supported-EXE gate remains mandatory.
    const unsigned char prologue[]={0xa1,0x40,0x26,0xdd,0,0x81,0xec,0xb4,9,0,0,0x53,0x8b,0x98,0x70,9,0,0};
    const unsigned char saves[]={0x56,0x57},packetSave[]={0x55};
    const unsigned char gpuCall[]={0x8d,0x8d,0xa4,0,0,0,0x51,0x8b,0xc8,0xe8,0xa0,0x46,0xf5,0xff};
    const unsigned char epilogue[]={0x8b,0xc3,0x5b,0x81,0xc4,0xb4,9,0,0,0xc3};
    const unsigned char asyncCall[]={0x50,0xe8,0x92,8,0x26,0},syncCall[]={0x50,0xe8,0xe8,0x36,0x15,0};
    return Address(image,0x9d2644)&&read.Signature(image+ConsumerRva,prologue)&&
        read.Signature(image+0x3c1c6b,saves)&&read.Signature(image+0x3c1d6b,packetSave)&&
        read.Signature(image+0x3c1e72,gpuCall)&&read.Signature(image+0x3c4c17,epilogue)&&
        read.Signature(image+0x161398,asyncCall)&&read.Signature(image+0x26e542,syncCall);
}
template<class Read> Observation Observe(Read read,std::uintptr_t image,std::uintptr_t hookFrame,
        std::uintptr_t packet,std::uintptr_t observedQueue,std::uintptr_t observedBegin,std::uintptr_t observedEnd){
    Observation result;Reader<Read> memory(read,result);
    result.profileKnown=Profile(memory,image);if(!result.profileKnown)return result;
    std::uint32_t gpuReturn=0,plane=0,parent=0,input=0;
    if(!Address(hookFrame,OuterArgumentOffset+4)||!Address(packet,0xb4)||
       !memory.Word(hookFrame+4,gpuReturn)||gpuReturn!=image+GpuReturnRva||
       !memory.Word(hookFrame+8,plane)||plane!=packet+0xa4||
       !memory.Word(hookFrame+OuterReturnOffset,parent)||
       (parent!=image+AsyncReturnRva&&parent!=image+SyncReturnRva)||
       !memory.Word(hookFrame+OuterArgumentOffset,input))return result;
    result.stackKnown=true;result.callerRva=parent-static_cast<std::uint32_t>(image);result.input=input;
    std::uint32_t system=0,argument=0;
    if(!memory.Word(image+0x9d2640,system)||!Address(system,0x974)||
       !memory.Word(std::uintptr_t(system)+0x970,result.renderer)||!Address(result.renderer,0x100)||
       !memory.Word(std::uintptr_t(result.renderer)+0xfc,argument)||argument!=input||
       !Address(input,0xa8698)||!memory.Word(std::uintptr_t(input)+0xa8694,result.selector)||result.selector>1||
       !memory.Word(std::uintptr_t(input)+0xa868c+result.selector*4,result.queue)||result.queue!=observedQueue||
       !Address(result.queue,0x18)||!memory.Word(std::uintptr_t(result.queue)+0x14,result.begin)||
       !memory.Word(std::uintptr_t(result.queue)+0xc,result.end)||result.begin!=observedBegin||result.end!=observedEnd||
       result.end<result.begin||!Address(result.begin,result.end-result.begin)||
       packet<result.begin||packet>result.end||result.end-packet<0xb4)return result;
    result.known=true;result.bytes=result.end-result.begin;
    unsigned char producer=0,backend=0;
    result.threadingKnown=memory.Bytes(std::uintptr_t(input)+0xa8668,&producer,1)&&memory.Bytes(std::uintptr_t(result.renderer)+0x11b5,&backend,1)&&producer<=1&&backend<=1;
    result.separateProducer=producer;result.asynchronousBackend=backend;
    {
        std::uintptr_t at=result.begin;const auto prefixEnd=at+std::min(result.bytes,MaximumQueueBytes);
        while(at<prefixEnd&&result.commands<MaximumCommands){
            std::uint32_t header[7]{};
            if(prefixEnd-at<sizeof(header)){
                if(result.end-at<sizeof(header))result.invalidHeader=true;else result.byteLimitReached=true;break;
            }
            if(result.end-at<sizeof(header)||!memory.Bytes(at,header,sizeof(header))||
               header[6]<sizeof(header)||header[6]%4||header[6]>result.end-at){result.invalidHeader=true;break;}
            if(header[0]<KindCount)++result.kinds[header[0]];else ++result.unknownKinds;
            ++result.commands;at+=header[6];
        }
        result.byteLimitReached=result.byteLimitReached||result.bytes>MaximumQueueBytes;
        result.commandLimitReached=result.commands==MaximumCommands&&at<result.end;
        result.histogramComplete=at==result.end&&!result.byteLimitReached;
    }
    if(result.bytes<=MaximumQueueBytes){
        // Read at most64KiB in fixed4KiB chunks. No heap scratch, unbounded
        // list traversal, waits, file I/O or second native render pass.
        unsigned char scratch[4096];std::uint64_t hash=14695981039346656037ull;std::uintptr_t at=result.begin;
        while(at<result.end){const auto count=std::min<std::size_t>(sizeof(scratch),result.end-at);
            if(!memory.Bytes(at,scratch,count))break;
            for(std::size_t n=0;n<count;++n){hash^=scratch[n];hash*=1099511628211ull;}at+=count;
        }
        result.hashKnown=at==result.end;if(result.hashKnown)result.byteHash=hash;
    }
    result.drawCensus=NativeDrawCensusKL2::Capture(read,image,result.begin,result.end);
    std::uint32_t selector=0,queue=0,begin=0,end=0;
    result.stableBounds=memory.Word(std::uintptr_t(input)+0xa8694,selector)&&selector==result.selector&&
        memory.Word(std::uintptr_t(input)+0xa868c+selector*4,queue)&&queue==result.queue&&
        memory.Word(std::uintptr_t(queue)+0x14,begin)&&begin==result.begin&&
        memory.Word(std::uintptr_t(queue)+0xc,end)&&end==result.end;
    if(!result.stableBounds)result.known=false;
    return result;
}
}
