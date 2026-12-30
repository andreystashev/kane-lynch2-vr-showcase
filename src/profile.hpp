#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cstdint>
#include <mutex>
#include <string>
#include <wintrust.h>
#include <softpub.h>
#include "profile_steam_fingerprint.hpp"
// KL2.EXE (GOG build 59119236410162255, game version 1.1,
// installed 2026-10-24; kl2.exe 10 492 416 bytes, not packed).
constexpr const char* kSupportedSha256="e34046a4c5605b89a40daddf4c65928335a08f90e000ebad25ecf56d83d8d285";
// Steam app 28000, build 3684. Native VR hook RVAs/ABIs are shared with
// the GOG build; each installer still validates its own instruction bytes.
constexpr const char* kSupportedSteamSha256="510a34debca12e543b5c08d198249a124ebed835ed9038915d4c27dd10c04fc9";
// Known raw identities are fast paths only. New Steam personalizations must
// use InspectExecutable; a digest by itself carries no family evidence.
constexpr const char* kSupportedSteamVariantSha256="5b0a58666003c560e2f1bfdb20ac3a3e9eebab4887d57e0791367cfa9cf50365";
inline bool IsSupportedSteamSha256(const char* digest) {
    return digest&&(!std::strcmp(digest,kSupportedSteamSha256)||!std::strcmp(digest,kSupportedSteamVariantSha256));
}
inline bool IsSupportedSha256(const char* digest) {
    return digest&&(!std::strcmp(digest,kSupportedSha256)||IsSupportedSteamSha256(digest));
}
inline const char* SupportedBuildName(const char* digest) {
    if(digest&&!std::strcmp(digest,kSupportedSha256))return "GOG 1.1";
    if(IsSupportedSteamSha256(digest))return "Steam 28000 / build 3684";
    return "Unsupported";
}
inline bool HashFile(const wchar_t* path, char out[65]) {
    HANDLE f=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(f==INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE alg=nullptr; BCRYPT_HASH_HANDLE hash=nullptr;
    bool ok=BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    if(ok) ok=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)>=0;
    unsigned char buf[65536], digest[32]; DWORD n=0;
    while(ok) {
        if(!ReadFile(f,buf,sizeof(buf),&n,nullptr)){ok=false;break;}
        if(!n)break;
        ok=BCryptHashData(hash,buf,n,0)>=0;
    }
    if(ok)ok=BCryptFinishHash(hash,digest,sizeof(digest),0)>=0;
    if(hash)BCryptDestroyHash(hash); if(alg)BCryptCloseAlgorithmProvider(alg,0); CloseHandle(f);
    if(ok)for(int i=0;i<32;++i)std::sprintf(out+i*2,"%02x",digest[i]);
    return ok;
}

enum class GameEdition { Unsupported, Gog, Steam };
enum class ExeCheck { Unreadable, Known, ValveFingerprint, ValveLowViolence, UnsignedExact, Format, Layout, Native, Resources, Untrusted };
struct ExecutableIdentity {
    char sha256[65]{};
    GameEdition edition=GameEdition::Unsupported;
    bool fingerprintMatched=false;
    bool valveSignatureValid=false;
    bool lowViolenceLayoutMatched=false;
    ExeCheck check=ExeCheck::Unreadable;
    bool Supported() const {return edition!=GameEdition::Unsupported;}
    bool IsLowViolence() const {return check==ExeCheck::ValveLowViolence;}
    bool CanConfirm() const {return check==ExeCheck::UnsignedExact;}
    bool IsSteam() const {return edition==GameEdition::Steam;}
    const char* BuildName() const {
        return IsSteam()?"Steam 28000 / build 3684":edition==GameEdition::Gog?"GOG 1.1":
            IsLowViolence()?"Steam Low Violence":"Unsupported";
    }
};
inline const wchar_t* ExecutableCheckText(ExeCheck check) {
    switch(check){
    case ExeCheck::Known:return L"Recognized original executable (exact file match).";
    case ExeCheck::ValveFingerprint:return L"Compatible Steam build with a verified Valve signature.";
    case ExeCheck::ValveLowViolence:return L"Recognized Valve-signed Steam Low Violence edition. Its game functions and tables use a different layout. This edition needs its own VR compatibility profile.";
    case ExeCheck::UnsignedExact:return L"The unsigned executable matches a supported Steam payload byte for byte. Confirm this exact file to try it through Steam.";
    case ExeCheck::Format:return L"The file is not a supported 32-bit Windows game executable.";
    case ExeCheck::Layout:return L"The executable layout differs from the supported game builds.";
    case ExeCheck::Native:return L"The game's native code or data differs from the supported builds.";
    case ExeCheck::Resources:return L"The game executable's resources differ from the supported Steam build.";
    case ExeCheck::Untrusted:return L"The Steam fingerprint matches, but Windows could not verify a Valve signature. The complete game payload could not be qualified for confirmation.";
    default:return L"The game executable could not be read.";
    }
}
inline std::wstring ExecutableCheckReport(const ExecutableIdentity& identity){
    std::wstring text;
    if(identity.Supported()||identity.IsLowViolence()){
        const auto* name=identity.BuildName();text.assign(name,name+std::strlen(name));text+=L"\r\n";
    }
    text+=ExecutableCheckText(identity.check);
    if(identity.IsLowViolence()&&identity.lowViolenceLayoutMatched)
        text+=L"\r\nThe core camera and rendering layout was identified. Full VR support for this edition is still in development.";
    if(identity.valveSignatureValid&&identity.check!=ExeCheck::ValveFingerprint)
        text+=L"\r\nWindows verified the Valve signature.";
    if(identity.sha256[0])text+=L"\r\nSHA256: "+std::wstring(identity.sha256,identity.sha256+64);
    return text;
}

namespace GameProfileDetail {
// One read-only handle pins the candidate throughout hashing, qualification
// and Windows signature verification. No executable loading or game mutation.
struct File {
    HANDLE value=INVALID_HANDLE_VALUE;
    explicit File(const wchar_t* path) {
        if(path)value=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    }
    ~File(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    File(const File&)=delete;
    File& operator=(const File&)=delete;
};
inline bool ReadAt(HANDLE file,std::uint64_t offset,void* data,DWORD bytes) {
    LARGE_INTEGER at{};at.QuadPart=static_cast<LONGLONG>(offset);DWORD read=0;
    return SetFilePointerEx(file,at,nullptr,FILE_BEGIN)&&ReadFile(file,data,bytes,&read,nullptr)&&read==bytes;
}
struct Digest {
    BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE value=nullptr;
    Digest(){if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0)
        if(BCryptCreateHash(alg,&value,nullptr,0,nullptr,0,0)<0)value=nullptr;}
    ~Digest(){if(value)BCryptDestroyHash(value);if(alg)BCryptCloseAlgorithmProvider(alg,0);}
    bool Add(const void* data,DWORD bytes) {
        return value&&BCryptHashData(value,static_cast<PUCHAR>(const_cast<void*>(data)),bytes,0)>=0;
    }
    bool FileSpan(HANDLE file,std::uint64_t start,std::uint64_t bytes) {
        unsigned char buffer[65536];
        while(bytes){const DWORD count=static_cast<DWORD>(bytes>sizeof(buffer)?sizeof(buffer):bytes);
            if(!ReadAt(file,start,buffer,count)||!Add(buffer,count))return false;
            start+=count;bytes-=count;}
        return true;
    }
    bool Finish(char result[65]) {
        unsigned char digest[32];if(!value||BCryptFinishHash(value,digest,sizeof(digest),0)<0)return false;
        for(unsigned i=0;i<32;++i)std::sprintf(result+i*2,"%02x",digest[i]);
        return true;
    }
    bool Matches(const char* expected){char result[65]{};return Finish(result)&&!std::strcmp(result,expected);}
};
// The regional edition exposes its linker identity in the PE debug directory.
// Resolve it through section bounds before reading the CodeView record.
inline bool SteamLowViolenceCodeView(HANDLE file,std::uint64_t bytes,const unsigned char (&header)[0x400],
                                    const IMAGE_DOS_HEADER& dos,const IMAGE_NT_HEADERS32& nt){
    if(nt.OptionalHeader.ImageBase!=0x400000||nt.OptionalHeader.SizeOfImage!=0x134E000||
       nt.OptionalHeader.NumberOfRvaAndSizes<=IMAGE_DIRECTORY_ENTRY_DEBUG||
       nt.FileHeader.SizeOfOptionalHeader<sizeof(IMAGE_OPTIONAL_HEADER32))return false;
    const auto sectionTable=std::size_t(dos.e_lfanew)+sizeof(DWORD)+sizeof(IMAGE_FILE_HEADER)+nt.FileHeader.SizeOfOptionalHeader;
    if(sectionTable>sizeof(header)||nt.FileHeader.NumberOfSections>(sizeof(header)-sectionTable)/sizeof(IMAGE_SECTION_HEADER))return false;
    const auto fileOffset=[&](DWORD rva,DWORD size,std::uint64_t& offset){
        for(unsigned i=0;i<nt.FileHeader.NumberOfSections;++i){
            IMAGE_SECTION_HEADER section{};
            std::memcpy(&section,header+sectionTable+i*sizeof(section),sizeof(section));
            if(rva<section.VirtualAddress)continue;
            const auto delta=rva-section.VirtualAddress;
            if(delta>section.SizeOfRawData||size>section.SizeOfRawData-delta)continue;
            offset=std::uint64_t(section.PointerToRawData)+delta;
            return offset<=bytes&&size<=bytes-offset;
        }
        return false;
    };
    const auto debug=nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
    IMAGE_DEBUG_DIRECTORY directory[8]{};std::uint64_t offset=0;
    if(!debug.Size||debug.Size>sizeof(directory)||debug.Size%sizeof(directory[0])||
       !fileOffset(debug.VirtualAddress,debug.Size,offset)||!ReadAt(file,offset,directory,debug.Size))return false;
    for(unsigned i=0;i<debug.Size/sizeof(directory[0]);++i){
        const auto& entry=directory[i];char record[512]{};
        constexpr unsigned nameOffset=24; // RSDS, PDB GUID, age
        if(entry.Type!=IMAGE_DEBUG_TYPE_CODEVIEW||entry.SizeOfData<=nameOffset||entry.SizeOfData>sizeof(record)||
           !fileOffset(entry.AddressOfRawData,entry.SizeOfData,offset)||offset!=entry.PointerToRawData||
           !ReadAt(file,offset,record,entry.SizeOfData)||std::memcmp(record,"RSDS",4))continue;
        const char* name=record+nameOffset;
        const auto* end=static_cast<const char*>(std::memchr(name,0,entry.SizeOfData-nameOffset));
        if(!end)continue;
        const char* basename=name;
        for(const char* at=name;at!=end;++at)if(*at=='\\'||*at=='/')basename=at+1;
        if(!_stricmp(basename,"kl2_softversion.pdb"))return true;
    }
    return false;
}
inline ExeCheck SteamFingerprint(HANDLE file,std::uint64_t bytes,bool& lowViolenceLayoutMatched) {
    lowViolenceLayoutMatched=false;
    // Exact supported PE32 loader layout, normalized only at Authenticode's
    // checksum and certificate-directory fields. Unknown versions stay rejected.
    unsigned char header[0x400];
    if(bytes<sizeof(header)||!ReadAt(file,0,header,sizeof(header)))return ExeCheck::Format;
    IMAGE_DOS_HEADER dos{};std::memcpy(&dos,header,sizeof(dos));
    IMAGE_NT_HEADERS32 nt{};
    if(dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<int(sizeof(dos))||
       static_cast<unsigned>(dos.e_lfanew)>sizeof(header)-sizeof(nt))return ExeCheck::Format;
    std::memcpy(&nt,header+dos.e_lfanew,sizeof(nt));
    if(nt.Signature!=IMAGE_NT_SIGNATURE||nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_I386||
       nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR32_MAGIC)return ExeCheck::Format;
    DWORD certificateOffset=0,certificateBytes=0;
    std::memcpy(&certificateOffset,header+0x1E8,4);std::memcpy(&certificateBytes,header+0x1EC,4);
    const bool bare=!certificateOffset&&!certificateBytes&&bytes==0xA01C00;
    if(!bare&&(certificateOffset!=0xA01C00||certificateBytes<8||certificateBytes>65536||
       static_cast<std::uint64_t>(certificateOffset)+certificateBytes!=bytes))return ExeCheck::Layout;
    std::memset(header+0x1A8,0,4);std::memset(header+0x1E8,0,8);
    Digest loader;
    if(!loader.Add(header,sizeof(header))||!loader.Matches(SteamHeaderSha256)){
        if(bare||!SteamLowViolenceCodeView(file,bytes,header,dos,nt))return ExeCheck::Layout;
        Digest regionalHeader;
        if(regionalHeader.Add(header,sizeof(header))&&regionalHeader.Matches(SteamLowViolenceHeaderSha256)){
            Digest regionalNative;
            lowViolenceLayoutMatched=regionalNative.FileSpan(file,SteamLowViolenceNative.offset,SteamLowViolenceNative.bytes)&&
                regionalNative.Matches(SteamLowViolenceNativeSha256);
        }
        return ExeCheck::ValveLowViolence;
    }
    Digest native;
    for(const auto& span:SteamStableSpans){
        if(span.offset>bytes||span.bytes>bytes-span.offset||!native.FileSpan(file,span.offset,span.bytes))return ExeCheck::Native;
    }
    if(!native.Matches(SteamStableSha256))return ExeCheck::Native;
    // Keep the full resource tree, version, menus and assets. Only the audited
    // sixteen-byte Steam instance resource varies, and still needs Valve trust.
    Digest resources;const unsigned char zero[16]{};
    if(!resources.FileSpan(file,0x949A00,0xA011FC-0x949A00)||!resources.Add(zero,sizeof(zero))||
       !resources.FileSpan(file,0xA0120C,0xA01C00-0xA0120C)||!resources.Matches(SteamResourcesSha256))return ExeCheck::Resources;
    if(!bare)return ExeCheck::ValveFingerprint;
    // Trust-free comparison covers every file byte except the PE checksum.
    Digest payload;char hash[65]{};
    if(payload.Add(header,sizeof(header))&&payload.FileSpan(file,sizeof(header),bytes-sizeof(header))&&payload.Finish(hash)&&
       (!std::strcmp(hash,"6fa6f2802d234916ec2d0510ca991910c6f6c09ef1be79c1a472eb3a70167c21")||
        !std::strcmp(hash,"eae7bd1b6bd7f4db4a77fadab00b52afa22abf208b33a9d27ac65827b99be2e9")))return ExeCheck::UnsignedExact;
    return ExeCheck::Untrusted;
}
inline bool ValveSigned(const wchar_t* path,HANDLE file) {
    // System DLLs only, no additional redistributables or linker dependencies.
    // Release our module references after the one-time qualification: the
    // 32-bit game should not retain extra verification libraries unnecessarily.
    struct Library {HMODULE value;~Library(){if(value)FreeLibrary(value);}};
    Library trustLibrary{LoadLibraryExW(L"wintrust.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)};
    Library cryptLibrary{LoadLibraryExW(L"crypt32.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)};
    const auto trust=trustLibrary.value,crypt=cryptLibrary.value;
    if(!trust||!crypt)return false;
    const auto verify=reinterpret_cast<decltype(&WinVerifyTrust)>(GetProcAddress(trust,"WinVerifyTrust"));
    const auto dataFromState=reinterpret_cast<decltype(&WTHelperProvDataFromStateData)>(GetProcAddress(trust,"WTHelperProvDataFromStateData"));
    const auto signerFromChain=reinterpret_cast<decltype(&WTHelperGetProvSignerFromChain)>(GetProcAddress(trust,"WTHelperGetProvSignerFromChain"));
    const auto certName=reinterpret_cast<decltype(&CertGetNameStringW)>(GetProcAddress(crypt,"CertGetNameStringW"));
    if(!verify||!dataFromState||!signerFromChain||!certName)return false;
    GUID action=WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WINTRUST_FILE_INFO info{};info.cbStruct=sizeof(info);info.pcwszFilePath=path;info.hFile=file;
    WINTRUST_DATA state{};state.cbStruct=sizeof(state);state.dwUIChoice=WTD_UI_NONE;
    state.fdwRevocationChecks=WTD_REVOKE_NONE;state.dwUnionChoice=WTD_CHOICE_FILE;state.pFile=&info;
    state.dwStateAction=WTD_STATEACTION_VERIFY;
    state.dwProvFlags=WTD_CACHE_ONLY_URL_RETRIEVAL|WTD_REVOCATION_CHECK_NONE;
    const LONG status=verify(reinterpret_cast<HWND>(INVALID_HANDLE_VALUE),&action,&state);
    bool valid=false;
    if(status==ERROR_SUCCESS){
        const auto data=dataFromState(state.hWVTStateData);
        const auto signer=data?signerFromChain(data,0,FALSE,0):nullptr;
        if(signer&&signer->csCertChain&&signer->pasCertChain&&signer->pasCertChain[0].pCert){
            wchar_t organization[128]{};
            const DWORD length=certName(signer->pasCertChain[0].pCert,CERT_NAME_ATTR_TYPE,0,
                const_cast<char*>(szOID_ORGANIZATION_NAME),organization,128);
            valid=length>1&&length<=128&&!std::wcscmp(organization,L"Valve Corp.");
        }
    }
    state.dwStateAction=WTD_STATEACTION_CLOSE;verify(reinterpret_cast<HWND>(INVALID_HANDLE_VALUE),&action,&state);
    return valid;
}
// Bounded process-local cache is keyed by a freshly computed FULL raw hash.
// A replaced/edited same-path file cannot inherit an earlier classification.
inline std::mutex identityMutex;
inline ExecutableIdentity identityCache[8]{};
inline unsigned identityNext=0;
inline char confirmedDigest[65]{};
}
inline void ReadExecutableApproval(const wchar_t* launcherIni){
    wchar_t value[66]{};
    const DWORD count=GetPrivateProfileStringW(L"Launcher",L"ConfirmedExecutableSHA256",L"",value,66,launcherIni);
    auto& digest=GameProfileDetail::confirmedDigest;
    digest[0]=0;
    if(count!=64)return;
    for(unsigned i=0;i<64;++i){
        const wchar_t c=value[i];
        if(!((c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f'))){digest[0]=0;return;}
        digest[i]=static_cast<char>(c);
    }
    digest[64]=0;
}
inline bool InspectExecutable(const wchar_t* path,ExecutableIdentity& out) {
    out={};GameProfileDetail::File file(path);if(file.value==INVALID_HANDLE_VALUE)return false;
    LARGE_INTEGER size{};if(!GetFileSizeEx(file.value,&size)||size.QuadPart<0)return false;
    GameProfileDetail::Digest raw;
    if(!raw.FileSpan(file.value,0,static_cast<std::uint64_t>(size.QuadPart))||!raw.Finish(out.sha256))return false;
    if(!std::strcmp(out.sha256,kSupportedSha256)){out.edition=GameEdition::Gog;out.check=ExeCheck::Known;return true;}
    if(IsSupportedSteamSha256(out.sha256)){out.edition=GameEdition::Steam;out.check=ExeCheck::Known;return true;}
    {
        std::lock_guard<std::mutex> guard(GameProfileDetail::identityMutex);
        for(const auto& cached:GameProfileDetail::identityCache)
            if(cached.Supported()&&!std::strcmp(out.sha256,cached.sha256)){out=cached;return true;}
    }
    out.check=GameProfileDetail::SteamFingerprint(file.value,static_cast<std::uint64_t>(size.QuadPart),out.lowViolenceLayoutMatched);
    out.fingerprintMatched=out.check==ExeCheck::ValveFingerprint||out.CanConfirm();
    if(out.CanConfirm()){
        if(!std::strcmp(out.sha256,GameProfileDetail::confirmedDigest))out.edition=GameEdition::Steam;
        return true;
    }
    if(out.check!=ExeCheck::Format)out.valveSignatureValid=GameProfileDetail::ValveSigned(path,file.value);
    if(out.check==ExeCheck::ValveFingerprint&&out.valveSignatureValid){
        out.edition=GameEdition::Steam;std::lock_guard<std::mutex> guard(GameProfileDetail::identityMutex);
        GameProfileDetail::identityCache[GameProfileDetail::identityNext++%8]=out;
    }else if(out.check==ExeCheck::ValveFingerprint)out.check=ExeCheck::Untrusted;
    else if(out.check==ExeCheck::ValveLowViolence&&!out.valveSignatureValid){
        out.check=ExeCheck::Layout;out.lowViolenceLayoutMatched=false;
    }
    return true;
}
inline bool HashSupportedGameFile(const wchar_t* path,char raw[65],GameEdition* edition=nullptr) {
    ExecutableIdentity identity;const bool readable=InspectExecutable(path,identity);
    std::memcpy(raw,identity.sha256,sizeof(identity.sha256));if(edition)*edition=identity.edition;
    return readable&&identity.Supported();
}
inline bool IsSupportedSteamFile(const wchar_t* path) {
    ExecutableIdentity identity;return InspectExecutable(path,identity)&&identity.IsSteam();
}
