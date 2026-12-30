#pragma once
#include <d3d9.h>
#include <algorithm>
namespace NativeShadowBorderKL2 {
// Keep a clear rim wide enough for filtered shadow sampling. A tracked
// caster at a clamped edge can otherwise extend outside its light-space map.
// Native viewport/scissor restrictions survive; only this draw is inset.
class Guard {
    IDirect3DDevice9* device_=nullptr;RECT before_{},inset_{};DWORD enabled_=0;bool paused_=false;
public:
    bool Begin(IDirect3DDevice9* device){
        if(device_)return device_==device;if(!device)return false;
        D3DVIEWPORT9 viewport{};RECT scissor{};DWORD enabled=0;IDirect3DSurface9* target=nullptr;
        if(FAILED(device->GetViewport(&viewport))||FAILED(device->GetScissorRect(&scissor))||
           FAILED(device->GetRenderState(D3DRS_SCISSORTESTENABLE,&enabled))||FAILED(device->GetRenderTarget(0,&target))||!target)return false;
        D3DSURFACE_DESC desc{};IDirect3DTexture9* texture=nullptr;
        const bool map=SUCCEEDED(target->GetDesc(&desc))&&SUCCEEDED(target->GetContainer(__uuidof(IDirect3DTexture9),reinterpret_cast<void**>(&texture)));
        if(texture)texture->Release();target->Release();
        if(!map||viewport.Width<8||viewport.Height<8||viewport.X+viewport.Width>desc.Width||viewport.Y+viewport.Height>desc.Height)return false;
        RECT inset{LONG(viewport.X),LONG(viewport.Y),LONG(viewport.X+viewport.Width),LONG(viewport.Y+viewport.Height)};
        if(enabled){inset.left=(std::max)(inset.left,scissor.left);inset.top=(std::max)(inset.top,scissor.top);
            inset.right=(std::min)(inset.right,scissor.right);inset.bottom=(std::min)(inset.bottom,scissor.bottom);}
        if(inset.right-inset.left<8||inset.bottom-inset.top<8)return false;
        const LONG width=inset.right-inset.left,height=inset.bottom-inset.top;
        const LONG x=(std::min)(width/4,(std::max)(8L,width/16));
        const LONG y=(std::min)(height/4,(std::max)(8L,height/16));
        inset.left+=x;inset.top+=y;inset.right-=x;inset.bottom-=y;
        if(FAILED(device->SetScissorRect(&inset)))return false;
        if(FAILED(device->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE))){device->SetScissorRect(&scissor);return false;}
        device_=device;before_=scissor;inset_=inset;enabled_=enabled;return true;
    }
    void Pause(){if(device_&&!paused_){device_->SetScissorRect(&before_);device_->SetRenderState(D3DRS_SCISSORTESTENABLE,enabled_);paused_=true;}}
    void Resume(){if(device_&&paused_){device_->SetScissorRect(&inset_);device_->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE);paused_=false;}}
    void End(){if(device_){Pause();device_=nullptr;}}
    ~Guard(){End();}
    Guard()=default;Guard(const Guard&)=delete;Guard& operator=(const Guard&)=delete;
};
}
