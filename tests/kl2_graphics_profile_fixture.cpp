#include "../src/graphics_profile.hpp"
#include "../src/native_resolution_settings.hpp"
#include <cstdio>
static unsigned checks=0;
static void Check(bool ok,const char* text){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s (%lu)\n",text,GetLastError());std::exit(1);}}
static bool Same(const GraphicsProfile::Values& a,const GraphicsProfile::Values& b){for(unsigned i=0;i<a.size();++i)if(a[i].present!=b[i].present||(a[i].present&&a[i].value!=b[i].value))return false;return true;}
static void ForceImmediateChecks(const std::wstring& directory,const std::wstring& registry,const GraphicsProfile::Values& original){
    using namespace GraphicsProfile;std::wstring error;Values got{};
    const auto backup=GameRenderer::Join(directory,L"force-original.ini");
    {Registry key;const wchar_t custom[]=L"preserve custom renderer setting";
        Check(RegOpenKeyExW(HKEY_CURRENT_USER,registry.c_str(),0,KEY_SET_VALUE|KEY_WOW64_32KEY,&key.key)==ERROR_SUCCESS&&
            RegSetValueExW(key.key,L"FixtureCustomRenderer",0,REG_SZ,reinterpret_cast<const BYTE*>(custom),sizeof(custom))==ERROR_SUCCESS,
            "create unrelated custom setting in isolated key");}
    Check(Apply(registry.c_str(),directory,backup,Kind::Keep,{},error,false)&&!GameRenderer::Exists(backup),"ForceImmediate0 Keep does not create a backup");
    Check(Read(registry.c_str(),got,error)&&Same(got,original),"ForceImmediate0 Keep preserves every existing setting");
    for(unsigned variant=0;variant<3;++variant){
        auto before=original;before[VSyncIndex]={variant==2?1u:0u,variant!=0};
        Check(Write(registry.c_str(),before,error),"isolated absent/zero/one VSync setup");
        Check(Apply(registry.c_str(),directory,backup,Kind::Keep,{},error,true),"ForceImmediate1 Keep applies before launch without a resolution profile");
        auto expected=before;expected[VSyncIndex]={0,true};
        Check(Read(registry.c_str(),got,error)&&Same(got,expected),"only native VSync changes; resolution/refresh/effects/absent fields retain exact values");
        char first[65],again[65];Check(HashFile(backup.c_str(),first),"forced Keep preserves durable original backup");
        unsigned writes=0;
        Check(ApplyWithWriter(registry.c_str(),directory,backup,Kind::Keep,{},error,true,
            [&](const Values&,std::wstring&){++writes;return false;})&&writes==0,"already-zero Keep performs no registry writes");
        Check(HashFile(backup.c_str(),again)&&!strcmp(first,again),"repeated forced Keep never replaces the original backup");
        Check(Apply(registry.c_str(),directory,backup,Kind::Restore,{},error,true),"explicit Restore ignores ForceImmediate override");
        Check(Read(registry.c_str(),got,error)&&Same(got,before),"Restore restores absent/zero/one VSync and all original graphics fields exactly");
        Check(DeleteFileW(backup.c_str()),"remove only isolated force backup");
    }
    Check(Write(registry.c_str(),original,error),"restore fixture before fault tests");
    const auto missingKey=registry+L"-Missing";const auto missingBackup=GameRenderer::Join(directory,L"force-missing.ini");
    Check(Apply(missingKey.c_str(),directory,missingBackup,Kind::Keep,{},error,false)&&!GameRenderer::Exists(missingBackup),"disabled Keep leaves a missing registry key and missing backup untouched");
    {Registry key;Check(RegOpenKeyExW(HKEY_CURRENT_USER,missingKey.c_str(),0,KEY_QUERY_VALUE|KEY_WOW64_32KEY,&key.key)==ERROR_FILE_NOT_FOUND,"disabled Keep did not create a registry key");}
    Check(Apply(missingKey.c_str(),directory,missingBackup,Kind::Keep,{},error,true),"forced Keep can create only the missing native VSync setting");
    Values onlyVSync{};onlyVSync[VSyncIndex]={0,true};
    Check(Read(missingKey.c_str(),got,error)&&Same(got,onlyVSync),"missing-key force operation invents no display modes/effects/refresh");
    Check(Apply(missingKey.c_str(),directory,missingBackup,Kind::Restore,{},error,true)&&Read(missingKey.c_str(),got,error)&&Same(got,Values{}),"Restore removes every originally absent graphics value including VSync");
    Check(DeleteFileW(missingBackup.c_str())&&RegDeleteKeyExW(HKEY_CURRENT_USER,missingKey.c_str(),KEY_WOW64_32KEY,0)==ERROR_SUCCESS,"remove only missing-key fixture data");
    unsigned writes=0;
    const auto unavailable=GameRenderer::Join(directory,L"missing-parent\\force.ini");
    Check(!ApplyWithWriter(registry.c_str(),directory,unavailable,Kind::Keep,{},error,true,
        [&](const Values&,std::wstring&){++writes;return true;})&&writes==0,"failed original-backup creation prevents the first registry mutation");
    Check(Read(registry.c_str(),got,error)&&Same(got,original),"backup failure leaves original settings untouched");
    {Registry key;const wchar_t invalid[]=L"unknown native VSync type";
        Check(RegOpenKeyExW(HKEY_CURRENT_USER,registry.c_str(),0,KEY_SET_VALUE|KEY_QUERY_VALUE|KEY_WOW64_32KEY,&key.key)==ERROR_SUCCESS&&
            RegSetValueExW(key.key,L"VSync",0,REG_SZ,reinterpret_cast<const BYTE*>(invalid),sizeof(invalid))==ERROR_SUCCESS,"simulate unsupported native VSync registry type");
        Check(!Apply(registry.c_str(),directory,backup,Kind::Keep,{},error,true)&&!GameRenderer::Exists(backup),"unknown VSync type aborts before backup/mutation");
        DWORD type=0,size=sizeof(invalid);wchar_t value[64]{};
        Check(RegQueryValueExW(key.key,L"VSync",nullptr,&type,reinterpret_cast<BYTE*>(value),&size)==ERROR_SUCCESS&&type==REG_SZ&&!wcscmp(value,invalid),"unknown VSync native value is preserved exactly");
    }
    Check(WriteVSync(registry.c_str(),original[VSyncIndex],error),"restore only isolated VSync type after rejection");
    Check(Apply(registry.c_str(),directory,backup,Kind::Keep,{},error,true)&&Write(registry.c_str(),original,error),"prepare an owned backup for identity/fault tests");
    Check(WritePrivateProfileStringW(L"Identity",L"Directory",L"C:\\not-this-game",backup.c_str()),"change isolated force backup directory identity");
    Check(!Apply(registry.c_str(),directory,backup,Kind::Keep,{},error,true)&&Read(registry.c_str(),got,error)&&Same(got,original),"forced Keep cannot bypass foreign backup identity");
    Check(WritePrivateProfileStringW(L"Identity",L"Directory",Directory(directory).c_str(),backup.c_str())&&
        WritePrivateProfileStringW(L"Identity",L"ExeSHA256",L"invalid",backup.c_str()),"change isolated force backup executable identity");
    Check(!Apply(registry.c_str(),directory,backup,Kind::Keep,{},error,true)&&Read(registry.c_str(),got,error)&&Same(got,original),"foreign executable backup blocks forced Keep without mutation");
    Check(WritePrivateProfileStringW(L"Identity",L"ExeSHA256",LauncherSettings::Detail::Wide(kSupportedSha256).c_str(),backup.c_str()),"restore fixture backup identity");
    writes=0;error.clear();
    Check(!ApplyWithWriter(registry.c_str(),directory,backup,Kind::Keep,{},error,true,
        [&](const Values& values,std::wstring& failure){++writes;
            if(!WriteVSync(registry.c_str(),values[VSyncIndex],failure))return false;
            if(writes==1){failure=L"fixture failure after native registry mutation";return false;}return true;}),"injected write failure returns failure after actual isolated registry mutation");
    Check(writes==2&&Read(registry.c_str(),got,error)&&Same(got,original),"failed force transaction rolls native VSync back and preserves all other fields");
    writes=0;error.clear();
    Check(!ApplyWithWriter(registry.c_str(),directory,backup,Kind::Keep,{},error,true,
        [&](const Values& values,std::wstring& failure){++writes;
            if(writes==1){Check(WriteVSync(registry.c_str(),values[VSyncIndex],failure),"simulate first native write before rollback failure");failure=L"first failure";return false;}
            failure=L"fixture rollback failure";return false;})&&error.find(L"also failed")!=std::wstring::npos,
        "rollback failure is explicit and never reported as a successful launch transaction");
    Check(Write(registry.c_str(),original,error),"restore isolated registry after injected rollback failure");
    {Registry key;wchar_t value[64]{};DWORD type=0,size=sizeof(value);
        Check(RegOpenKeyExW(HKEY_CURRENT_USER,registry.c_str(),0,KEY_QUERY_VALUE|KEY_WOW64_32KEY,&key.key)==ERROR_SUCCESS&&
            RegQueryValueExW(key.key,L"FixtureCustomRenderer",nullptr,&type,reinterpret_cast<BYTE*>(value),&size)==ERROR_SUCCESS&&
            type==REG_SZ&&!wcscmp(value,L"preserve custom renderer setting"),"unrelated custom registry values survive force, restore and rollback unchanged");}
    Check(DeleteFileW(backup.c_str()),"remove only owned force fixture backup");
}
int wmain(){
    using namespace GraphicsProfile;wchar_t temp[MAX_PATH];GetTempPathW(MAX_PATH,temp);
    const auto directory=std::wstring(temp)+L"KL2GraphicsFixture-"+std::to_wstring(GetCurrentProcessId());
    const auto registry=L"Software\\KL2GraphicsFixture-"+std::to_wstring(GetCurrentProcessId());
    Check(CreateDirectoryW(directory.c_str(),nullptr),"isolated backup directory");Registry existing;
    Check(RegOpenKeyExW(HKEY_CURRENT_USER,registry.c_str(),0,KEY_READ|KEY_WOW64_32KEY,&existing.key)==ERROR_FILE_NOT_FOUND,"isolated registry key initially absent");
    const auto backup=GameRenderer::Join(directory,L"original.ini");std::wstring error;
    Values original{};for(unsigned i=0;i<original.size();++i)original[i]={DWORD(80+i),i%3!=0};
    Check(Write(registry.c_str(),original,error),"populate isolated original values");Values got{};Check(Read(registry.c_str(),got,error)&&Same(got,original),"original including absent values");
    const Mode mode{45,1600,900,60};
    Check(Apply(registry.c_str(),directory,backup,Kind::Balanced,mode,error),"balanced profile transaction");
    Check(Read(registry.c_str(),got,error)&&Same(got,Plan(Kind::Balanced,original,mode)),"real resolution, no MSAA/SSAO and one backbuffer preference");
    char first[65],after[65];Check(HashFile(backup.c_str(),first),"backup hash");
    Check(Apply(registry.c_str(),directory,backup,Kind::Quality,{57,1920,1080,60},error),"switch to quality");
    Check(HashFile(backup.c_str(),after)&&!strcmp(first,after),"original backup remains immutable across profile switches");
    Check(Apply(registry.c_str(),directory,backup,Kind::Restore,{},error),"restore original");
    Check(Read(registry.c_str(),got,error)&&Same(got,original),"restore exact DWORDs and delete originally absent fields");
    Check(Apply(registry.c_str(),directory,backup,Kind::Keep,{},error),"Keep is a no-op");
    Check(!Apply(registry.c_str(),directory+L"-foreign",backup,Kind::Fast,mode,error),"foreign backup directory rejected");
    Check(Read(registry.c_str(),got,error)&&Same(got,original),"failed ownership validation leaves registry unchanged");
    Check(WritePrivateProfileStringW(L"Original",L"DisplayWidth",L"4294967296",backup.c_str()),"corrupt isolated backup");
    Check(!Apply(registry.c_str(),directory,backup,Kind::Restore,{},error),"overflow in backup rejected");
    Check(Read(registry.c_str(),got,error)&&Same(got,original),"invalid backup does not partially restore");
    Check(DeleteFileW(backup.c_str()),"remove only fixture backup");
    Check(!Apply(registry.c_str(),directory,backup,Kind::Restore,{},error),"missing original backup cannot invent settings");
    ForceImmediateChecks(directory,registry,original);
    const auto sharpBackup=GameRenderer::Join(directory,L"sharp.ini");GraphicsProfile::Value sharp;
    Check(NativeResolutionSettings::Write(registry.c_str(),{0,true},error),"simulate game's low-resolution default");
    Check(NativeResolutionSettings::Apply(registry.c_str(),directory,sharpBackup,true,error),"enable full scene resolution");
    Check(NativeResolutionSettings::Read(registry.c_str(),sharp,error)&&sharp.present&&sharp.value==1,"SharpGraphics enabled");
    Check(HashFile(sharpBackup.c_str(),first),"original sharp backup hash");
    Check(NativeResolutionSettings::Apply(registry.c_str(),directory,sharpBackup,true,error)&&HashFile(sharpBackup.c_str(),after)&&!strcmp(first,after),"repeated launch preserves original sharp setting");
    Check(!NativeResolutionSettings::Apply(registry.c_str(),directory+L"-foreign",sharpBackup,false,error),"foreign sharp backup rejected");
    Check(NativeResolutionSettings::Read(registry.c_str(),sharp,error)&&sharp.value==1,"foreign sharp restore leaves setting untouched");
    Check(NativeResolutionSettings::Apply(registry.c_str(),directory,sharpBackup,false,error),"disable restores native original");
    Check(NativeResolutionSettings::Read(registry.c_str(),sharp,error)&&sharp.present&&sharp.value==0,"original zero restored exactly");
    Check(Read(registry.c_str(),got,error)&&Same(got,original),"sharp toggle preserves all resolution and quality fields");
    Check(WritePrivateProfileStringW(L"Original",L"SharpGraphics",L"4294967296",sharpBackup.c_str()),"corrupt sharp backup");
    Check(!NativeResolutionSettings::Apply(registry.c_str(),directory,sharpBackup,true,error),"sharp overflow rejected");
    Check(DeleteFileW(sharpBackup.c_str()),"remove isolated sharp backup");
    Check(NativeResolutionSettings::Write(registry.c_str(),{},error),"simulate absent native setting");
    Check(NativeResolutionSettings::Apply(registry.c_str(),directory,sharpBackup,true,error)&&NativeResolutionSettings::Apply(registry.c_str(),directory,sharpBackup,false,error),"absent setting enable and restore");
    Check(NativeResolutionSettings::Read(registry.c_str(),sharp,error)&&!sharp.present,"restore deletes originally absent SharpGraphics");
    Check(DeleteFileW(sharpBackup.c_str()),"remove absent-setting backup");
    Check(NativeResolutionSettings::Apply(registry.c_str(),directory,sharpBackup,false,error)&&!GameRenderer::Exists(sharpBackup),"disabled with no backup is a no-op");
    // Shared native profiles still retain exact-file backup ownership: even
    // the other Steam variant cannot restore this executable's backup.
    for(const char* hash:{kSupportedSha256,kSupportedSteamSha256,kSupportedSteamVariantSha256}){
        const char* other=hash==kSupportedSteamSha256?kSupportedSteamVariantSha256:kSupportedSteamSha256;
        Check(Apply(registry.c_str(),directory,backup,Kind::Keep,{},error,true,hash),"edition-specific graphics backup created");
        Check(!Apply(registry.c_str(),directory,backup,Kind::Restore,{},error,false,other),"other edition cannot restore this graphics backup");
        Check(Apply(registry.c_str(),directory,backup,Kind::Restore,{},error,false,hash),"same edition can restore its graphics backup");
        Check(DeleteFileW(backup.c_str()),"remove edition graphics fixture backup");
        Check(NativeResolutionSettings::Apply(registry.c_str(),directory,sharpBackup,true,error,hash),"edition-specific resolution backup created");
        Check(!NativeResolutionSettings::Apply(registry.c_str(),directory,sharpBackup,false,error,other),"other edition cannot restore this resolution backup");
        Check(NativeResolutionSettings::Apply(registry.c_str(),directory,sharpBackup,false,error,hash),"same edition can restore its resolution backup");
        Check(DeleteFileW(sharpBackup.c_str()),"remove edition resolution fixture backup");
    }
    Check(RegDeleteKeyExW(HKEY_CURRENT_USER,registry.c_str(),KEY_WOW64_32KEY,0)==ERROR_SUCCESS,"remove only isolated fixture key");
    Check(RemoveDirectoryW(directory.c_str()),"fixture directory empty");
    std::printf("KL2 graphics profiles: %u checks PASS; real game registry untouched.\n",checks);return 0;
}
