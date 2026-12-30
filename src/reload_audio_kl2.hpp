#pragma once
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include "reload_game_audio_kl2.hpp"

// Installed KL2 action cues, with a mechanical fallback if extraction is absent.
// File I/O and buffer creation happen once on the worker, never during a draw
// or ammunition transaction. Play only starts an already prepared voice.
namespace ReloadAudioKL2 {
enum class Effect : unsigned {Release,Take,Insert,Back,Forward,Impact,Empty,Recover,Shoulder,Draw,Stow,FistHit,GunHit,Landing,Count};
enum class LongVoice : unsigned {Release,Insert,SMGBack,RifleBack,SniperBack,SMGEmpty,RifleEmpty,Count};
enum class Profile : unsigned {Pistol,SMG,Rifle,Sniper};
inline Profile ForCategory(unsigned category){
    switch(category){case 2:return Profile::SMG;case 3:case 4:case 6:case 16:case 17:return Profile::Rifle;case 15:return Profile::Sniper;default:return Profile::Pistol;}
}
constexpr const wchar_t* LongNames[]={L"longgun_release.wav",L"longgun_insert.wav",L"smg_back.wav",L"rifle_back.wav",L"sniper_back.wav",L"smg_empty.wav",L"rifle_empty.wav"};
constexpr unsigned Rate=22050,Count=Rate*12/100;
inline IDirectSound* device=nullptr;inline IDirectSoundBuffer* voices[unsigned(Effect::Count)]{};
inline IDirectSoundBuffer* longVoices[unsigned(LongVoice::Count)]{};
// Supplemental voices keep a rapid second strike from cutting off the first.
inline IDirectSoundBuffer* extraHits[2][3]{};
inline unsigned nativeVoices=0;
inline std::wstring Folder(){
    HMODULE module=nullptr;wchar_t path[MAX_PATH]{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&voices),&module)||!GetModuleFileNameW(module,path,MAX_PATH))return {};
    std::wstring folder(path);const auto end=folder.find_last_of(L"/\\");return end==std::wstring::npos?L"":folder.substr(0,end+1)+L"reload-audio\\";
}
inline bool Load(const std::wstring& path,std::vector<std::int16_t>& output){
    const HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    const DWORD size=GetFileSize(file,nullptr);std::vector<unsigned char> bytes;DWORD got=0;
    if(size>=44&&size<=Rate*2*5)bytes.resize(size);
    const bool read=!bytes.empty()&&ReadFile(file,bytes.data(),size,&got,nullptr)&&got==size;CloseHandle(file);
    if(!read||std::memcmp(bytes.data(),"RIFF",4)||std::memcmp(bytes.data()+8,"WAVE",4))return false;
    const auto u16=[&](unsigned at){std::uint16_t v=0;std::memcpy(&v,bytes.data()+at,2);return v;};
    const auto u32=[&](unsigned at){std::uint32_t v=0;std::memcpy(&v,bytes.data()+at,4);return v;};
    if(u32(4)!=size-8)return false;bool format=false;unsigned data=0,length=0;
    for(unsigned at=12;at+8<=size;){const auto n=u32(at+4);if(n>size-at-8)return false;
        if(!std::memcmp(bytes.data()+at,"fmt ",4)){if(n<16)return false;
            format=u16(at+8)==1&&u16(at+10)==1&&u32(at+12)==Rate&&u32(at+16)==Rate*2&&u16(at+20)==2&&u16(at+22)==16;
        }else if(!std::memcmp(bytes.data()+at,"data",4)){data=at+8;length=n;}
        at+=8+n+(n&1);
    }
    if(!format||!data||length<2||(length&1))return false;
    output.resize(length/2);std::memcpy(output.data(),bytes.data()+data,length);return true;
}
inline void Generate(std::int16_t* samples,Effect effect){
    std::uint32_t noise=0x4AB5u+unsigned(effect)*7919;float low=0,prior=0;
    for(unsigned i=0;i<Count;++i){const float t=float(i)/Rate;noise=noise*1664525u+1013904223u;
        const float n=float((noise>>16)&65535)/32767.5f-1;low+=.13f*(n-low);const float dry=n-low,body=low-prior;prior=low;float value=0;
        if(effect==Effect::Landing){
            // Initial floor contact followed by a quiet mechanical rattle.
            const float tap=t>.023f?std::exp(-(t-.023f)*155.f):0.f;
            const float click=t>.039f?std::exp(-(t-.039f)*215.f):0.f;
            value=(low*.94f+dry*.16f)*std::exp(-t*90.f)+
                (.12f*std::sin(6.283185f*244.f*t)+body*.58f)*std::exp(-t*68.f)+
                (tap+.43f*click)*(.11f*dry+.25f*low+.055f*std::sin(6.283185f*1270.f*t));
        }else if(effect==Effect::FistHit||effect==Effect::GunHit){
            // No tonal ringing, delayed bounce or pitched sweep in the fallback.
            const bool armed=effect==Effect::GunHit;
            const float onset=1.f-std::exp(-t*1900.f);
            const float slap=dry*(armed?.38f:.18f)*std::exp(-t*148.f);
            const float weight=std::sin(6.283185f*83.f*t)*std::exp(-t*64.f);
            value=onset*(.49f*weight+low*1.48f*std::exp(-t*39.f)+slap);
        }else if(effect==Effect::Shoulder){
            // A brief cloth brush. The slow attack keeps a boundary crossing soft.
            value=(.65f*low+.08f*dry)*(1-std::exp(-t*210))*std::exp(-t*50);
        }else if(effect==Effect::Draw||effect==Effect::Stow){
            const bool draw=effect==Effect::Draw;
            const float start=draw?.006f:.038f;
            const float latch=t>start?std::exp(-(t-start)*(draw?195.f:105.f)):0;
            const float slide=(1-std::exp(-t*220))*std::exp(-t*(draw?28.f:48.f));
            value=(low*.91f+dry*.10f)*slide+(low*(draw?.82f:1.82f)+dry*(draw?.34f:.09f))*latch;
        }else if(effect==Effect::Back||effect==Effect::Forward){const bool forward=effect==Effect::Forward;
            const float drag=std::exp(-t*(forward?65.f:28.f)),stop=t>(forward?.016f:.055f)?std::exp(-(t-(forward?.016f:.055f))*230):0;
            value=dry*(drag*.14f*(std::sin(t*1193.8f)>0?.75f:.35f)+stop*.55f)+body*(drag*1.6f+stop*2.5f);
        }else if(effect==Effect::Release||effect==Effect::Take||effect==Effect::Empty)value=(dry*.48f+body*2)*std::exp(-t*170);
        else {const float bounce=t>.028f?std::exp(-(t-.028f)*130):0;
            value=(low*2.8f+dry*.24f)*(std::exp(-t*75)+bounce*.4f);}
        samples[i]=std::int16_t(std::clamp(value,-1.f,1.f)*26000);
    }
}
inline bool Initialize(const std::wstring& folder=Folder(),const std::wstring& game=ReloadGameAudioKL2::GameFolder()){
    if(device)return true;IDirectSound* next=nullptr;if(FAILED(DirectSoundCreate(nullptr,&next,nullptr)))return false;
    if(FAILED(next->SetCooperativeLevel(GetDesktopWindow(),DSSCL_NORMAL))){next->Release();return false;}
    constexpr const wchar_t* names[]={L"release.wav",L"take.wav",L"insert.wav",L"back.wav",L"forward.wav",L"impact.wav",L"empty.wav",L"recover.wav",nullptr,nullptr,nullptr,L"fist_hit0.wav",L"gun_hit0.wav",nullptr};
    static_assert(std::size(names)==unsigned(Effect::Count));
    ReloadGameAudioKL2::Installed installed(game);
    const auto prepare=[&](const wchar_t* name,Effect fallback,IDirectSoundBuffer*& output){std::vector<std::int16_t> samples;unsigned rate=Rate;
        const bool native=name&&((!folder.empty()&&Load(folder+name,samples))||installed.Load(name,samples,rate));
        if(!native){samples.resize(Count);Generate(samples.data(),fallback);}
        WAVEFORMATEX f{};f.wFormatTag=WAVE_FORMAT_PCM;f.nChannels=1;f.nSamplesPerSec=rate;f.wBitsPerSample=16;f.nBlockAlign=2;f.nAvgBytesPerSec=rate*2;
        DSBUFFERDESC d{};d.dwSize=sizeof(d);d.dwBufferBytes=DWORD(samples.size()*2);d.dwFlags=DSBCAPS_CTRLVOLUME|DSBCAPS_GLOBALFOCUS;d.lpwfxFormat=&f;
        IDirectSoundBuffer* voice=nullptr;if(FAILED(next->CreateSoundBuffer(&d,&voice,nullptr)))return;
        void* a=nullptr;void* b=nullptr;DWORD na=0,nb=0;
        if(SUCCEEDED(voice->Lock(0,d.dwBufferBytes,&a,&na,&b,&nb,0))){std::memcpy(a,samples.data(),na);if(nb)std::memcpy(b,reinterpret_cast<const char*>(samples.data())+na,nb);
            voice->Unlock(a,na,b,nb);voice->SetVolume(fallback==Effect::Landing?-1230:(fallback==Effect::FistHit||fallback==Effect::GunHit)?-430:fallback==Effect::Shoulder?-1550:!name?-1150:-700);output=voice;if(native)++nativeVoices;}else voice->Release();
    };
    for(unsigned i=0;i<unsigned(Effect::Count);++i)prepare(names[i],Effect(i),voices[i]);
    constexpr Effect fallbacks[]={Effect::Release,Effect::Insert,Effect::Back,Effect::Back,Effect::Back,Effect::Empty,Effect::Empty};
    for(unsigned i=0;i<unsigned(LongVoice::Count);++i)prepare(LongNames[i],fallbacks[i],longVoices[i]);
    constexpr const wchar_t* hits[2][3]={{L"fist_hit1.wav",L"fist_hit2.wav",L"fist_hit3.wav"},
                                         {L"gun_hit1.wav",L"gun_hit2.wav",L"gun_hit3.wav"}};
    for(unsigned kind=0;kind<2;++kind)
        for(unsigned i=0;i<3;++i)prepare(hits[kind][i],kind?Effect::GunHit:Effect::FistHit,extraHits[kind][i]);
    device=next;return true;
}
inline IDirectSoundBuffer* Voice(Effect effect,unsigned category=0){
    if(unsigned(effect)>=unsigned(Effect::Count))return nullptr;
    const auto profile=ForCategory(category);
    if(profile!=Profile::Pistol){
        switch(effect){
            case Effect::Release:return longVoices[unsigned(LongVoice::Release)];
            case Effect::Insert:return longVoices[unsigned(LongVoice::Insert)];
            case Effect::Back:return longVoices[unsigned(profile==Profile::SMG?LongVoice::SMGBack:profile==Profile::Sniper?LongVoice::SniperBack:LongVoice::RifleBack)];
            case Effect::Empty:return longVoices[unsigned(profile==Profile::SMG?LongVoice::SMGEmpty:LongVoice::RifleEmpty)];
            // Long-gun cocking cues already contain the complete authored
            // action. Do not overlay a second pistol cue on the forward half.
            case Effect::Forward:return nullptr;
            default:break;
        }
    }
    return voices[unsigned(effect)];
}
inline bool Play(Effect effect,unsigned category=0){auto* voice=Voice(effect,category);if(effect==Effect::FistHit||effect==Effect::GunHit){
        static unsigned cursor[2]{};
        const unsigned kind=effect==Effect::GunHit;
        const auto index=cursor[kind]++%4u;
        if(index&&extraHits[kind][index-1])voice=extraHits[kind][index-1];
    }
    if(!voice)return false;
    voice->Stop();voice->SetCurrentPosition(0);return SUCCEEDED(voice->Play(0,0,0));}
}
