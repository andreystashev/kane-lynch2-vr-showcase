#pragma once
#include "kl2_extended_diagnostics.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace Kl2DiagnosticsHistory {
using namespace Kl2ExtendedDiagnostics;
namespace Fs=std::filesystem;

inline std::string Read(const Fs::path& path,std::size_t limit){
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    if(!file)return {};
    const auto length=file.tellg();
    if(length<=0||static_cast<std::uint64_t>(length)>limit)return {};
    std::string result(static_cast<std::size_t>(length),'\0');
    file.seekg(0);
    return file.read(result.data(),result.size())?result:std::string{};
}
inline bool Sha(const std::string& value){
    return value.size()==64&&value.find_first_not_of("0123456789abcdef")==std::string::npos;
}
inline std::wstring Wide(const std::string& text){
    if(text.empty())return {};
    const int size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0);
    if(size<=0)return {};
    std::wstring wide(size,L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),wide.data(),size);
    return wide;
}
struct Run {
    Fs::path directory;
    std::string html,outcome,phase,exitCode;
    Checks disk{},loaded{};
    std::array<bool,Count> seen{};
};
inline bool ReadRun(const Fs::path& path,const std::string& sha,Run& output){
    std::istringstream text(Read(path/L"checklist.state",4096));
    std::array<std::string,9> lines;
    for(auto& line:lines)if(!std::getline(text,line))return false;
    if(lines[0]!="KL2-view-1"||lines[1]!=sha||!Sha(sha))return false;
    const auto& name=lines[2];
    if(name.size()<24||name.compare(0,18,"KL2-compatibility-")!=0||name.substr(name.size()-5)!=".html"||
       name.substr(18,name.size()-23).find_first_not_of("0123456789-")!=std::string::npos)return false;
    for(unsigned i=3;i<=5;++i){
        if(lines[i].size()!=Count||lines[i].find_first_not_of(i==5?"01":"0123")!=std::string::npos)return false;
    }
    Run run;
    run.directory=path;run.html=name;run.outcome=lines[6];run.phase=lines[7];
    if(lines[8].size()<=10&&lines[8].find_first_not_of("0123456789")==std::string::npos)run.exitCode=lines[8];
    for(unsigned i=0;i<Count;++i){
        run.disk[i]=static_cast<Check>(lines[3][i]-'0');
        run.loaded[i]=static_cast<Check>(lines[4][i]-'0');
        run.seen[i]=lines[5][i]=='1';
    }
    output=std::move(run);return true;
}

struct Results {
    Checks loaded{};
    std::array<bool,Count> seen{};
    void Merge(const Run& run){
        for(unsigned i=0;i<Count;++i){
            const auto updated=run.loaded[i];
            if(updated==Check::Match||updated==Check::Mismatch||
               (updated==Check::Unreadable&&loaded[i]==Check::Pending))loaded[i]=updated;
            seen[i]=seen[i]||run.seen[i];
        }
    }
};

inline std::vector<Run> History(const Fs::path& parent,const std::string& sha,const Fs::path& active={}){
    std::vector<Run> runs;
    std::error_code error;
    for(Fs::directory_iterator it(parent,error),end;!error&&it!=end;it.increment(error)){
        const auto& entry=*it;
        std::error_code status;
        if(entry.path()==active||!entry.is_directory(status)||entry.is_symlink(status))continue;
        Run run;
        if(ReadRun(entry.path(),sha,run))runs.push_back(std::move(run));
    }
    std::sort(runs.begin(),runs.end(),[](const Run& a,const Run& b){return a.directory<b.directory;});
    return runs;
}

class StoredZip {
    struct Member {std::string name;std::uint32_t crc,size,offset;};
    std::ofstream stream_;
    std::vector<Member> members_;
    std::uint32_t position_=0;
    void Bytes(const char* bytes,std::uint32_t count){stream_.write(bytes,count);position_+=count;}
    void U16(std::uint16_t value){
        const char bytes[]{static_cast<char>(value),static_cast<char>(value>>8)};Bytes(bytes,2);
    }
    void U32(std::uint32_t value){U16(static_cast<std::uint16_t>(value));U16(static_cast<std::uint16_t>(value>>16));}
    static std::uint32_t Crc(const std::string& data){
        std::uint32_t crc=0xffffffffu;
        for(unsigned char c:data){
            crc^=c;
            for(unsigned i=0;i<8;++i)crc=(crc>>1)^(0xedb88320u&static_cast<std::uint32_t>(-static_cast<int>(crc&1u)));
        }
        return ~crc;
    }
public:
    explicit StoredZip(const Fs::path& path):stream_(path,std::ios::binary|std::ios::trunc){}
    bool Add(const std::string& name,const std::string& data){
        if(!stream_||name.empty()||name.size()>255||members_.size()>=2048||data.size()>2u*1024*1024||
           position_>128u*1024*1024)return false;
        Member m{name,Crc(data),static_cast<std::uint32_t>(data.size()),position_};
        U32(0x04034b50);U16(20);U16(0);U16(0);U16(0);U16(0x21);
        U32(m.crc);U32(m.size);U32(m.size);U16(static_cast<std::uint16_t>(name.size()));U16(0);
        Bytes(name.data(),static_cast<std::uint32_t>(name.size()));Bytes(data.data(),m.size);
        members_.push_back(std::move(m));return bool(stream_);
    }
    bool Finish(){
        const auto start=position_;
        for(const auto& m:members_){
            U32(0x02014b50);U16(20);U16(20);U16(0);U16(0);U16(0);U16(0x21);
            U32(m.crc);U32(m.size);U32(m.size);
            U16(static_cast<std::uint16_t>(m.name.size()));U16(0);U16(0);U16(0);U16(0);U32(0);U32(m.offset);
            Bytes(m.name.data(),static_cast<std::uint32_t>(m.name.size()));
        }
        const auto size=position_-start;
        const auto count=static_cast<std::uint16_t>(members_.size());
        U32(0x06054b50);U16(0);U16(0);U16(count);U16(count);U32(size);U32(start);U16(0);
        stream_.close();return bool(stream_);
    }
};
inline bool Export(const Fs::path& output,const std::string& sha,const std::vector<Run>& runs){
    if(runs.empty())return false;
    const auto temporary=output.wstring()+L".tmp-"+std::to_wstring(GetCurrentProcessId());
    bool saved=false;
    {
        StoredZip zip(temporary);
        Results total;
        for(const auto& run:runs)total.Merge(run);
        std::string summary="Kane & Lynch 2 original-game diagnostics\nExecutable SHA-256 "+sha+"\n\n";
        const auto& latest=runs.back();
        for(unsigned i=0;i<Count;++i)
            summary+=std::string(Items[i].name)+" | File: "+(latest.disk[i]==Check::Match?"matched":"unconfirmed")+
                " | Loaded addresses: "+(total.loaded[i]==Check::Match?"matched":"unconfirmed")+
                " | Gameplay: "+(total.seen[i]?"observed":"not observed")+"\n";
        summary+="\nEach numbered folder contains evidence from a session for this executable.\n";
        saved=zip.Add("Summary.txt",summary);
        unsigned index=0;
        for(const auto& run:runs){
            if(!saved)break;
            const auto prefix="Run-"+std::to_string(++index)+"/";
            const auto html=Read(run.directory/Wide(run.html),2u*1024*1024);
            const auto journal=Read(run.directory/Wide(run.html.substr(0,run.html.size()-5)+".jsonl"),2u*1024*1024);
            if(html.empty()&&journal.empty()){saved=false;break;}
            if(!html.empty())saved=zip.Add(prefix+"Checklist.html",html);
            if(saved&&!journal.empty())saved=zip.Add(prefix+"Evidence.jsonl",journal);
        }
        if(saved)saved=zip.Finish();
    }
    if(saved&&MoveFileExW(temporary.c_str(),output.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
    DeleteFileW(temporary.c_str());return false;
}
}
