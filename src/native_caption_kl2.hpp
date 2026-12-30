#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

// Native dialogue captions only. A scoped producer snapshot authorizes local
// position arguments; no native layout, pointer, text or timing is written.
namespace NativeCaptionKL2 {
constexpr std::uint32_t ParentVtableRva=0x7be800,InfoVtableRva=0x784094;
constexpr std::uint32_t InfoOffset=0x1088,LayoutOffset=0x14;
constexpr std::uint32_t OriginRva=0x25a0a7;
inline constexpr unsigned char OriginCopy[]={0xd9,0x44,0x24,0x54,0xd9,0x5c,0x24,0x28,
    0xd9,0x44,0x24,0x58,0xd9,0x5c,0x24,0x2c,0xd9,0x54,0x24,0x30};
constexpr std::uint32_t FontDrawSlot=0x1e8,FontDrawRva=0x1a6d40,FontExtendedDrawRva=0x115bd0;
constexpr std::array<std::uint32_t,3> FontVtableRvas{{0x7ac7b4,0x7adc44,0x7ade9c}};
constexpr std::array<std::uint32_t,3> CharacterVtableRvas{{0x7ab45c,0x7ac554,0x7ad6bc}};
constexpr float RightFraction=.16f,CutsceneLiftFraction=-.15f;
struct Context {
    bool active=false,originShifted=false;
    std::uintptr_t image=0,display=0,info=0,layout=0;
    float width=0,delta=0,lift=0;
    // Four foreground lines, four corresponding shadows, speaker and shadow.
    std::array<std::uint32_t,10> fonts{};
};
inline thread_local Context current{};
class Scope {
    Context previous_;
public:
    explicit Scope(const Context& next):previous_(current){current=next;}
    ~Scope(){current=previous_;}
    Scope(const Scope&)=delete;Scope& operator=(const Scope&)=delete;
};
inline bool Address(std::uintptr_t at,std::size_t bytes){return at>=0x10000&&bytes&&bytes<=UINT32_MAX&&at<=UINT32_MAX-bytes;}
template<class Read> bool Bytes(Read& read,std::uintptr_t at,void* output,std::size_t count){return Address(at,count)&&read(at,output,count);}
template<class Read> bool Word(Read& read,std::uintptr_t at,std::uint32_t& output){return Bytes(read,at,&output,sizeof(output));}
inline bool FontVtable(std::uintptr_t image,std::uintptr_t vtable){
    for(const auto rva:FontVtableRvas)if(vtable==image+rva)return true;
    for(const auto rva:CharacterVtableRvas)if(vtable==image+rva)return true;
    return false;
}
template<class Read,std::size_t N> bool Signature(Read& read,std::uintptr_t at,const unsigned char (&expected)[N]){
    static_assert(N<=64,"caption profile signatures are bounded");unsigned char actual[N]{};
    return Bytes(read,at,actual,N)&&!std::memcmp(actual,expected,N);
}
struct InspectedBody {std::uint32_t rva,size;std::uint64_t fingerprint;};
inline constexpr std::array<InspectedBody,3> InspectedBodies{{
    {0x4f7420,948,0xf958e993686b4f63ull}, // Vec3 consumed synchronously, never retained.
    {0x259ff0,1167,0x466e63afdabc736dull}, // Caption-only X use, native line/speaker roles.
    {0x09ba20,68,0xdbf6e82a1138319full}   // Native expiry; no layout pointer access.
}};
template<class Read> bool WholeBodies(Read& read,std::uintptr_t image){
    unsigned char bytes[256];
    for(const auto& body:InspectedBodies){
        std::uint64_t hash=14695981039346656037ull;
        for(std::uint32_t offset=0;offset<body.size;){
            const auto count=body.size-offset<sizeof(bytes)?body.size-offset:sizeof(bytes);
            if(!Bytes(read,image+body.rva+offset,bytes,count))return false;
            for(std::size_t i=0;i<count;++i){hash^=bytes[i];hash*=1099511628211ull;}offset+=static_cast<std::uint32_t>(count);
        }
        if(hash!=body.fingerprint)return false;
    }
    return true;
}
// Call once before publishing the three data slots, under the ordinary game
// identity gate. Require the verified caption routine and font ABI.
template<class Read> bool Profile(Read read,std::uintptr_t image){
    if(!Address(image,0x1000000))return false;
    for(const auto& tables:{FontVtableRvas,CharacterVtableRvas})
        for(const auto rva:tables){std::uint32_t draw=0,extended=0;
            if(!Word(read,image+rva+FontDrawSlot,draw)||draw!=image+FontDrawRva||
               !Word(read,image+rva+FontDrawSlot+4,extended)||extended!=image+FontExtendedDrawRva)return false;
        }
    const unsigned char wrapper[]={0x0f,0xb6,0x91,0x87,0,0,0,0x8b,1,0x8b,0x80,0xec,1,0,0,0x52,0x8b,0x54,0x24,0x14,0x52,0x8b,0x54,0x24,0x14,0x52,0x8b,0x54,0x24,0x14,0x52,0x8b,0x54,0x24,0x14,0x52,0xff,0xd0,0xc2,0x10,0};
    const unsigned char extended[]={0xe9,0x4b,0x18,0x3e,0};
    const unsigned char line[]={0x8b,0x4b,0x24,0x8b,1,0x8b,0x80,0xe8,1,0,0,0x8d,0x54,0x24,0x14,0x52,0x8d,0x54,0x24,0x7c,0x52,0x8b,0x94,0x24,0xac,0,0,0,0x52,0x57,0xff,0xd0};
    const unsigned char shadow[]={0x8b,0x1b,0x8b,3,0x8d,0x4c,0x24,0x48,0x51,0x8b,0x8c,0x24,0xa8,0,0,0,0x8d,0x54,0x24,0x7c,0x52,0x8b,0x90,0xe8,1,0,0,0x51,0x57,0x8b,0xcb,0xff,0xd2};
    const unsigned char speaker[]={0x8b,0x4e,0x74,0x8b,0x9c,0x24,0xa4,0,0,0,0x8b,1,0x8b,0x80,0xe8,1,0,0,0x8d,0x54,0x24,0x14,0x52,0x8d,0x54,0x24,0x7c,0x52,0x53,0x57,0xff,0xd0};
    const unsigned char speakerShadow[]={0x8b,0x76,0x78,0x8b,6,0x8b,0x80,0xe8,1,0,0,0x8d,0x4c,0x24,0x14,0x51,0x8d,0x54,0x24,0x7c,0x52,0x53,0x57,0x8b,0xce,0xff,0xd0};
    const unsigned char baseLayout[]={0x8b,0x44,0x24,0x14,0x89,0x41,0xc,0xc2,0x14,0};
    const unsigned char infoLayout[]={0x8b,0x44,0x24,0x10,0x53,0x55,0x56,0x8b,0xf1,0x8b,0x4c,0x24,0x10,0x57,0x51,0x89,0x46,0x14};
    const unsigned char nativeX[]={0x8b,0x46,0x14,0xd8,0x48,0x24,0xd9,0xc1,0xdc,0x0d,0x40,0x73,0xb1,0,0xde,0xc1,0xd9,0x5c,0x24,0x54};
    const unsigned char positionArg[]={0x8b,0xbc,0x24,0xec,0,0,0,0x8d,0x46,0x3c,0x57,0x50,0xe8,0xa6,0xb5,0xe4,0xff,0x83,0xc4,8,0x84,0xc0,0x75,7};
    const unsigned char positionCopy[]={0xd9,0x47,4,0x8d,0x4c,0x24,0x2c,0xd9,0x5c,0x24,0x14,0xd9,0x47,8,0xd9,0x5c,0x24,0x1c,0xd9,7,0xd9,0x5e,0x3c,0xd9,0x44,0x24,0x14,0xd9,0x5e,0x40,0xd9,0x44,0x24,0x1c,0xd9,0x5e,0x44};
    const unsigned char scalarX[]={0xd9,7,0xdd,5,0x90,0x57,0xb3,0,0x8b,0x84,0x24,0xe0,0,0,0,0xdc,0xe9,0x50,0x8b,0x84,0x24,0xe8,0,0,0,0xd9,0xc9,0x8d,0x5e,0x48,0xd9,0x5c,0x24,0x24};
    const unsigned char scalarYZ[]={0x53,0x8d,0x6e,0x6c,0xd8,0x6f,4,0x8d,0x4c,0x24,0x28,0x8d,0x54,0x24,0x34,0xd9,0x5c,0x24,0x2c,0xd9,0x47,8,0x8d,0x7e,0x78,0x57,0xd9,0x5c,0x24,0x34,0x55,0x51,0x52,0x50,0x8b,0xce,0xe8,0x86,0xe9,0xe2,0xff};
    const unsigned char compare[]={0x8b,0x4c,0x24,4,0xd9,1,0x8b,0x54,0x24,8,0xd9,2,0xda,0xe9,0xdf,0xe0,0xf6,0xc4,0x44,0x7a,0x24,0xd9,0x41,4,0xd9,0x42,4,0xda,0xe9,0xdf,0xe0,0xf6,0xc4,0x44,0x7a,0x15,0xd9,0x41,8,0xd9,0x42,8,0xda,0xe9,0xdf,0xe0,0xf6,0xc4,0x44,0x7a,6,0xb8,1,0,0,0,0xc3,0x33,0xc0,0xc3};
    return Signature(read,image+FontDrawRva,wrapper)&&Signature(read,image+FontExtendedDrawRva,extended)&&
        Signature(read,image+0x25a16e,line)&&Signature(read,image+0x25a1cd,shadow)&&
        Signature(read,image+0x25a409,speaker)&&Signature(read,image+0x25a457,speakerShadow)&&
        Signature(read,image+0xc5c80,baseLayout)&&Signature(read,image+0x1d7150,infoLayout)&&
        Signature(read,image+0x25a06d,nativeX)&&Signature(read,image+0x4f7459,positionArg)&&
        Signature(read,image+0x4f75aa,positionCopy)&&Signature(read,image+0x4f75df,scalarX)&&
        Signature(read,image+0x4f7601,scalarYZ)&&Signature(read,image+0x342a10,compare)&&WholeBodies(read,image);
}
template<class Read> Context Capture(Read read,std::uintptr_t image,std::uintptr_t display,bool scene,bool cutscene=false){
    Context context;
    if(!scene||!Address(image,0x1000000)||!Address(display,InfoOffset+0x7c))return context;
    const auto info=display+InfoOffset;
    std::uint32_t parentVtable=0,infoVtable=0,backpointer=0,infoLayout=0,afterLayout=0;
    unsigned char active=0;float width=0;
    if(!Word(read,display,parentVtable)||parentVtable!=image+ParentVtableRva||
       !Word(read,info,infoVtable)||infoVtable!=image+InfoVtableRva||
       !Word(read,display+0x1064,backpointer)||backpointer!=info||
       !Word(read,info+LayoutOffset,infoLayout)||!Address(infoLayout,0x2c)||
       !Bytes(read,info+0x19,&active,1)||!active||
       !Bytes(read,std::uintptr_t(infoLayout)+0x24,&width,sizeof(width))||
       !std::isfinite(width)||width<=0.f||width>65536.f)return context;
    float height=0;
    if(cutscene&&Bytes(read,std::uintptr_t(infoLayout)+0x28,&height,sizeof height)&&
       std::isfinite(height)&&height>0.f&&height<=65536.f)context.lift=height*CutsceneLiftFraction;
    // Native records are20 bytes each; reading one bounded span avoids a
    // separate system call for each glyph/shadow member.
    std::uint32_t members[22]{};
    if(!Bytes(read,info+0x24,members,sizeof(members))||
       !Word(read,info+LayoutOffset,afterLayout)||afterLayout!=infoLayout)return context;
    context.active=true;context.image=image;context.display=display;context.info=info;context.layout=infoLayout;
    context.width=width;context.delta=width*RightFraction;
    for(unsigned i=0;i<4;++i){context.fonts[i]=members[i*5];context.fonts[4+i]=members[i*5+1];}
    context.fonts[8]=members[20];context.fonts[9]=members[21];
    return context;
}
inline bool Member(const Context& context,std::uintptr_t font,std::uintptr_t returnAddress){
    if(returnAddress<context.image)return false;
    switch(returnAddress-context.image){
    case 0x25a18e:for(unsigned i=0;i<4;++i)if(font&&font==context.fonts[i])return true;return false;
    case 0x25a1ee:for(unsigned i=4;i<8;++i)if(font&&font==context.fonts[i])return true;return false;
    case 0x25a429:return font&&font==context.fonts[8];
    case 0x25a472:return font&&font==context.fonts[9];
    default:return false;
    }
}
inline bool Offset(const Context& context,const float input[3],float output[3]){
    if(!context.active||context.originShifted||!input||!output||
       !std::isfinite(context.width)||context.width<=0.f||context.width>65536.f||
       !std::isfinite(context.delta)||context.delta!=context.width*RightFraction||
       !std::isfinite(input[0])||!std::isfinite(input[1])||!std::isfinite(input[2]))return false;
    const float x=input[0]+context.delta,y=input[1]+context.lift;
    if(!std::isfinite(x)||!std::isfinite(y))return false;
    // The native caption baseline is in top-origin canvas coordinates.
    // Move the full block up without changing spacing or shadow offsets.
    const float value[3]={x,y,input[2]};std::memcpy(output,value,sizeof(value));return true;
}
inline bool Position(const Context& context,std::uintptr_t font,std::uintptr_t vtable,std::uintptr_t returnAddress,
                     const float input[3],float output[3]){
    return FontVtable(context.image,vtable)&&Member(context,font,returnAddress)&&Offset(context,input,output);
}
inline bool ShiftOrigin(Context& context,std::uintptr_t info,float (&origin)[3]){
    if(info!=context.info||!Offset(context,origin,origin))return false;
    context.originShifted=true;
    return true;
}
}
