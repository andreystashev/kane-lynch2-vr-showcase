#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <cerrno>
#include <string>
#include <vector>
#include <initializer_list>

// Opt-in output only. No INI reads, IPC changes, global exception handler or
// retention cleanup here. A game creation time groups its restarted hosts;
// each component also has its own process creation identity.
namespace Kl2Diagnostics {
inline bool Name(const wchar_t* value) noexcept {
    if(!value||!*value)return false;
    unsigned n=0;
    for(;*value;++value)if(++n>64||!((*value>=L'a'&&*value<=L'z')||
        (*value>=L'A'&&*value<=L'Z')||(*value>=L'0'&&*value<=L'9')||*value==L'-'||*value==L'_'))return false;
    return true;
}
inline std::uint64_t TimeValue(FILETIME value) noexcept {
    return (std::uint64_t(value.dwHighDateTime)<<32)|value.dwLowDateTime;
}
inline std::wstring Hex(std::uint64_t value) {
    wchar_t text[17]{};std::swprintf(text,17,L"%016llx",static_cast<unsigned long long>(value));return text;
}
inline bool Identity(HANDLE process,DWORD pid,std::uint64_t& created) noexcept {
    FILETIME start{},exit{},kernel{},user{};
    // GetCurrentProcess() is a valid pseudo-handle equal to (HANDLE)-1.
    if(!process||GetProcessId(process)!=pid||
       !GetProcessTimes(process,&start,&exit,&kernel,&user))return false;
    created=TimeValue(start);return pid&&created;
}
inline bool Directory(const std::wstring& path) noexcept {
    if(!CreateDirectoryW(path.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
    const auto attributes=GetFileAttributesW(path.c_str());
    return attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY)&&
        !(attributes&FILE_ATTRIBUTE_REPARSE_POINT);
}
// CREATE_NEW plus exact identity metadata prevents a PID-only or stale record
// from being silently reused. Existing files are only read, never truncated.
inline bool Metadata(const std::wstring& path,const std::string& data) noexcept {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file!=INVALID_HANDLE_VALUE) {
        DWORD written=0;const bool okay=WriteFile(file,data.data(),static_cast<DWORD>(data.size()),&written,nullptr)&&
            written==data.size()&&FlushFileBuffers(file);CloseHandle(file);return okay;
    }
    if(GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
    const auto attributes=GetFileAttributesW(path.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return false;
    file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
                     FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    char bytes[4096];DWORD got=0;LARGE_INTEGER size{};
    const bool okay=GetFileSizeEx(file,&size)&&size.QuadPart==static_cast<LONGLONG>(data.size())&&
        data.size()<sizeof(bytes)&&ReadFile(file,bytes,sizeof(bytes),&got,nullptr)&&got==data.size()&&
        std::memcmp(bytes,data.data(),got)==0;
    CloseHandle(file);return okay;
}
inline char Lower(char c) noexcept {return c>='A'&&c<='Z'?char(c-'A'+'a'):c;}
inline bool ErrorMessage(const char* message) noexcept {
    if(!message)return false;
    for(const char* word:{"error","failed","failure","fatal","crash","exception","oom","out of memory","device lost","device removed"}) {
        const auto length=std::strlen(word);
        for(std::size_t i=0;i<4096&&message[i];++i) {
            if(i&&Lower(message[i-1])>='a'&&Lower(message[i-1])<='z')continue;
            std::size_t n=0;while(n<length&&i+n<4096&&message[i+n]&&Lower(message[i+n])==word[n])++n;
            if(n==length&&!(Lower(message[i+n])>='a'&&Lower(message[i+n])<='z'))return true;
        }
    }
    return false;
}
// Fixed storage and escaping: valid UTF-8 sequences remain whole; other bytes
// become JSON escapes. This also bounds malformed or exceptionally long text.
inline std::size_t ErrorLine(char* output,std::size_t capacity,DWORD pid,DWORD tick,const char* message,const char* utc=nullptr) noexcept {
    if(!output||capacity<160)return 0;
    const int prefix=utc?std::snprintf(output,capacity,"{\"kind\":\"error_message\",\"pid\":%lu,\"tick\":%lu,\"utc\":\"%.24s\",\"message\":\"",
        static_cast<unsigned long>(pid),static_cast<unsigned long>(tick),utc):
        std::snprintf(output,capacity,"{\"kind\":\"error_message\",\"pid\":%lu,\"tick\":%lu,\"utc\":null,\"message\":\"",
        static_cast<unsigned long>(pid),static_cast<unsigned long>(tick));
    if(prefix<0||static_cast<std::size_t>(prefix)>=capacity)return 0;
    std::size_t used=static_cast<std::size_t>(prefix),at=0;bool truncated=false;
    const auto append=[&](const char* data,std::size_t count){if(used+count+40>=capacity)return false;std::memcpy(output+used,data,count);used+=count;return true;};
    if(message)while(message[at]) {
        if(at>=1024){truncated=true;break;}
        const auto c=static_cast<unsigned char>(message[at]);char escaped[7]{};std::size_t count=1;
        if(c=='"'||c=='\\'){escaped[0]='\\';escaped[1]=static_cast<char>(c);count=2;}
        else if(c<32||c>=128) {
            unsigned sequence=c>=0xc2&&c<=0xdf?2:c>=0xe0&&c<=0xef?3:c>=0xf0&&c<=0xf4?4:0;
            if(sequence&&at+sequence>1024){truncated=true;break;}
            bool valid=sequence&&at+sequence<=1024;
            for(unsigned i=1;valid&&i<sequence;++i)valid=message[at+i]&&
                (static_cast<unsigned char>(message[at+i])&0xc0)==0x80;
            if(valid) {
                const auto second=static_cast<unsigned char>(message[at+1]);
                valid=!(c==0xe0&&second<0xa0)&&!(c==0xed&&second>=0xa0)&&
                      !(c==0xf0&&second<0x90)&&!(c==0xf4&&second>=0x90);
            }
            if(valid){if(!append(message+at,sequence)){truncated=true;break;}at+=sequence;continue;}
            std::snprintf(escaped,sizeof(escaped),"\\u%04x",unsigned(c));count=6;
        } else escaped[0]=static_cast<char>(c);
        if(!append(escaped,count)){truncated=true;break;}++at;
    }
    const int tail=std::snprintf(output+used,capacity-used,"\",\"truncated\":%s}\r\n",truncated?"true":"false");
    return tail>0&&static_cast<std::size_t>(tail)<capacity-used?used+static_cast<std::size_t>(tail):0;
}
class Session {
    std::wstring folder_;
    std::wstring source_;
    std::wstring package_;
    std::string version_;
    HANDLE errors_=INVALID_HANDLE_VALUE;
    DWORD error_=0,gamePid_=0;
    std::uint64_t gameCreated_=0;
    volatile LONG events_=0;
    void Close() noexcept {if(errors_!=INVALID_HANDLE_VALUE)CloseHandle(errors_);errors_=INVALID_HANDLE_VALUE;folder_.clear();}
public:
    static constexpr LONG MaximumErrorEvents=1024;
    Session()=default;
    Session(const Session&)=delete;Session& operator=(const Session&)=delete;
    ~Session(){Close();}
    bool Ready()const noexcept{return errors_!=INVALID_HANDLE_VALUE;}
    const std::wstring& Folder()const noexcept{return folder_;}
    DWORD LastError()const noexcept{return error_;}
    std::wstring Path(const wchar_t* leaf)const {
        if(!Ready()||!leaf||!*leaf||std::wcslen(leaf)>128||std::wcscmp(leaf,L".")==0||std::wcscmp(leaf,L"..")==0)return {};
        if(*leaf==L'.'||leaf[std::wcslen(leaf)-1]==L'.')return {};
        for(const auto* p=leaf;*p;++p)if(!((*p>=L'a'&&*p<=L'z')||(*p>=L'A'&&*p<=L'Z')||
            (*p>=L'0'&&*p<=L'9')||*p==L'.'||*p==L'-'||*p==L'_'))return {};
        wchar_t device[6]{};unsigned n=0;
        for(;leaf[n]&&leaf[n]!=L'.'&&n<5;++n)device[n]=leaf[n]>=L'a'&&leaf[n]<=L'z'?leaf[n]-L'a'+L'A':leaf[n];
        if(n==3&&(std::wcscmp(device,L"CON")==0||std::wcscmp(device,L"PRN")==0||
                  std::wcscmp(device,L"AUX")==0||std::wcscmp(device,L"NUL")==0))return {};
        if(n==4&&((device[0]==L'C'&&device[1]==L'O'&&device[2]==L'M')||
                  (device[0]==L'L'&&device[1]==L'P'&&device[2]==L'T'))&&device[3]>=L'1'&&device[3]<=L'9')return {};
        return folder_+leaf;
    }
    bool Open(const std::wstring& packageFolder,DWORD gamePid,const wchar_t* source,
              const char* version="0.7.3",HANDLE gameProcess=nullptr) noexcept {
        const DWORD saved=GetLastError();const int savedErrno=errno;HANDLE owned=nullptr;
        const bool existing=Ready();
        const auto fail=[&](DWORD code){if(owned)CloseHandle(owned);if(!existing)Close();error_=code?code:ERROR_INVALID_DATA;errno=savedErrno;SetLastError(saved);return false;};
        try {
            if(!Name(source)||!version||!*version)return fail(ERROR_INVALID_PARAMETER);
            for(unsigned i=0;version[i];++i)if(i>=64||!((version[i]>='a'&&version[i]<='z')||
                (version[i]>='A'&&version[i]<='Z')||(version[i]>='0'&&version[i]<='9')||
                version[i]=='.'||version[i]=='-'||version[i]=='_'))return fail(ERROR_INVALID_PARAMETER);
            if(!gameProcess){owned=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,gamePid);gameProcess=owned;}
            std::uint64_t created=0,ownCreated=0;
            if(!Identity(gameProcess,gamePid,created)||!Identity(GetCurrentProcess(),GetCurrentProcessId(),ownCreated))return fail(GetLastError());
            if(existing) {
                if(gamePid!=gamePid_||created!=gameCreated_||source_!=source||package_!=packageFolder||version_!=version)return fail(ERROR_ALREADY_INITIALIZED);
                if(owned)CloseHandle(owned);errno=savedErrno;SetLastError(saved);return true;
            }
            FILETIME fileTime{static_cast<DWORD>(created),static_cast<DWORD>(created>>32)};SYSTEMTIME utc{};
            if(!FileTimeToSystemTime(&fileTime,&utc))return fail(GetLastError());
            wchar_t date[64]{},iso[64]{};
            std::swprintf(date,64,L"%04u%02u%02u-%02u%02u%02u-%03uZ",utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,utc.wMilliseconds);
            std::swprintf(iso,64,L"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,utc.wMilliseconds);
            DWORD length=GetFullPathNameW(packageFolder.c_str(),0,nullptr,nullptr);if(!length)return fail(GetLastError());
            std::vector<wchar_t> absolute(length);if(!GetFullPathNameW(packageFolder.c_str(),length,absolute.data(),nullptr))return fail(GetLastError());
            std::wstring root=absolute.data();if(root.empty())return fail(ERROR_INVALID_PARAMETER);
            if(root.back()!=L'\\'&&root.back()!=L'/')root+=L'\\';
            root+=L"logs";if(!Directory(root))return fail(GetLastError());
            root+=L"\\sessions";if(!Directory(root))return fail(GetLastError());
            root+=L"\\"+std::wstring(date)+L"-"+std::to_wstring(gamePid)+L"-"+Hex(created);
            if(!Directory(root))return fail(GetLastError());
            const auto narrow=[](const std::wstring& text){return std::string(text.begin(),text.end());};
            const auto gameJson="{\"schema\":1,\"gamePid\":"+std::to_string(gamePid)+",\"gameCreationTime\":\""+
                narrow(Hex(created))+"\",\"startedUtc\":\""+narrow(iso)+"\",\"version\":\""+version+"\"}\r\n";
            if(!Metadata(root+L"\\session.json",gameJson))return fail(GetLastError());
            const auto component=root+L"\\"+source+L"-"+std::to_wstring(GetCurrentProcessId())+L"-"+Hex(ownCreated);
            if(!Directory(component))return fail(GetLastError());
            const auto componentJson="{\"schema\":1,\"gamePid\":"+std::to_string(gamePid)+",\"gameCreationTime\":\""+
                narrow(Hex(created))+"\",\"pid\":"+std::to_string(GetCurrentProcessId())+",\"creationTime\":\""+
                narrow(Hex(ownCreated))+"\",\"source\":\""+narrow(source)+"\",\"version\":\""+version+
                "\",\"maxErrorEvents\":1024,\"maxErrorMessageBytes\":1024}\r\n";
            if(!Metadata(component+L"\\component.json",componentJson))return fail(GetLastError());
            const auto eventPath=component+L"\\errors.jsonl";
            const auto attributes=GetFileAttributesW(eventPath.c_str());
            if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return fail(ERROR_INVALID_DATA);
            errors_=CreateFileW(eventPath.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(errors_==INVALID_HANDLE_VALUE)return fail(GetLastError());
            LARGE_INTEGER size{},zero{};
            if(!GetFileSizeEx(errors_,&size)||size.QuadPart>8*1024*1024)return fail(GetLastError());
            char bytes[4096],last='\n';DWORD got=0;LONG lines=0;
            do {
                if(!ReadFile(errors_,bytes,sizeof(bytes),&got,nullptr))return fail(GetLastError());
                for(DWORD i=0;i<got;++i)if(bytes[i]=='\n'&&lines<=MaximumErrorEvents)++lines;
                if(got)last=bytes[got-1];
            }while(got);
            if(!SetFilePointerEx(errors_,zero,nullptr,FILE_END))return fail(GetLastError());
            if(last!='\n') {
                const char newline='\n';DWORD written=0;
                if(!WriteFile(errors_,&newline,1,&written,nullptr)||written!=1||!FlushFileBuffers(errors_))return fail(GetLastError());
                if(lines<=MaximumErrorEvents)++lines;
            }
            // Reopening the same component appends within the original
            // lifetime budget. A torn tail is kept, with a new line after it.
            events_=lines;
            folder_=component+L"\\";source_=source;package_=packageFolder;version_=version;
            gamePid_=gamePid;gameCreated_=created;error_=0;
            if(owned){CloseHandle(owned);owned=nullptr;}errno=savedErrno;SetLastError(saved);return true;
        }catch(...){return fail(ERROR_NOT_ENOUGH_MEMORY);}
    }
    void Error(const char* message) noexcept {
        if(!Ready())return;
        const DWORD saved=GetLastError();const int savedErrno=errno;
        if(InterlockedCompareExchange(&events_,0,0)>MaximumErrorEvents){errno=savedErrno;SetLastError(saved);return;}
        const LONG event=InterlockedIncrement(&events_);
        if(event<=MaximumErrorEvents+1) {
            char line[4096],utc[32];SYSTEMTIME now{};GetSystemTime(&now);
            std::snprintf(utc,sizeof(utc),"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",unsigned(now.wYear),unsigned(now.wMonth),
                unsigned(now.wDay),unsigned(now.wHour),unsigned(now.wMinute),unsigned(now.wSecond),unsigned(now.wMilliseconds));
            const auto size=ErrorLine(line,sizeof(line),GetCurrentProcessId(),GetTickCount(),
                event==MaximumErrorEvents+1?"Diagnostic error limit reached; later error messages omitted":message,utc);
            DWORD written=0;if(size&&WriteFile(errors_,line,static_cast<DWORD>(size),&written,nullptr)&&written==size)FlushFileBuffers(errors_);
        }
        errno=savedErrno;SetLastError(saved);
    }
    void Observe(const char* message) noexcept {if(ErrorMessage(message))Error(message);}
};
}
