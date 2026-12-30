#pragma once
#include <d3d9.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace NativeStereoOutputsKL2 {
struct HudProjection {
    float leftRows[16]{};
    const float* rightRows=nullptr;
    const RECT* leftScissor=nullptr;
};
inline thread_local const HudProjection* hudProjection=nullptr;
class HudProjectionScope {
    const HudProjection* previous=hudProjection;
public:
    explicit HudProjectionScope(const HudProjection* next){hudProjection=next;}
    ~HudProjectionScope(){hudProjection=previous;}
    HudProjectionScope(const HudProjectionScope&)=delete;
    HudProjectionScope& operator=(const HudProjectionScope&)=delete;
};
inline std::atomic<std::uint64_t> projectedHudDraws{0},projectedHudFailures{0};

class HudOutput {
    IDirect3DPixelShader9* source=nullptr;
    IDirect3DPixelShader9* dual=nullptr;
    bool supported=false;
    template<class Draw> bool DrawProjected(IDirect3DDevice9* device,IDirect3DSurface9* left,
            IDirect3DSurface9* right,const HudProjection& plan,Draw draw,HRESULT& result){
        // This branch is only entered by the native HUD projection hook.
        // Keep the installed shaders, blending, atlas and geometry. Issue the
        // additional rasterization at D3D, outside the engine's UI submission.
        DWORD z=0,write=0,function=0,stencil=0;
        if(FAILED(device->GetRenderState(D3DRS_ZENABLE,&z))||
           FAILED(device->GetRenderState(D3DRS_ZWRITEENABLE,&write))||
           FAILED(device->GetRenderState(D3DRS_ZFUNC,&function))||
           FAILED(device->GetRenderState(D3DRS_STENCILENABLE,&stencil))||
           stencil||(z!=D3DZB_FALSE&&(write||function!=D3DCMP_ALWAYS)))return false;
        IDirect3DSurface9* extra=nullptr;const auto slot=device->GetRenderTarget(1,&extra);
        if(extra){extra->Release();return false;}
        D3DVIEWPORT9 viewport{};RECT scissor{};
        if((FAILED(slot)&&slot!=D3DERR_NOTFOUND)||FAILED(device->GetViewport(&viewport))||
           FAILED(device->GetScissorRect(&scissor))||FAILED(device->SetRenderTarget(0,left)))return false;
        const bool installed=SUCCEEDED(device->SetViewport(&viewport))&&
            SUCCEEDED(device->SetScissorRect(plan.leftScissor?plan.leftScissor:&scissor))&&
            SUCCEEDED(device->SetVertexShaderConstantF(0,plan.leftRows,4));
        const auto leftResult=installed?draw():E_FAIL;
        const auto targetRestored=device->SetRenderTarget(0,right);
        const auto viewportRestored=device->SetViewport(&viewport);
        const auto scissorRestored=device->SetScissorRect(&scissor);
        const auto constantsRestored=device->SetVertexShaderConstantF(0,plan.rightRows,4);
        if(FAILED(targetRestored)||FAILED(viewportRestored)||FAILED(scissorRestored)||FAILED(constantsRestored)){
            ++projectedHudFailures;result=D3DERR_INVALIDCALL;return true;
        }
        if(FAILED(leftResult))return false;
        result=draw();
        if(SUCCEEDED(result))++projectedHudDraws;else ++projectedHudFailures;
        return true;
    }
    bool Variant(IDirect3DDevice9* device,IDirect3DPixelShader9* shader){
        if(source==shader)return dual!=nullptr;
        if(source)source->Release();if(dual)dual->Release();dual=nullptr;source=shader;source->AddRef();
        // The native translucent UI shader was observed in the game's 0x60
        // backbuffer pass. Its final two instructions write RGB then alpha.
        std::array<DWORD,548/4+8> words{};UINT bytes=0;
        if(FAILED(shader->GetFunction(nullptr,&bytes))||bytes!=548||FAILED(shader->GetFunction(words.data(),&bytes)))return false;
        std::uint64_t hash=14695981039346656037ull;const auto* data=reinterpret_cast<const BYTE*>(words.data());
        for(unsigned i=0;i<bytes;++i)hash=(hash^data[i])*1099511628211ull;
        if(hash!=0x2523d84f2a20de99ull)return false;
        const auto count=bytes/sizeof(DWORD);
        if(!DuplicateFinalColour(words.data(),count,words.size()))return false;
        return SUCCEEDED(device->CreatePixelShader(words.data(),&dual));
    }
public:
    // Preserve the original colour calculation and its shader inputs. The
    // same MAD/MOV instructions export exactly the same colour to target 1.
    static bool DuplicateFinalColour(DWORD* words,std::size_t count,std::size_t capacity){
        if(count<10||capacity<count+8||words[0]!=0xffff0300||words[count-1]!=D3DSIO_END)return false;
        auto* op=words+count-9;
        if(op[0]!=0x04000004||op[1]!=0x80070800||op[5]!=0x02000001||op[6]!=0x80080800)return false;
        std::memcpy(words+count-1,op,8*sizeof(DWORD));
        words[count]=0x80070801;words[count+5]=0x80080801;words[count+7]=D3DSIO_END;
        return true;
    }
    void Prepare(IDirect3DDevice9* device){
        D3DCAPS9 caps{};supported=SUCCEEDED(device->GetDeviceCaps(&caps))&&caps.NumSimultaneousRTs>=2&&
            (caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTPOSTPIXELSHADERBLENDING);
    }
    void Reset(){if(source)source->Release();if(dual)dual->Release();source=dual=nullptr;supported=false;}
    template<class Draw> HRESULT DrawIntoBoth(IDirect3DDevice9* device,IDirect3DSurface9* left,IDirect3DSurface9* right,Draw draw){
        if(!supported&&!hudProjection)return draw();
        IDirect3DSurface9* actual=nullptr;device->GetRenderTarget(0,&actual);
        const bool onBack=actual&&actual==right;if(actual)actual->Release();if(!onBack)return draw();
        if(hudProjection){
            HRESULT result=S_OK;
            if(DrawProjected(device,left,right,*hudProjection,draw,result))return result;
            ++projectedHudFailures;
        }
        if(!supported)return draw();
        DWORD mask=0,mask1=0;IDirect3DPixelShader9* shader=nullptr;
        if(FAILED(device->GetRenderState(D3DRS_COLORWRITEENABLE,&mask))||!(mask&7)||
           FAILED(device->GetPixelShader(&shader))||!shader)return draw();
        const bool qualified=Variant(device,shader);shader->Release();if(!qualified)return draw();
        IDirect3DSurface9* previous=nullptr;const auto slot=device->GetRenderTarget(1,&previous);
        if(previous){previous->Release();return draw();}
        D3DVIEWPORT9 viewport{};RECT scissor{};
        if((FAILED(slot)&&slot!=D3DERR_NOTFOUND)||FAILED(device->GetRenderState(D3DRS_COLORWRITEENABLE1,&mask1))||
           FAILED(device->GetViewport(&viewport))||FAILED(device->GetScissorRect(&scissor))||
           FAILED(device->SetRenderTarget(1,left)))return draw();
        const bool installed=SUCCEEDED(device->SetViewport(&viewport))&&SUCCEEDED(device->SetScissorRect(&scissor))&&
            SUCCEEDED(device->SetRenderState(D3DRS_COLORWRITEENABLE1,mask))&&SUCCEEDED(device->SetPixelShader(dual));
        // Restore bindings before a fallback draw. Extra native draws would
        // change the result of an in-flight occlusion or pipeline query.
        HRESULT result=E_FAIL;if(installed)result=draw();
        const auto restoredShader=device->SetPixelShader(source);
        const auto restoredMask=device->SetRenderState(D3DRS_COLORWRITEENABLE1,mask1);
        const auto restoredTarget=device->SetRenderTarget(1,nullptr);
        const auto restoredViewport=device->SetViewport(&viewport);
        const auto restoredScissor=device->SetScissorRect(&scissor);
        if(FAILED(restoredShader)||FAILED(restoredMask)||FAILED(restoredTarget)||FAILED(restoredViewport)||FAILED(restoredScissor))return D3DERR_INVALIDCALL;
        return installed?result:draw();
    }
};
}
