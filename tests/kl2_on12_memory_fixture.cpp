#include "renderers/on12_memory_policy.hpp"
#include "d3d9_on12_api.hpp"
#include <cstdio>
unsigned checks=0,failed=0;
void Check(bool value,const char* name){++checks;if(!value){++failed;std::printf("FAIL: %s\n",name);}}
int main(int argc,char** argv){
    using namespace On12Memory;
    const Compat a{0x1234,23,45,MAXDWORD,789,MAXDWORD,1};
    const auto b=Clamp(a);
    Check(b.uploadBytes==UploadLimit&&b.trimFences==5,"bound upload batch and idle pool lifetime");
    Check(b.shaderMask==a.shaderMask&&b.psoSize==a.psoSize&&b.psoAge==a.psoAge&&
        b.srvSize==a.srvSize&&b.disableIntzFix==a.disableIntzFix,"preserve unrelated native compatibility flags");
    const Compat strict{3,0,0,1024,7,4,0};const auto c=Clamp(strict);
    Check(!std::memcmp(&c,&strict,sizeof(c)),"preserve stricter app compatibility limits");
    Check(!Validate(nullptr,nullptr),"unknown interface is refused");
    const auto module=LoadLibraryExW(L"d3d9on12.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto* setter=module?reinterpret_cast<void*>(GetProcAddress(module,"SetAppCompatData")):nullptr;
    auto* data=Validate(module,setter);
    Check(data!=nullptr,"stock Windows x86 setter matches complete seven-DWORD ABI");
    if(data){
        const Compat saved=*data;
        Check(Install(),"install process-local setter filter before device creation");
        if(original){
            Check(data->uploadBytes<=UploadLimit&&data->trimFences<=TrimLimit,"current defaults bounded immediately");
            SetLastError(0x12345678);reinterpret_cast<Setter>(setter)(&a);
            Check(GetLastError()==0x12345678,"filter preserves caller last error");
            Check(!std::memcmp(data,&b,sizeof(b)),"actual stock setter receives clamped data after runtime update");
            reinterpret_cast<Setter>(setter)(&strict);
            Check(!std::memcmp(data,&strict,sizeof(strict)),"later native updates retain all unrelated fields");
            MH_DisableHook(target);MH_RemoveHook(target);reinterpret_cast<Setter>(setter)(&saved);
            Check(!std::memcmp(data,&saved,sizeof(saved)),"fixture restores only its own process state");
        }
    }
    if(argc>=2){
        const auto proxy=LoadLibraryA(argv[1]);
        const auto factory=proxy?reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(GetProcAddress(proxy,"Direct3DCreate9")):nullptr;
        auto* d3d=factory?factory(D3D_SDK_VERSION):nullptr;
        Check(d3d!=nullptr,"owned proxy creates a real D3D9On12 factory");
        const auto window=CreateWindowExW(0,L"STATIC",L"KL2 isolated On12 fixture",WS_POPUP,0,0,64,64,nullptr,nullptr,nullptr,nullptr);
        D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.hDeviceWindow=window;
        pp.BackBufferWidth=pp.BackBufferHeight=64;pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
        IDirect3DDevice9* device=nullptr;
        auto created=d3d?d3d->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED,&pp,&device):E_FAIL;
        if(FAILED(created)){
            std::printf("classic On12 HAL=%08lx; trying windowed Ex HAL\n",(unsigned long)created);
            const auto createEx=reinterpret_cast<HRESULT(WINAPI*)(UINT,IDirect3D9Ex**)>(GetProcAddress(proxy,"Direct3DCreate9Ex"));
            IDirect3D9Ex* extended=nullptr;IDirect3DDevice9Ex* exDevice=nullptr;
            if(createEx&&SUCCEEDED(createEx(D3D_SDK_VERSION,&extended))&&extended){
                created=extended->CreateDeviceEx(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED|D3DCREATE_NOWINDOWCHANGES,&pp,nullptr,&exDevice);
                device=exDevice;extended->Release();
            }
        }
        Check(SUCCEEDED(created)&&device,
            "real HAL device created after runtime compatibility initialization");
        Device9On12* on12=nullptr;
        Check(device&&SUCCEEDED(device->QueryInterface(iid9on12,reinterpret_cast<void**>(&on12))),"device is D3D9On12, not silent Original fallback");
        if(argc>=3&&argv[2][0]=='1')Check(data&&data->uploadBytes<=UploadLimit&&data->trimFences==5,
            "optional research policy survives actual native factory and HAL device creation");
        else Check(Validate(module,setter)==data,"default selector preserves stock compatibility setter and native batching");
        if(on12)on12->Release();if(device)device->Release();if(d3d)d3d->Release();if(window)DestroyWindow(window);
        // The loaded proxy owns a lifetime hook. Keep it mapped until process exit.
    }
    std::printf("On12 process memory policy: %u checks, %u failures\n",checks,failed);
    return failed?1:0;
}
