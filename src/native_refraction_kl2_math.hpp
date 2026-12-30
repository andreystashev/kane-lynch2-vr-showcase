#pragma once
#include <cstdint>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>
namespace NativeRefractionKL2Math {
// Exact executable-token fingerprint of the installed native glass shader.
// CTAB comments may differ. No game shader/texture is shipped in the mod.
inline bool Known(const void* bytes,std::size_t size){
    if(!bytes||size<8||size>4096||size%4)return false;
    const auto* raw=static_cast<const unsigned char*>(bytes);const auto word=[&](std::size_t i){std::uint32_t v;std::memcpy(&v,raw+i*4,4);return v;};
    if(word(0)!=0xFFFF0300)return false;
    std::uint64_t hash=14695981039346656037ULL;
    for(std::size_t at=1;at<size/4;){const auto token=word(at),op=token&65535u;
        const auto n=token==65535?1u:op==65534?1+((token>>16)&32767):1+((token>>24)&15);
        if(!n||n>size/4-at||(n==1&&token!=65535))return false;
        if(op!=65534)for(unsigned j=0;j<n*4;++j)hash=(hash^raw[at*4+j])*1099511628211ULL;
        at+=n;if(token==65535)return at==size/4&&hash==0xCF96130AE7FF80B7ULL;
    }return false;
}
inline bool Patch(const void* bytes,std::size_t size,std::vector<std::uint32_t>& output){
    if(!Known(bytes,size))return false;
    const std::uint32_t original[]={0x02000006,0x80010000,0x90FF0003,0x03000005,0x80030000,0x80000000,0x90E40003};
    const std::uint32_t replacement[]={
        0x0200001F,0x80000000,0x90031000, // native SM3 VPOS.xy declaration
        0x04000004,0x80030000,0x90E41000,0xA0E40008,0xA0EE0008}; // screen UV from this viewport
    std::vector<std::uint32_t> words(size/4);std::memcpy(words.data(),bytes,size);
    for(std::size_t at=1;at<words.size();){const auto t=words[at];if(t==65535)break;
        const auto n=(t&65535)==65534?1+((t>>16)&32767):1+((t>>24)&15);
        if(n>words.size()-at)return false;
        if(words.size()-at>=7&&!std::memcmp(words.data()+at,original,sizeof original)){
            words.erase(words.begin()+at,words.begin()+at+7);words.insert(words.begin()+at,std::begin(replacement),std::end(replacement));output=std::move(words);return true;
        }at+=n;
    }return false;
}
}
