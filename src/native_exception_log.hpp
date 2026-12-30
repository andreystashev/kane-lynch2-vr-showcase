#pragma once
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cwchar>

// First-chance observation only. Never consumes an exception, changes the
// context, patches a native instruction or installs a debugger/debug port.
// Fixed buffers and a pre-opened file also work when native allocation fails.
namespace NativeExceptionLog {
inline HANDLE file=INVALID_HANDLE_VALUE;
inline PVOID registration=nullptr;
inline std::uintptr_t image=0,imageEnd=0;
inline std::uintptr_t crtImage=0,crtImageEnd=0;
inline volatile LONG events=0;
inline volatile LONG seen[128]{};
inline volatile LONG cppSeen[128]{};
inline thread_local bool inside=false;
inline bool InImage(std::uintptr_t at){return at>=image&&at<imageEnd;}
inline bool InCrt(std::uintptr_t at){return crtImage&&at>=crtImage&&at<crtImageEnd;}
inline bool Read(std::uintptr_t at,void* out,std::size_t bytes){
    SIZE_T got=0;return at>=0x10000&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),out,bytes,&got)&&got==bytes;
}
inline std::uint32_t Word(std::uintptr_t at){std::uint32_t out=0;Read(at,&out,4);return out;}
inline void Text(std::uintptr_t at,char* out,std::size_t capacity){
    std::size_t count=0;
    for(;count+1<capacity;++count){char value=0;if(!Read(at+count,&value,1)||!value)break;
        if(value<32||value>126||value=='"'||value=='\\')break;out[count]=value;}
    out[count]=0;
}
// Rare exception records use the pre-opened handle directly. Do not route
// this path through allocating/rotating loggers or a lock held by game code.
inline bool WriteDurable(const char* data,DWORD bytes){
    const DWORD savedError=GetLastError();DWORD written=0;
    const bool okay=file!=INVALID_HANDLE_VALUE&&data&&bytes&&
        WriteFile(file,data,bytes,&written,nullptr)&&written==bytes&&FlushFileBuffers(file);
    SetLastError(savedError);return okay;
}
inline LONG CALLBACK Observe(EXCEPTION_POINTERS* exception){
    if(inside||file==INVALID_HANDLE_VALUE||!exception||!exception->ExceptionRecord||!exception->ContextRecord)return EXCEPTION_CONTINUE_SEARCH;
    const auto& record=*exception->ExceptionRecord;
    const bool cpp=record.ExceptionCode==0xE06D7363&&record.NumberParameters>=3&&record.ExceptionInformation[2];
    const auto faultAt=reinterpret_cast<std::uintptr_t>(record.ExceptionAddress);
    const bool nativeFault=(record.ExceptionCode==EXCEPTION_ACCESS_VIOLATION||record.ExceptionCode==EXCEPTION_IN_PAGE_ERROR)&&
        (InImage(faultAt)||InCrt(faultAt));
    if(!cpp&&!nativeFault)return EXCEPTION_CONTINUE_SEARCH;
    const DWORD savedError=GetLastError();inside=true;
    const bool standardCpp=cpp&&record.ExceptionInformation[0]>=0x19930520&&record.ExceptionInformation[0]<=0x19930522;
    std::uint32_t objectWords[8]{};
    if(standardCpp)Read(record.ExceptionInformation[1],objectWords,sizeof(objectWords));
    // Third-party code also throws on behalf of the game. Record one sample
    // per ThrowInfo with a cheap gate BEFORE metadata reads/stack walking;
    // D3D drivers may throw the same internal type on every rendered frame.
    if(cpp){
        auto identity=static_cast<std::uint32_t>(record.ExceptionInformation[2]);
        if(standardCpp&&(objectWords[1]&0x80000000u))identity^=objectWords[1];
        if(!standardCpp)identity^=static_cast<std::uint32_t>(record.ExceptionInformation[1]);
        if(!identity)identity=1;bool fresh=false;
        for(unsigned probe=0;probe<128;++probe){
            const auto prior=InterlockedCompareExchange(&cppSeen[(identity+probe)%128],static_cast<LONG>(identity),0);
            if(!prior){fresh=true;break;}if(static_cast<std::uint32_t>(prior)==identity)break;
        }
        if(!fresh){inside=false;SetLastError(savedError);return EXCEPTION_CONTINUE_SEARCH;}
    }
    {
        char type[160]{},message[192]{};
        if(standardCpp){
            const auto info=record.ExceptionInformation[2];const auto types=Word(info+12);
            const auto count=Word(types);
            if(count&&count<=32){const auto first=Word(types+4),descriptor=Word(first+4);Text(descriptor+8,type,sizeof(type));}
            // MSVC std::exception and engine exceptions commonly store a
            // message pointer after the vtable. This is an optional bounded
            // read, never a virtual what() call on a possibly failed object.
            Text(Word(record.ExceptionInformation[1]+4),message,sizeof(message));
        }
        std::uint32_t signature=record.ExceptionCode^static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(record.ExceptionAddress))^
            static_cast<std::uint32_t>(cpp?record.ExceptionInformation[2]:0);
        if(cpp)signature^=standardCpp?objectWords[1]&0x80000000u?objectWords[1]:0:
            static_cast<std::uint32_t>(record.ExceptionInformation[1]);
        for(const auto value:message)signature=(signature^static_cast<unsigned char>(value))*16777619u;
        if(!signature)signature=1;
        bool fresh=false;
        for(unsigned probe=0;probe<128&&!nativeFault;++probe){
            const auto previous=InterlockedCompareExchange(&seen[(signature+probe)%128],static_cast<LONG>(signature),0);
            if(!previous){fresh=true;break;}if(static_cast<std::uint32_t>(previous)==signature)break;
        }
        if(!fresh&&!nativeFault){inside=false;SetLastError(savedError);return EXCEPTION_CONTINUE_SEARCH;}
        const auto serial=InterlockedIncrement(&events);
        if(serial>128){inside=false;SetLastError(savedError);return EXCEPTION_CONTINUE_SEARCH;}
        void* stack[24]{};const auto frames=CaptureStackBackTrace(0,24,stack,nullptr);
        char line[4096]{};SYSTEMTIME utc{};GetSystemTime(&utc);
        int length=std::snprintf(line,sizeof(line),"{\"event\":\"first_chance_exception\",\"serial\":%ld,\"utc\":\"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ\",\"pid\":%lu,\"thread\":%lu,\"code\":%lu,\"address\":%llu,\"throwInfo\":%llu,\"throwInfoInGame\":%s,\"type\":\"%s\",\"possibleMessage\":\"%s\",\"faultAddress\":%llu,\"stack\":[",
            serial,utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,utc.wMilliseconds,
            GetCurrentProcessId(),GetCurrentThreadId(),record.ExceptionCode,
            static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(record.ExceptionAddress)),
            static_cast<unsigned long long>(cpp?record.ExceptionInformation[2]:0),cpp&&InImage(record.ExceptionInformation[2])?"true":"false",type,message,
            static_cast<unsigned long long>(nativeFault&&record.NumberParameters>=2?record.ExceptionInformation[1]:0));
        if(length>0&&length<int(sizeof(line)-400)){
            for(unsigned i=0;i<frames;++i)length+=std::snprintf(line+length,sizeof(line)-length,"%s%llu",i?",":"",
                static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(stack[i])));
            length+=std::snprintf(line+length,sizeof(line)-length,"],\"parameters\":[%llu,%llu,%llu],\"objectWords\":[",
                static_cast<unsigned long long>(cpp?record.ExceptionInformation[0]:0),
                static_cast<unsigned long long>(cpp?record.ExceptionInformation[1]:0),
                static_cast<unsigned long long>(cpp?record.ExceptionInformation[2]:0));
            for(unsigned i=0;i<8;++i)length+=std::snprintf(line+length,sizeof(line)-length,"%s%u",i?",":"",objectWords[i]);
            length+=std::snprintf(line+length,sizeof(line)-length,"],\"contextEsp\":%lu,\"contextEbp\":%lu,\"stackWords\":[",
                exception->ContextRecord->Esp,exception->ContextRecord->Ebp);
            for(unsigned i=0;i<48;++i)length+=std::snprintf(line+length,sizeof(line)-length,"%s%u",i?",":"",Word(exception->ContextRecord->Esp+i*4));
            length+=std::snprintf(line+length,sizeof(line)-length,"]");
            if(InImage(faultAt)&&(faultAt==image+0x3C1DDA||faultAt==image+0x3C1DAE)){
                const auto command=exception->ContextRecord->Ebp,state=exception->ContextRecord->Ebx;
                const auto object=Word(command+12);
                length+=std::snprintf(line+length,sizeof(line)-length,
                    ",\"nativeQueueState\":{\"command\":%lu,\"kind\":%u,\"object\":%u,\"objectVtable\":%u,\"candidate\":%lu,\"candidateVtable\":%u,\"statePointer\":%u}",
                    command,Word(command),object,Word(object),state,Word(state),Word(state+0x114C));
            }
            if(InImage(faultAt)&&faultAt==image+0x43C785){
                const auto entry=exception->ContextRecord->Esi;
                const bool sprite=Word(entry)==image+0x799E9C;
                length+=std::snprintf(line+length,sizeof(line)-length,
                    ",\"nullFontPacket\":{\"entry\":%lu,\"typed\":%s,\"entryVtable\":%u,\"readSlot\":%u,\"writeSlot\":%u,\"geometry\":[%u,%u],\"kind\":[%u,%u],\"stamp\":[%u,%u]}",
                    entry,sprite?"true":"false",Word(entry),Word(image+0xAF4D80),Word(image+0xAF4D7C),
                    sprite?Word(entry+0x1A4):0,sprite?Word(entry+0x1A8):0,
                    sprite?Word(entry+0x1B8):0,sprite?Word(entry+0x1CC):0,
                    sprite?Word(entry+0x1D4):0,sprite?Word(entry+0x1D8):0);
            }
            length+=std::snprintf(line+length,sizeof(line)-length,
                ",\"contextEax\":%lu,\"contextEbx\":%lu,\"contextEcx\":%lu,\"contextEdx\":%lu,\"contextEsi\":%lu,\"contextEdi\":%lu,\"faultModuleBase\":%llu,\"faultModuleRva\":%llu}\n",
                exception->ContextRecord->Eax,exception->ContextRecord->Ebx,exception->ContextRecord->Ecx,exception->ContextRecord->Edx,
                exception->ContextRecord->Esi,exception->ContextRecord->Edi,
                static_cast<unsigned long long>(InCrt(faultAt)?crtImage:InImage(faultAt)?image:0),
                static_cast<unsigned long long>(InCrt(faultAt)?faultAt-crtImage:InImage(faultAt)?faultAt-image:0));
            if(length>0&&length<int(sizeof(line)))WriteDurable(line,DWORD(length));
        }
    }
    inside=false;SetLastError(savedError);return EXCEPTION_CONTINUE_SEARCH;
}
inline bool Start(const wchar_t* path){
    if(registration)return true;
    const auto module=GetModuleHandleW(nullptr);if(!module)return false;
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
    const auto* pe=reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const unsigned char*>(module)+dos->e_lfanew);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE||pe->Signature!=IMAGE_NT_SIGNATURE)return false;
    image=reinterpret_cast<std::uintptr_t>(module);imageEnd=image+pe->OptionalHeader.SizeOfImage;
    if(const auto crt=GetModuleHandleW(L"MSVCR90.dll")){
        const auto* header=reinterpret_cast<const IMAGE_DOS_HEADER*>(crt);
        const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const unsigned char*>(crt)+header->e_lfanew);
        if(header->e_magic==IMAGE_DOS_SIGNATURE&&nt->Signature==IMAGE_NT_SIGNATURE){crtImage=reinterpret_cast<std::uintptr_t>(crt);crtImageEnd=crtImage+nt->OptionalHeader.SizeOfImage;}
    }
    // FlushFileBuffers requires GENERIC_WRITE. Establish the append position
    // before publishing the handler; no seeks occur on an exception path.
    file=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    LARGE_INTEGER end{};
    if(!SetFilePointerEx(file,end,nullptr,FILE_END)){CloseHandle(file);file=INVALID_HANDLE_VALUE;return false;}
    registration=AddVectoredExceptionHandler(1,Observe);
    if(!registration){CloseHandle(file);file=INVALID_HANDLE_VALUE;return false;}
    char line[160]{};const auto length=std::snprintf(line,sizeof(line),"{\"event\":\"observer_started\",\"pid\":%lu,\"imageBase\":%llu,\"imageEnd\":%llu}\n",
        GetCurrentProcessId(),static_cast<unsigned long long>(image),static_cast<unsigned long long>(imageEnd));
    if(length>0&&length<int(sizeof(line)))WriteDurable(line,DWORD(length));return true;
}
inline void Stop(){
    if(registration){RemoveVectoredExceptionHandler(registration);registration=nullptr;}
    if(file!=INVALID_HANDLE_VALUE){CloseHandle(file);file=INVALID_HANDLE_VALUE;}
}
}
