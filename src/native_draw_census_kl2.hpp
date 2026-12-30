#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cstdio>

// Read-only closure census for the exact native batch dispatcher. Addresses
// identify referenced callbacks, not callbacks proven pure or safe to replay.
namespace NativeDrawCensusKL2 {
constexpr unsigned GraphLimit=16,EntryLimit=256,CommandLimit=512,ByteLimit=65536;
struct Graph {
    std::uint32_t entry=0,a=0,b=0,c=0,vtA=0,vtB=0,vtC=0;
    std::array<std::uint32_t,3> material{}; // B: bind, draw, unbind
    std::array<std::uint32_t,4> technique{}; // C: begin, end, beginPass, endPass
    unsigned references=0;bool methodsInImage=false,selectionKnown=false;
    unsigned layer=0,pass=0;
};
struct Census {
    bool profileKnown=false,boundsValid=false,complete=false,entryLimit=false,graphOverflow=false;
    unsigned commands=0,batches=0,observedEntries=0,invalidArrays=0,unreadableGraphs=0,graphs=0;
    std::uint64_t declaredEntries=0;
    std::array<Graph,GraphLimit> graph{};
    unsigned stateCommands=0;std::uint32_t stateArgument=0,singleton=0;
    bool stateKnown=false;std::uint32_t state=0,variant=0,slotA=0,slotB=0;
};
struct Body {
    bool valid=false;
    std::uint32_t instance=0,subclass=0,subclassVtable=0,draw=0,count=0,first=0,last=0;
    std::uint32_t geometry=0,geometryVtable=0,geometryPasses=0,geometryBind=0,entryVtable=0,entryDraw=0;
    std::uint32_t layer=0,layerVtable=0,layerBind=0,layerEnd=0;
    unsigned technique=0,pass=0;
};
inline bool Address(std::uintptr_t at,std::size_t size){return at>=0x10000&&size&&size<=UINT32_MAX&&at<=UINT32_MAX-size;}
template<class Read> Body CaptureBody(Read read,std::uintptr_t image,std::uintptr_t instance,std::uintptr_t entries,unsigned count){
    Body out;out.instance=std::uint32_t(instance);out.count=count;
    const auto word=[&](std::uintptr_t at,std::uint32_t& value){return Address(at,4)&&read(at,&value,4);};
    std::uint32_t vt=0,material=0,a=0;
    if(!count||count>4096||!Address(entries,count*4)||!word(instance,vt)||vt!=image+0x797a84||!word(instance+8,out.subclass)||
       !word(out.subclass,out.subclassVtable)||(out.subclassVtable!=image+0x798264&&out.subclassVtable!=image+0x7982cc&&out.subclassVtable!=image+0x798334)||
       !word(std::uintptr_t(out.subclassVtable)+0x20,out.draw)||
       out.draw!=image+(out.subclassVtable==image+0x798264?0xc6c0:0x456a60)||
       !word(entries,out.first)||!word(entries+(count-1)*4,out.last)||!word(std::uintptr_t(out.first)+4,a)||!word(std::uintptr_t(a)+4,material)||material!=instance)return out;
    unsigned char selection[2]{};if(!read(std::uintptr_t(out.subclass)+0x82,selection,2)||selection[0]>31)return out;
    out.technique=selection[0];out.pass=selection[1];
    if(!word(out.first,out.entryVtable)||!word(std::uintptr_t(out.entryVtable)+4,out.entryDraw)||
       !word(std::uintptr_t(out.first)+12,out.geometry)||!word(out.geometry,out.geometryVtable)||
       !word(std::uintptr_t(out.geometryVtable)+0x14,out.geometryPasses)||!word(std::uintptr_t(out.geometryVtable)+0x18,out.geometryBind)||
       !word(std::uintptr_t(out.subclass)+12+out.technique*4,out.layer)||!word(out.layer,out.layerVtable)||
       !word(std::uintptr_t(out.layerVtable)+0x1c,out.layerBind)||!word(std::uintptr_t(out.layerVtable)+0x20,out.layerEnd))return out;
    out.valid=true;return out;
}
inline bool SameIdentity(const Body& a,const Body& b){return a.valid&&b.valid&&a.instance==b.instance&&a.subclass==b.subclass&&a.subclassVtable==b.subclassVtable&&a.draw==b.draw&&a.count==b.count&&a.first==b.first&&a.last==b.last&&a.geometry==b.geometry&&a.geometryVtable==b.geometryVtable&&a.entryVtable==b.entryVtable&&a.entryDraw==b.entryDraw&&a.layer==b.layer&&a.layerVtable==b.layerVtable&&a.technique==b.technique&&a.pass==b.pass;}
template<class Read> Census Capture(Read read,std::uintptr_t image,std::uintptr_t begin,std::uintptr_t end){
    Census out;
    const auto word=[&](std::uintptr_t at,std::uint32_t& value){return Address(at,4)&&read(at,&value,4);};
    const auto match=[&](std::uintptr_t rva,const auto& expected){
        std::array<unsigned char,32> actual{};return Address(image+rva,sizeof(expected))&&read(image+rva,actual.data(),sizeof(expected))&&!std::memcmp(actual.data(),expected,sizeof(expected));};
    const unsigned char dispatcher[]={0x83,0xec,0x10,0x56,0x8b,0x74,0x24,0x1c,0x85,0xf6};
    const unsigned char graphLoad[]={0x8b,0x44,0x24,0x24,0x8b,0x0c,0x98,0x8b,0x51,4,0x8b,0x42,4,0x8b,0x68,8};
    out.profileKnown=match(0x1b5650,dispatcher)&&match(0x1b5677,graphLoad);
    if(!out.profileKnown||end<=begin||end-begin>ByteLimit||!Address(begin,end-begin))return out;
    out.boundsValid=true;auto cursor=begin;
    while(cursor<end&&out.commands<CommandLimit){
        std::uint32_t header[7]{};
        if(end-cursor<sizeof(header)||!read(cursor,header,sizeof(header))||header[6]<sizeof(header)||header[6]%4||header[6]>end-cursor)return out;
        ++out.commands;
        if(header[0]==0x14||header[0]==0x70){
            ++out.batches;const unsigned count=header[5];out.declaredEntries+=count;
            if(count>(header[6]-28)/4){++out.invalidArrays;cursor+=header[6];continue;}
            for(unsigned n=0;n<count;++n){
                if(out.observedEntries==EntryLimit){out.entryLimit=true;break;}
                ++out.observedEntries;Graph g;
                bool known=word(cursor+28+n*4,g.entry)&&word(std::uintptr_t(g.entry)+4,g.a)&&word(g.a,g.vtA)&&
                    word(std::uintptr_t(g.a)+4,g.b)&&word(g.b,g.vtB)&&word(std::uintptr_t(g.b)+8,g.c)&&word(g.c,g.vtC);
                if(known)for(unsigned i=0;i<3;++i)known=word(std::uintptr_t(g.vtB)+4+i*4,g.material[i])&&known;
                if(known)for(unsigned i=0;i<4;++i)known=word(std::uintptr_t(g.vtC)+8+i*4,g.technique[i])&&known;
                if(!known){++out.unreadableGraphs;continue;}
                g.methodsInImage=std::all_of(g.material.begin(),g.material.end(),[&](auto at){return at>=image+0x1000&&at<image+0x710000;})&&
                    std::all_of(g.technique.begin(),g.technique.end(),[&](auto at){return at>=image+0x1000&&at<image+0x710000;});
                if(g.vtC==image+0x7982cc){unsigned char selection[2]{};g.selectionKnown=read(std::uintptr_t(g.c)+0x82,selection,2);g.layer=selection[0];g.pass=selection[1];}
                auto same=std::find_if(out.graph.begin(),out.graph.begin()+out.graphs,[&](const Graph& prior){return prior.vtA==g.vtA&&prior.vtB==g.vtB&&prior.vtC==g.vtC&&prior.material==g.material&&prior.technique==g.technique;});
                if(same!=out.graph.begin()+out.graphs){++same->references;continue;}
                if(out.graphs==GraphLimit){out.graphOverflow=true;continue;}
                g.references=1;out.graph[out.graphs++]=g;
            }
        }else if(header[0]==0x4f){++out.stateCommands;if(header[6]>=32)word(cursor+28,out.stateArgument);else ++out.invalidArrays;}
        cursor+=header[6];
    }
    out.complete=cursor==end&&!out.entryLimit&&!out.graphOverflow&&!out.invalidArrays&&!out.unreadableGraphs;
    out.stateKnown=word(image+0xaf4d2c,out.singleton)&&out.singleton&&word(std::uintptr_t(out.singleton)+0x20,out.state)&&
        word(std::uintptr_t(out.singleton)+0x1a90,out.variant)&&word(std::uintptr_t(out.singleton)+0x12f8,out.slotA)&&word(std::uintptr_t(out.singleton)+0x12fc,out.slotB);
    return out;
}
inline void Write(FILE* file,const Census& c,std::uintptr_t image){
    const auto boolean=[](bool value){return value?"true":"false";};
    std::fprintf(file,"{\"profileKnown\":%s,\"boundsValid\":%s,\"complete\":%s,\"commands\":%u,\"batches\":%u,\"declaredEntries\":%llu,\"observedEntries\":%u,\"invalidArrays\":%u,\"unreadableGraphs\":%u,\"entryLimit\":%s,\"graphOverflow\":%s,\"replayAttempted\":false,\"graphs\":[",
        boolean(c.profileKnown),boolean(c.boundsValid),boolean(c.complete),c.commands,c.batches,static_cast<unsigned long long>(c.declaredEntries),c.observedEntries,c.invalidArrays,c.unreadableGraphs,boolean(c.entryLimit),boolean(c.graphOverflow));
    const auto rva=[&](std::uint32_t at){return at>=image&&at-image<0x1000000?std::uint32_t(at-image):0;};
    for(unsigned i=0;i<c.graphs;++i){const auto& g=c.graph[i];if(i)std::fputc(',',file);
        std::fprintf(file,"{\"entry\":%u,\"objects\":[%u,%u,%u],\"vtableRvas\":[%u,%u,%u],\"materialRvas\":[%u,%u,%u],\"techniqueRvas\":[%u,%u,%u,%u],\"methodsInImage\":%s,\"references\":%u,\"selectionKnown\":%s,\"layer\":%u,\"pass\":%u}",
            g.entry,g.a,g.b,g.c,rva(g.vtA),rva(g.vtB),rva(g.vtC),rva(g.material[0]),rva(g.material[1]),rva(g.material[2]),
            rva(g.technique[0]),rva(g.technique[1]),rva(g.technique[2]),rva(g.technique[3]),boolean(g.methodsInImage),g.references,boolean(g.selectionKnown),g.layer,g.pass);
    }
    std::fprintf(file,"],\"stateCommands\":%u,\"stateArgument\":%u,\"singleton\":%u,\"stateKnown\":%s,\"state\":%u,\"variant\":%u,\"slots\":[%u,%u]}",c.stateCommands,c.stateArgument,c.singleton,boolean(c.stateKnown),c.state,c.variant,c.slotA,c.slotB);
}
}
