#pragma once
#include "profile.hpp"
#include <array>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace Kl2CompatibilityScan {
inline constexpr std::uint32_t MaxImage=64u*1024*1024,MaxScanSection=16u*1024*1024;
inline constexpr unsigned Width=24,MaxCandidates=6;
enum class SectionKind {Text,ReadOnly};
struct Anchor {const char* id;std::uint32_t rva;SectionKind section;std::uint64_t rolling,digest;};
// Signatures from the supported Steam 3684 standard image. These are hashes
// of small windows at existing native profile sites, not reusable patch bytes.
inline constexpr Anchor Anchors[]={
    {"camera_copy",0x47E340,SectionKind::Text,0x608ee39d9e360951ull,0xfba9a0e52b8313bcull},
    {"cutscene_camera",0x390370,SectionKind::Text,0xe269f5a50fcf6a03ull,0xf3620bd7f9fd1f0aull},
    {"stereo_view_binder",0x3C1DEB,SectionKind::Text,0xd1fc4f8386138957ull,0x836ee08db3c7d40aull},
    {"stereo_view_builder",0x3C1610,SectionKind::Text,0xd9cd3c44e2982585ull,0xd87439cdc802b05aull},
    {"renderer_state",0x44EB50,SectionKind::Text,0xca9d3373ed51c527ull,0x2aa06c7b94efec08ull},
    {"fullscreen_effect",0x486C10,SectionKind::Text,0xd2ca0066b76179bbull,0xf8703f6dbc93dfb4ull},
    {"hud_sprite_emitter",0x442D00,SectionKind::Text,0x7b897a7165c80439ull,0x3a236f80e6b7ed54ull},
    {"caption_display",0x259FF0,SectionKind::Text,0xd6983ef4a1e2f9dbull,0xb7e05eb524283b8cull},
    {"caption_position",0x25A0A7,SectionKind::Text,0x41c49a0085f04e97ull,0xfae80567ffea8264ull},
    {"font_draw",0x1A6D40,SectionKind::Text,0x2f55e93ea2243637ull,0xbb76ee42e846ea46ull},
    {"cover_stance",0x1D4D00,SectionKind::Text,0x90aac6abfb99281bull,0xa40ecc9db4bf4cbaull},
    {"wounded_action",0x150E3C,SectionKind::Text,0x04bd3acf5fdbad1dull,0xd11a6e9d1b9731faull},
    {"aim_collision",0x0228A0,SectionKind::Text,0x9e773ed28a137a58ull,0x36611c2ce51cc8cdull},
    {"reload_start",0x1455F0,SectionKind::Text,0xfb18975c25007d8eull,0x00fdbc6ec992f0ffull},
    {"reload_update",0x135010,SectionKind::Text,0x567af514df17787aull,0xbe593b07b245ac73ull},
    {"throwable_release",0x161A10,SectionKind::Text,0xaeab70b5e734b937ull,0xdf8a1b1ede8602b6ull},
    {"throwable_physics",0x5FE8D0,SectionKind::Text,0x6f383157bf3597b1ull,0x13809ce7d8e84816ull},
    {"camera_vtable",0x79BEB4,SectionKind::ReadOnly,0x1e81942eb39ef436ull,0xec92b0f43fa778dfull},
    {"view_vtable_slot",0x79755C,SectionKind::ReadOnly,0x765c7e32d37c0a2bull,0x573bfde0148d3c08ull},
    {"caption_vtable",0x7BE800,SectionKind::ReadOnly,0x2b4c6d09cf927cc6ull,0xa909e5e90d0b2659ull},
    {"reload_vtable_slot",0x7B553C,SectionKind::ReadOnly,0xc02e3af062ae9798ull,0xf4bdcffa222cfa85ull},
    {"player_vtable",0x7B45F4,SectionKind::ReadOnly,0x51bdcbf3b6b07ecaull,0x852f538b2ecd8b3dull},
    {"projectile_vtable",0x7A925C,SectionKind::ReadOnly,0x9dd721599adc925cull,0xaa8d6c46dc5ee691ull}
};

struct Section {std::uint32_t rva=0,raw=0,bytes=0;};
struct Image {std::uint32_t timestamp=0,entry=0,size=0,preferredBase=0;Section text,readOnly;};
template<class Read> bool Parse(Read read,std::uint64_t limit,bool mapped,Image& result) {
    result={};
    const auto bounded=[&](std::uint64_t at,void* value,DWORD size){
        return at<=limit&&size<=limit-at&&read(at,value,size);
    };
    IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS32 nt{};
    if(!bounded(0,&dos,sizeof(dos))||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<int(sizeof(dos))||
       dos.e_lfanew>65536||!bounded(dos.e_lfanew,&nt,sizeof(nt))||nt.Signature!=IMAGE_NT_SIGNATURE||
       nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_I386||nt.FileHeader.SizeOfOptionalHeader!=sizeof(nt.OptionalHeader)||
       nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR32_MAGIC||nt.OptionalHeader.SizeOfImage>MaxImage||
       !nt.OptionalHeader.SizeOfImage||(mapped&&nt.OptionalHeader.SizeOfImage>limit))return false;
    IMAGE_SECTION_HEADER sections[16]{};
    if(!nt.FileHeader.NumberOfSections||nt.FileHeader.NumberOfSections>16||
       !bounded(std::uint64_t(dos.e_lfanew)+sizeof(nt),sections,nt.FileHeader.NumberOfSections*sizeof(sections[0])))return false;
    Image parsed{};parsed.timestamp=nt.FileHeader.TimeDateStamp;parsed.entry=nt.OptionalHeader.AddressOfEntryPoint;
    parsed.size=nt.OptionalHeader.SizeOfImage;parsed.preferredBase=nt.OptionalHeader.ImageBase;
    for(unsigned i=0;i<nt.FileHeader.NumberOfSections;++i){
        const auto& s=sections[i];
        Section* target=nullptr;
        if(!std::memcmp(s.Name,".text\0\0",8)&&(s.Characteristics&IMAGE_SCN_MEM_EXECUTE))target=&parsed.text;
        if(!std::memcmp(s.Name,".rdata\0",8)&&!(s.Characteristics&(IMAGE_SCN_MEM_WRITE|IMAGE_SCN_MEM_EXECUTE)))target=&parsed.readOnly;
        if(!target)continue;
        const auto bytes=mapped?s.Misc.VirtualSize:s.SizeOfRawData;
        if(target->bytes||bytes<Width||bytes>MaxScanSection||s.VirtualAddress<nt.OptionalHeader.SizeOfHeaders||
           s.VirtualAddress>parsed.size||bytes>parsed.size-s.VirtualAddress||
           (!mapped&&(s.PointerToRawData>limit||bytes>limit-s.PointerToRawData)))return false;
        *target={s.VirtualAddress,s.PointerToRawData,bytes};
    }
    if(!parsed.text.bytes)return false;
    result=parsed;return true;
}

inline std::uint64_t Rolling(const unsigned char* bytes) {
    std::uint64_t value=0;
    for(unsigned i=0;i<Width;++i)value=value*257+bytes[i]+1;
    return value;
}
inline std::uint64_t Digest(const unsigned char* bytes) {
    std::uint64_t value=14695981039346656037ull;
    for(unsigned i=0;i<Width;++i)value=(value^bytes[i])*1099511628211ull;
    return value;
}
constexpr std::uint64_t RollingPower() {
    std::uint64_t value=1;for(unsigned i=1;i<Width;++i)value*=257;return value;
}
struct Match {
    bool readable=false,inPlace=false;
    unsigned count=0;
    std::array<std::uint32_t,MaxCandidates> rvas{};
};
using Matches=std::array<Match,std::size(Anchors)>;
inline void ScanSection(const Section& section,SectionKind kind,const std::vector<unsigned char>& bytes,Matches& results){
    if(bytes.size()<Width||bytes.size()!=section.bytes)return;
    std::unordered_multimap<std::uint64_t,unsigned> lookup;
    for(unsigned i=0;i<std::size(Anchors);++i){
        const auto& anchor=Anchors[i];if(anchor.section!=kind)continue;
        auto& row=results[i];row.readable=true;
        if(anchor.rva>=section.rva&&anchor.rva-section.rva<=bytes.size()-Width){
            const auto* actual=bytes.data()+anchor.rva-section.rva;
            row.inPlace=Rolling(actual)==anchor.rolling&&Digest(actual)==anchor.digest;
        }
        if(!row.inPlace)lookup.emplace(anchor.rolling,i);
    }
    if(lookup.empty())return;
    const auto last=bytes.size()-Width;
    auto rolling=Rolling(bytes.data());
    for(std::size_t at=0;;++at){
        const auto equal=lookup.equal_range(rolling);
        for(auto entry=equal.first;entry!=equal.second;++entry){
            auto& row=results[entry->second];
            if(row.count<=MaxCandidates&&Digest(bytes.data()+at)==Anchors[entry->second].digest){
                if(row.count<MaxCandidates)row.rvas[row.count]=section.rva+static_cast<std::uint32_t>(at);
                ++row.count;
            }
        }
        if(at==last)break;
        rolling=(rolling-(std::uint64_t(bytes[at])+1)*RollingPower())*257+bytes[at+Width]+1;
    }
}
template<class Read> Matches Scan(const Image& image,Read read,bool mapped){
    Matches result{};
    const auto scan=[&](const Section& section,SectionKind kind){
        if(!section.bytes)return;
        std::vector<unsigned char> bytes(section.bytes);
        if(read(mapped?section.rva:section.raw,bytes.data(),section.bytes))ScanSection(section,kind,bytes,result);
    };
    scan(image.text,SectionKind::Text);scan(image.readOnly,SectionKind::ReadOnly);
    return result;
}
inline const char* Status(const Match& row){
    if(!row.readable)return "unreadable";
    if(row.inPlace)return "matches";
    if(!row.count)return "missing";
    return row.count==1?"relocated_candidate":"ambiguous";
}
inline std::string Snapshot(const char* event,const Image& image,const Matches& results){
    std::ostringstream out;
    out<<"{\"event\":\""<<event<<"\",\"peTimestamp\":"<<image.timestamp<<",\"imageSize\":"<<image.size
       <<",\"entryRva\":"<<image.entry<<",\"textRva\":"<<image.text.rva<<",\"textBytes\":"<<image.text.bytes
       <<",\"readOnlyRva\":"<<image.readOnly.rva<<",\"readOnlyBytes\":"<<image.readOnly.bytes<<",\"anchors\":[";
    for(unsigned i=0;i<results.size();++i){
        const auto& anchor=Anchors[i];const auto& row=results[i];
        if(i)out<<',';
        out<<"{\"id\":\""<<anchor.id<<"\",\"expectedRva\":"<<anchor.rva<<",\"status\":\""<<Status(row)
           <<"\",\"candidateListCapped\":"<<(row.count>MaxCandidates?"true":"false")<<",\"candidateRvas\":[";
        for(unsigned n=0;n<row.count&&n<MaxCandidates;++n){if(n)out<<',';out<<row.rvas[n];}
        out<<"]}";
    }
    out<<"]}";return out.str();
}
}
