#include "../src/game_renderer.hpp"
#include <cstdio>
#include <cstdlib>
static unsigned checks=0;
static void Check(bool ok,const char* what){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s (%lu)\n",what,GetLastError());std::exit(1);}}
static void Write(const std::wstring& path,const char* text){LauncherSettings::Detail::Handle f(CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr));DWORD n=0;Check(f&&WriteFile(f.value,text,DWORD(strlen(text)),&n,nullptr)&&n==strlen(text),"fixture file");}
int wmain(int argc,wchar_t** argv){
    Check(argc==2,"package path");wchar_t temp[MAX_PATH];GetTempPathW(MAX_PATH,temp);
    const auto dir=std::wstring(temp)+L"KL2RendererFixture-"+std::to_wstring(GetCurrentProcessId());
    Check(CreateDirectoryW(dir.c_str(),nullptr),"isolated directory");
    const auto target=GameRenderer::Join(dir,L"d3d9.dll"),receipt=GameRenderer::Join(dir,L".kl2-vr-dxvk-owner");std::wstring error;
    using K=GameRenderer::Kind;
    Check(GameRenderer::Bundle(argv[1],error,K::DXVK)&&GameRenderer::Bundle(argv[1],error,K::D3D9On12),"pinned x86 bundles");
    Write(target,"foreign renderer");char before[65],after[65];Check(HashFile(target.c_str(),before),"foreign hash");
    Check(!GameRenderer::Switch(argv[1],dir,kSupportedSha256,K::DXVK,error),"foreign DLL refused");
    Check(GameRenderer::Switch(argv[1],dir,kSupportedSha256,K::Original,error),"Original preserves foreign DLL");
    Check(HashFile(target.c_str(),after)&&!strcmp(before,after)&&!GameRenderer::Exists(receipt),"foreign files untouched");
    Check(DeleteFileW(target.c_str()),"remove own fixture foreign DLL");
    Check(GameRenderer::Switch(argv[1],dir,kSupportedSha256,K::DXVK,error),"DXVK install");
    Check(GameRenderer::Hash(target,RendererIdentity::DXVKDllSha256),"installed DXVK hash");
    Check(GameRenderer::Switch(argv[1],dir,kSupportedSha256,K::D3D9On12,error),"On12 switch");
    Check(GameRenderer::Hash(target,RendererIdentity::On12DllSha256),"installed On12 hash");
    Check(GameRenderer::Switch(argv[1],dir,kSupportedSha256,K::Original,error)&&!GameRenderer::Exists(target),"owned Original restore");
    Write(target,"changed owned renderer");
    Check(!GameRenderer::Switch(argv[1],dir,kSupportedSha256,K::DXVK,error),"changed owned DLL refused");
    Check(DeleteFileW(target.c_str()),"remove changed fixture DLL");Write(receipt,"changed receipt");
    Check(!GameRenderer::Switch(argv[1],dir,kSupportedSha256,K::D3D9On12,error)&&!GameRenderer::Exists(target),"changed receipt refused");
    Check(DeleteFileW(receipt.c_str()),"remove fixture receipt");
    {
        LauncherSettings::Detail::Handle lock(CreateFileW(GameRenderer::Join(dir,L".kl2-vr-renderer-lock").c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_FLAG_DELETE_ON_CLOSE,nullptr));
        Check(bool(lock),"exclusive fixture lock");
        Check(!GameRenderer::Switch(argv[1],dir,kSupportedSha256,K::DXVK,error),"concurrent switch refused");
    }
    Check(!GameRenderer::Switch(dir,dir,kSupportedSha256,K::DXVK,error),"missing/corrupt bundle refused");
    Check(RemoveDirectoryW(dir.c_str()),"fixture directory empty");
    std::printf("KL2 renderer ownership: %u checks PASS; no game files modified.\n",checks);return 0;
}
