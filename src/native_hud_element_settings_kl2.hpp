#pragma once
#include "native_hud_elements_kl2.hpp"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <string>
namespace NativeHudElementSettingsKL2 {
using namespace NativeHudElementsKL2;
inline SRWLOCK lock=SRWLOCK_INIT;
inline std::array<Option,unsigned(Item::Count)> options=[](){std::array<Option,unsigned(Item::Count)> a{};for(unsigned i=0;i<a.size();++i)a[i]=Default(Item(i));return a;}();
inline std::array<std::atomic<DWORD>,unsigned(Item::Count)> seen{};
inline std::array<std::wstring,unsigned(Item::Count)> texts{};
inline std::wstring path;inline FILETIME modified{};inline DWORD checked=0;inline std::atomic<bool> yHeld{false};
inline Option Get(Item item){if(item==Item::Count)return {Mode::Always,Placement::Screen,.5f,0};AcquireSRWLockShared(&lock);const auto result=options[unsigned(item)];ReleaseSRWLockShared(&lock);return result;}
inline bool Visible(Item item,bool held){return NativeHudElementsKL2::Visible(Get(item).mode,held);}
inline void Seen(Item item){if(item!=Item::Count)seen[unsigned(item)]=GetTickCount();}
inline void Text(Item item,const std::string& utf8){
    if(item==Item::Count||utf8.empty()||utf8.size()>1024)return;
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.data(),int(utf8.size()),nullptr,0);if(n<=0)return;
    std::wstring value(n,L' ');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.data(),int(utf8.size()),value.data(),n);
    for(auto& c:value)if(c==L'\r'||c==L'\n'||c==L'\t')c=L' ';
    AcquireSRWLockExclusive(&lock);texts[unsigned(item)]=std::move(value);ReleaseSRWLockExclusive(&lock);
}
inline bool Write(const std::wstring& name,const std::wstring& value){
    FILE* file=_wfopen((name+L".tmp").c_str(),L"wb");if(!file)return false;const unsigned short bom=0xFEFF;
    const bool okay=std::fwrite(&bom,2,1,file)==1&&std::fwrite(value.data(),sizeof(wchar_t),value.size(),file)==value.size();
    const bool closed=std::fclose(file)==0;return okay&&closed&&MoveFileExW((name+L".tmp").c_str(),name.c_str(),MOVEFILE_REPLACE_EXISTING);
}
inline std::wstring Defaults(){
    std::wstring result=L"; KL2 VR HUD elements. You can edit this file while playing.\r\n"
        L"; Mode=always, y (hold Y) or hidden. The game decides when each element exists.\r\n"
        L"; Placement=left/right/screen. World markers stay in the world. Captions and checkpoints stay on screen.\r\n"
        L"; WidthMm and AboveMm control the size and distance above your hand.\r\n"
        L"; Description, TextExample, Source and NativeClass are for reference. vr.ini takes priority.\r\n";
    for(unsigned i=0;i<Definitions.size();++i){const auto& d=Definitions[i];wchar_t vt[24];std::swprintf(vt,24,L"%08X",unsigned(d.vtable));
        result+=L"\r\n["+std::wstring(d.key)+L"]\r\nSource="+(d.custom?std::wstring(L"Mod"):std::wstring(L"Game"))+L"\r\nDescription="+d.description+L"\r\nTextExample="+d.example+
            L"\r\nNativeClass="+vt+L"\r\nMode="+Name(d.mode)+L"\r\nPlacement="+Name(d.placement)+L"\r\nWidthMm="+std::to_wstring(int(d.width*1000+.5f))+L"\r\nAboveMm="+std::to_wstring(int(d.above*1000))+L"\r\nAcrossMm="+std::to_wstring(int(Default(Item(i)).across*1000))+L"\r\n";
    }return result;
}
inline void Refresh(){
    if(path.empty())return;const auto now=GetTickCount();if(checked&&now-checked<900)return;checked=now;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data)){if(!Write(path,Defaults())||!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data))return;}
    static std::wstring catalogPath;
    if(catalogPath!=path){
        const auto catalog=Defaults();bool okay=true;
        for(unsigned i=0;i<Definitions.size();++i){const auto& d=Definitions[i];wchar_t value[16]{};
            if(!GetPrivateProfileSectionW(d.key,value,16,path.c_str())){
                const auto header=L"["+std::wstring(d.key)+L"]\r\n";const auto begin=catalog.find(header)+header.size();const auto end=catalog.find(L"\r\n[",begin);
                auto fields=catalog.substr(begin,end==catalog.npos?catalog.npos:end-begin);
                for(std::size_t at=0;(at=fields.find(L"\r\n",at))!=fields.npos;){fields.replace(at,2,1,L'\0');++at;}
                fields.push_back(L'\0');fields.push_back(L'\0');okay=WritePrivateProfileSectionW(d.key,fields.c_str(),path.c_str())&&okay;
            }
            GetPrivateProfileStringW(d.key,L"AcrossMm",L"__missing__",value,16,path.c_str());
            if(!std::wcscmp(value,L"__missing__"))okay=WritePrivateProfileStringW(d.key,L"AcrossMm",std::to_wstring(int(Default(Item(i)).across*1000)).c_str(),path.c_str())&&okay;
        }
        if(okay)catalogPath=path;GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data);
    }
    if(CompareFileTime(&data.ftLastWriteTime,&modified)!=0){auto next=options;
        for(unsigned i=0;i<next.size();++i){const auto& d=Definitions[i];auto& o=next[i];wchar_t value[40]{};
            GetPrivateProfileStringW(d.key,L"Mode",Name(d.mode),value,40,path.c_str());o.mode=ParseMode(value,d.mode);
            GetPrivateProfileStringW(d.key,L"Placement",Name(d.placement),value,40,path.c_str());o.placement=ParsePlacement(value,d.placement);
            if(d.placement==Placement::World)o.placement=Placement::World;
            else if(Item(i)==Item::Caption||Item(i)==Item::Checkpoint||d.custom)o.placement=d.placement;
            else if(o.placement==Placement::World)o.placement=d.placement;
            o.width=std::clamp(float(GetPrivateProfileIntW(d.key,L"WidthMm",int(d.width*1000+.5f),path.c_str()))/1000,.03f,.5f);
            o.above=std::clamp(float(int(GetPrivateProfileIntW(d.key,L"AboveMm",int(d.above*1000),path.c_str())))/1000,-.4f,.4f);
            o.across=std::clamp(float(int(GetPrivateProfileIntW(d.key,L"AcrossMm",int(Default(Item(i)).across*1000),path.c_str())))/1000,-.4f,.4f);
        }
        AcquireSRWLockExclusive(&lock);options=next;ReleaseSRWLockExclusive(&lock);modified=data.ftLastWriteTime;
    }
    std::wstring status=L"; Generated status: edit hud-elements.ini instead. LastText is native localized text, not an override.\r\n";
    AcquireSRWLockShared(&lock);
    for(unsigned i=0;i<Definitions.size();++i){const auto& d=Definitions[i];const auto& o=options[i];
        status+=L"\r\n["+std::wstring(d.key)+L"]\r\nSource="+(d.custom?std::wstring(L"Mod"):std::wstring(L"Game"))+L"\r\nMode="+Name(o.mode)+L"\r\nPlacement="+Name(o.placement)+
            L"\r\nStatus="+(o.mode==Mode::Hidden?std::wstring(L"hidden"):o.mode==Mode::Y&&!yHeld?std::wstring(L"hidden_until_Y"):std::wstring(L"enabled_when_game_emits"))+
            L"\r\nSeenThisSession="+(seen[i].load()?std::wstring(L"yes"):std::wstring(L"no"))+L"\r\nLastText="+texts[i]+L"\r\n";
    }ReleaseSRWLockShared(&lock);
    static std::wstring previous;if(status!=previous&&Write(path.substr(0,path.find_last_of(L"\\/")+1)+L"hud-observed.ini",status))previous=std::move(status);
}
inline void Initialize(const void* anchor){HMODULE module=nullptr;wchar_t value[MAX_PATH]{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(anchor),&module)||!GetModuleFileNameW(module,value,MAX_PATH))return;
    path=value;const auto slash=path.find_last_of(L"\\/");if(slash==std::wstring::npos){path.clear();return;}path.resize(slash+1);path+=L"hud-elements.ini";Refresh();
}
}
