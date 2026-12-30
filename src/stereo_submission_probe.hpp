#pragma once
#include <array>
#include <cstdint>
#include "native_consumer_kl2_probe.hpp"

// Observation only: these identities are not permission to replay a native
// command buffer. The caller supplies its existing qualified Kind1/eye proof.
// No platform APIs, allocations, synchronization or I/O live in this policy.
namespace StereoSubmissionProbe {
constexpr unsigned Capacity=32,StackCapacity=16,PacketsPerFrame=4;
struct StackFrame {bool moduleKnown=false;std::uint32_t rva=0;};
inline StackFrame ModuleFrame(std::uintptr_t address,std::uintptr_t base,std::uint32_t bytes){
    if(!bytes||address<base||address-base>=bytes)return {};
    return {true,static_cast<std::uint32_t>(address-base)};
}
struct Sample {
    bool valid=false;
    std::uint64_t arm=0,scope=0;
    std::uint32_t tick=0,thread=0;
    std::uint64_t frameGeneration=0,presentSerial=0,pair=0;
    unsigned eye=0;
    std::uintptr_t packet=0,owner=0,begin=0,end=0,view=0,entry=0,source=0,state=0;
    bool queueKnown=false,eyeKnown=false,presentKnown=false,trackingKnown=false;
    std::uint32_t trackingTick=0;std::int32_t recenterAck=0;
    bool sensorTimeKnown=false;double sensorTime=0;
    bool cpuBufferKnown=false,gpuBufferKnown=false;
    unsigned cpuBuffer=0,gpuBuffer=0;
    bool stackKnown=false;unsigned stackCount=0;
    std::array<StackFrame,StackCapacity> stack{};
    NativeConsumerKL2Probe::Observation consumer;
};
struct Ticket {
    std::uint64_t arm=0,scope=0,frame=0;std::uintptr_t packet=0;
    unsigned slot=Capacity;
    bool Valid()const{return slot<Capacity;}
};
struct Snapshot {
    bool enabled=false;
    std::uint64_t arm=0,scope=1,revision=0;
    unsigned attempts=0,captured=0,retired=0;
    std::array<Sample,Capacity> samples{};
};
class Store {
    Snapshot data_;
    std::array<Ticket,Capacity> pending_{};
    std::uint64_t lastFrame_=0;
    unsigned framePackets_=0;
    std::array<std::uintptr_t,PacketsPerFrame> packets_{};
public:
    // Repeated worker polls do not rearm the bounded probe. Only an explicit
    // off->on transition starts another budget and retires old reservations.
    void Configure(bool enabled){
        if(data_.enabled==enabled)return;
        const auto arm=data_.arm+1,scope=data_.scope+1,revision=data_.revision+1;
        data_={};data_.enabled=enabled;data_.arm=arm;data_.scope=scope;data_.revision=revision;
        pending_={};lastFrame_=0;framePackets_=0;packets_={};
    }
    void ResetScope(){
        ++data_.scope;++data_.revision;
        // Keep prior evidence and the spent capture budget across Reset.
        // A reset storm must not turn an opt-in bounded trace into profiling.
        for(auto& ticket:pending_)if(ticket.Valid()){++data_.retired;ticket={};}
        lastFrame_=0;framePackets_=0;packets_={};
    }
    Ticket Reserve(std::uint64_t frame,std::uintptr_t packet){
        if(!data_.enabled||!frame||!packet||data_.attempts==Capacity)return {};
        if(lastFrame_!=frame){lastFrame_=frame;framePackets_=0;packets_={};}
        if(framePackets_==PacketsPerFrame)return {};
        for(unsigned i=0;i<framePackets_;++i)if(packets_[i]==packet)return {};
        packets_[framePackets_++]=packet;
        Ticket ticket{data_.arm,data_.scope,frame,packet,data_.attempts++};
        pending_[ticket.slot]=ticket;++data_.revision;return ticket;
    }
    bool Commit(const Ticket& ticket,const Sample& input){
        if(!ticket.Valid()||!data_.enabled||ticket.arm!=data_.arm||ticket.scope!=data_.scope)return false;
        auto& pending=pending_[ticket.slot];
        if(!pending.Valid()||pending.arm!=ticket.arm||pending.scope!=ticket.scope||
           pending.frame!=ticket.frame||pending.packet!=ticket.packet)return false;
        pending={};
        // Refuse a mismatched/incomplete identity instead of exporting a row
        // that could falsely qualify a parent render-loop or tracking epoch.
        if(!input.queueKnown||!input.eyeKnown||input.eye>1||!input.pair||
           input.frameGeneration!=ticket.frame||input.packet!=ticket.packet||
           !input.owner||!input.view||!input.entry||!input.source||!input.state||
           input.begin>input.packet||input.end<input.packet||input.end-input.packet<0xB4||
           input.stackCount>StackCapacity){++data_.retired;++data_.revision;return false;}
        auto sample=input;sample.valid=true;sample.arm=ticket.arm;sample.scope=ticket.scope;
        data_.samples[ticket.slot]=sample;++data_.captured;++data_.revision;return true;
    }
    Snapshot Read()const{return data_;}
    bool HasBudget()const{return data_.attempts<Capacity;}
};
}
