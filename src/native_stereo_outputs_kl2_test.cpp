#include "native_stereo_outputs_kl2.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

namespace {
unsigned checks=0;
void Check(bool success,const char* why){++checks;if(!success){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
void VerifyHudRetirement(){
    using namespace NativeStereoOutputsKL2;
    Pair pair;
    HANDLE drawing=CreateEventW(nullptr,TRUE,FALSE,nullptr),finishDraw=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    HANDLE resetStarted=CreateEventW(nullptr,TRUE,FALSE,nullptr),resetEnded=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    Check(drawing&&finishDraw&&resetStarted&&resetEnded,"cross-thread fixture events");
    unsigned outer=0,nested=0,stale=0;bool oldWindowDropped=false,completed=false;
    std::thread render([&](){
        // No D3D device is needed for the draw/reset ownership regression.
        // Arm the same window metadata as UsePresentedRight with no COM resources.
        {HudLock lock;activeHud=hudPair=&pair;localHudWindow=++hudWindow;}
        const auto result=Pair::DrawHud(nullptr,[&](){
            ++outer;const auto inner=Pair::DrawHud(nullptr,[&](){++nested;return S_OK;});
            SetEvent(drawing);return WaitForSingleObject(finishDraw,5000)==WAIT_OBJECT_0?inner:E_FAIL;
        });
        if(WaitForSingleObject(resetEnded,5000)==WAIT_OBJECT_0){
            completed=SUCCEEDED(result)&&SUCCEEDED(Pair::DrawHud(nullptr,[&](){++stale;return S_OK;}));
            oldWindowDropped=hudPair==nullptr;
        }
    });
    Check(WaitForSingleObject(drawing,5000)==WAIT_OBJECT_0,"nested HUD callback can reach the native draw");
    std::thread reset([&](){SetEvent(resetStarted);pair.Reset();
        // Reuse the same Pair on this thread while the render thread retains
        // the old TLS pointer and generation from the previous window.
        {HudLock lock;activeHud=hudPair=&pair;localHudWindow=++hudWindow;}
        SetEvent(resetEnded);
    });
    Check(WaitForSingleObject(resetStarted,5000)==WAIT_OBJECT_0&&WaitForSingleObject(resetEnded,30)==WAIT_TIMEOUT,
          "concurrent Reset waits for an active native HUD draw");
    SetEvent(finishDraw);render.join();reset.join();
    Check(completed&&oldWindowDropped&&outer==1&&nested==1&&stale==1,"retired TLS cannot use shader or target from a newer window; each native draw runs once");
    pair.Reset();CloseHandle(resetEnded);CloseHandle(resetStarted);CloseHandle(finishDraw);CloseHandle(drawing);
}
std::vector<D3DCOLOR> Read(IDirect3DDevice9* device,IDirect3DSurface9* source){
    D3DSURFACE_DESC desc{};Check(source&&SUCCEEDED(source->GetDesc(&desc)),"valid eye surface");
    IDirect3DSurface9* cpu=nullptr;
    Check(SUCCEEDED(device->CreateOffscreenPlainSurface(desc.Width,desc.Height,desc.Format,D3DPOOL_SYSTEMMEM,&cpu,nullptr)),"private test readback");
    Check(SUCCEEDED(device->GetRenderTargetData(source,cpu)),"read full resolved GPU image");
    D3DLOCKED_RECT lock{};Check(SUCCEEDED(cpu->LockRect(&lock,nullptr,D3DLOCK_READONLY)),"inspect captured pixels");
    std::vector<D3DCOLOR> result(desc.Width*desc.Height);
    for(unsigned y=0;y<desc.Height;++y){
        const auto row=reinterpret_cast<const D3DCOLOR*>(static_cast<const char*>(lock.pBits)+lock.Pitch*y);
        for(unsigned x=0;x<desc.Width;++x)result[y*desc.Width+x]=row[x];
    }
    cpu->UnlockRect();cpu->Release();return result;
}
void VerifyPresentedRight(IDirect3DDevice9* device,IDirect3DSurface9* back){
    using namespace NativeStereoOutputsKL2;
    Pair pair;const Key key{43,19,2};const D3DCOLOR eyeColour=0xff123456,gameColour=0xff123498;
    D3DSURFACE_DESC desc{};back->GetDesc(&desc);
    Check(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,eyeColour,1,0))&&pair.Capture(device,back,0,key,true),"retain the left with native sample count for HUD MRT");
    Check(pair.UsePresentedRight(device,back,key)&&pair.Matches(key)&&pair.Get(1)==back&&hudPair==&pair,"borrow the live right until actual Present");
    IDirect3DSurface9* colour=pair.Get(0);D3DSURFACE_DESC eye{};colour->GetDesc(&eye);
    Check(eye.MultiSampleType==desc.MultiSampleType&&eye.MultiSampleQuality==desc.MultiSampleQuality,"left and right can share one native HUD rasterization");
    Check(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,gameColour,1,0)),"later authored game colour stays on original right");
    IDirect3DSurface9* resolved=nullptr;Check(SUCCEEDED(device->CreateRenderTarget(64,64,desc.Format,D3DMULTISAMPLE_NONE,0,FALSE,&resolved,nullptr)),"private resolved readback target");
    for(unsigned i=0;i<2;++i){
        Check(SUCCEEDED(device->StretchRect(pair.Get(i),nullptr,resolved,nullptr,D3DTEXF_NONE))&&Read(device,resolved)[5]==(i?gameColour:eyeColour),"keep independent native pixels at matching sample count");
    }
    resolved->Release();
    pair.EndNativeHud();Check(!hudPair&&pair.Matches(key),"stop late-HUD mirroring before per-eye mod overlays");
    pair.Invalidate();Check(!pair.Get(1)&&!pair.Matches(key),"drop the borrowed backbuffer on Present");
    // ps_3_0 MAD oC0.xyz,c0,c0,c0; MOV oC0.w,c0.w; END
    DWORD program[18]={0xffff0300,0x04000004,0x80070800,0xa0e40000,0xa0e40000,0xa0e40000,0x02000001,0x80080800,0xa0ff0000,0xffff};
    Check(!HudOutput::DuplicateFinalColour(program,10,17)&&HudOutput::DuplicateFinalColour(program,10,18)&&program[10]==0x80070801&&program[15]==0x80080801,"duplicate only final RGB/alpha to colour 1 with bounds checks");
    IDirect3DPixelShader9* shader=nullptr;
    Check(SUCCEEDED(device->CreatePixelShader(program,&shader))&&shader,"native HAL accepts the dual colour exports");
    shader->Release();
}
void VerifyProjectedHud(IDirect3DDevice9* device,IDirect3DSurface9* back){
    using namespace NativeStereoOutputsKL2;
    Pair pair;const Key key{44,20,2};
    const auto okay=[](HRESULT result){return SUCCEEDED(result);};
    Check(okay(device->Clear(0,nullptr,D3DCLEAR_TARGET,0xff000011,1,0))&&pair.Capture(device,back,0,key,true),"capture the original left under the HUD");
    Check(okay(device->Clear(0,nullptr,D3DCLEAR_TARGET,0xff001100,1,0))&&pair.UsePresentedRight(device,back,key),"arm the original right under the HUD");
    // Add the current eye's clip-space offset. The shader/vertices and alpha
    // are otherwise identical across the two real rasterizations.
    const DWORD vsCode[]={0xFFFE0300,0x0200001F,0x80000000,0x900F0000,0x0200001F,0x80000000,0xE00F0000,
                          0x03000002,0xE00F0000,0x90E40000,0xA0E40000,0x0000FFFF};
    const DWORD psCode[]={0xFFFF0300,0x02000001,0x800F0800,0xA0E40000,0x0000FFFF};
    IDirect3DVertexShader9* vs=nullptr;IDirect3DPixelShader9* ps=nullptr;
    IDirect3DVertexDeclaration9* decl=nullptr;
    const D3DVERTEXELEMENT9 elements[]={{0,0,D3DDECLTYPE_FLOAT4,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},D3DDECL_END()};
    Check(okay(device->CreateVertexDeclaration(elements,&decl))&&okay(device->CreateVertexShader(vsCode,&vs))&&
          okay(device->CreatePixelShader(psCode,&ps)),"original HUD geometry and shaders");
    const D3DVIEWPORT9 viewport{4,4,56,56,0,1}; const RECT rightRect{34,18,60,45},leftRect{4,18,30,45};
    const float colour[4]={1,0,0,.5f},right[16]={.5f},quad[4][4]={
        {-.2f,-.2f,.5f,1},{.2f,-.2f,.5f,1},{-.2f,.2f,.5f,1},{.2f,.2f,.5f,1}};
    HudProjection plan;plan.leftRows[0]=-.5f;plan.rightRows=right;plan.leftScissor=&leftRect;
    Check(okay(device->BeginScene())&&okay(device->SetVertexDeclaration(decl))&&okay(device->SetVertexShader(vs))&&
          okay(device->SetPixelShader(ps))&&okay(device->SetPixelShaderConstantF(0,colour,1))&&
          okay(device->SetViewport(&viewport))&&okay(device->SetScissorRect(&rightRect))&&okay(device->SetVertexShaderConstantF(0,right,4))&&
          okay(device->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE))&&okay(device->SetRenderState(D3DRS_ZENABLE,D3DZB_FALSE))&&
          okay(device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE))&&okay(device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE))&&
          okay(device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA))&&okay(device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA)),
          "apply native HUD viewport, scissor and alpha blend");
    unsigned calls=0;const auto before=projectedHudDraws.load();
    {
        const HudProjectionScope stereo(&plan);
        Check(okay(Pair::DrawHud(device,[&](){++calls;return device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(quad[0]));}))&&
              calls==2&&projectedHudDraws.load()==before+1,"rasterize each actual eye once");
        Check(okay(device->SetRenderState(D3DRS_ZENABLE,D3DZB_TRUE))&&okay(device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESS)),
              "arm an unsafe depth-tested stock draw");
        Check(okay(Pair::DrawHud(device,[&](){++calls;return S_OK;}))&&calls==3,"depth-tested draw stays on the original path");
    }
    D3DVIEWPORT9 actual{};RECT scissor{};float constants[16]{};IDirect3DSurface9* bound=nullptr;
    Check(okay(device->GetRenderTarget(0,&bound))&&bound==back&&okay(device->GetViewport(&actual))&&
          okay(device->GetScissorRect(&scissor))&&okay(device->GetVertexShaderConstantF(0,constants,4))&&
          !std::memcmp(&viewport,&actual,sizeof viewport)&&EqualRect(&scissor,&rightRect)&&!std::memcmp(right,constants,sizeof right),
          "restore the right viewport, scissor, target and shader constants");
    bound->Release();
    Check(okay(device->EndScene()),"finish native alpha HUD");
    D3DSURFACE_DESC desc{};back->GetDesc(&desc);IDirect3DSurface9* resolved=nullptr;
    Check(okay(device->CreateRenderTarget(64,64,desc.Format,D3DMULTISAMPLE_NONE,0,FALSE,&resolved,nullptr)),"resolved HUD fixture target");
    for(unsigned eye=0;eye<2;++eye){
        Check(okay(device->StretchRect(pair.Get(eye),nullptr,resolved,nullptr,D3DTEXF_NONE)),"resolve each eye after rasterizing its HUD");
        const auto pixels=Read(device,resolved);
        const unsigned x=eye?46:18, other=eye?18:46;
        const auto red=(pixels[32*64+x]>>16)&255;
        Check(red>=126&&red<=129&&(pixels[32*64+other]&0x00ffffff)==(eye?0x1100u:0x11u),
              "glyph alpha and horizontal position are independent for both eyes");
    }
    resolved->Release();pair.Reset();device->SetVertexShader(nullptr);device->SetPixelShader(nullptr);
    device->SetVertexDeclaration(nullptr);decl->Release();ps->Release();vs->Release();
}
void Verify(IDirect3DDevice9* device,D3DPRESENT_PARAMETERS& parameters){
    using namespace NativeStereoOutputsKL2;
    Pair pair;const Key key{13,42,8};
    IDirect3DSurface9* back=nullptr;Check(SUCCEEDED(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&back)),"real current backbuffer");
    constexpr D3DCOLOR world=0xff13579b,object=0xff2468ac,worldHud=0xffaa5522,nextFrame=0xffaabbdd;
    Check(SUCCEEDED(device->BeginScene()),"start native scene");
    for(unsigned eye=0;eye<2;++eye){
        const LONG x=eye?28:20;
        D3DRECT box{x,9,x+12,21};
        Check(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,world,1,0))&&
              SUCCEEDED(device->Clear(1,&box,D3DCLEAR_TARGET,object,1,0)),"render offset geometry for each native view");
        Check(pair.Capture(device,back,eye,key),"capture before next view while native BeginScene is open");
        Check(pair.Matches(key)==(eye==1),"publish only a complete source tick");
    }
    Check(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,nextFrame,1,0)),"later game draws overwrite original backbuffer");
    // Per-eye overlay at the respective projection, after both source renders.
    for(unsigned eye=0;eye<2;++eye){
        const LONG x=eye?16:10;D3DRECT box{x,2,x+4,5};
        Check(SUCCEEDED(device->SetRenderTarget(0,pair.Get(eye)))&&SUCCEEDED(device->Clear(1,&box,D3DCLEAR_TARGET,worldHud,1,0)),
              "overlay can render separately into each resolved eye");
    }
    Check(SUCCEEDED(device->SetRenderTarget(0,back))&&SUCCEEDED(device->EndScene())&&
          SUCCEEDED(device->Present(nullptr,nullptr,nullptr,nullptr)),"native scene and Present survive both snapshots");
    for(unsigned eye=0;eye<2;++eye){
        const auto image=Read(device,pair.Get(eye));const unsigned bgX=eye?28:20,hudX=eye?16:10;
        for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x){
            const auto expected=x>=bgX&&x<bgX+12&&y>=9&&y<21?object:
                x>=hudX&&x<hudX+4&&y>=2&&y<5?worldHud:world;
            Check(image[y*64+x]==expected,"captured world and overlay retain their original eye pixels");
        }
    }
    pair.Invalidate();Check(!pair.Matches(key)&&!pair.Get(0)&&!pair.Capture(device,back,1,key),"cannot reuse an orphaned right eye");
    Check(pair.Capture(device,back,0,key)&&!pair.Capture(device,back,1,{13,43,8}),"reject eyes spanning different Presents");
    Check(pair.Capture(device,back,0,key)&&!pair.Capture(device,back,1,{14,42,8}),"reject eyes from different simulation ticks");
    Check(pair.Capture(device,back,0,key)&&!pair.Capture(device,back,1,{13,42,9}),"reject eyes crossing a generation");
    VerifyPresentedRight(device,back);
    VerifyProjectedHud(device,back);
    pair.Reset();back->Release();Check(SUCCEEDED(device->Reset(&parameters)),"native Reset releases both default-pool snapshots");
}
}
int main(int argc,char** argv){
    VerifyHudRetirement();
    if(argc==2&&!std::strcmp(argv[1],"--hud-lifetime")){std::printf("%u render/reset checks PASS.\n",checks);return 0;}
    HWND window=CreateWindowW(L"STATIC",L"KL2 native stereo output test",WS_POPUP,0,0,64,64,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    IDirect3D9* api=Direct3DCreate9(D3D_SDK_VERSION);Check(window&&api,"private HAL");
    for(const auto samples:{D3DMULTISAMPLE_NONE,D3DMULTISAMPLE_4_SAMPLES}){
        if(FAILED(api->CheckDeviceMultiSampleType(0,D3DDEVTYPE_HAL,D3DFMT_A8R8G8B8,TRUE,samples,nullptr))){
            std::printf("MSAA type %u unsupported on this HAL.\n",unsigned(samples));continue;
        }
        D3DPRESENT_PARAMETERS p{};p.Windowed=TRUE;p.SwapEffect=D3DSWAPEFFECT_DISCARD;p.hDeviceWindow=window;
        p.BackBufferWidth=p.BackBufferHeight=64;p.BackBufferFormat=D3DFMT_A8R8G8B8;p.MultiSampleType=samples;
        IDirect3DDevice9* device=nullptr;Check(SUCCEEDED(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING,&p,&device)),"real HAL device");
        Verify(device,p);device->Release();std::printf("MSAA type %u verified.\n",unsigned(samples));
    }
    api->Release();DestroyWindow(window);std::printf("%u stereo output checks PASS.\n",checks);return 0;
}
