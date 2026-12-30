#pragma once
#include <d3d9.h>
#include <cstdint>
#include "native_stereo_hud_output_kl2.hpp"

namespace NativeStereoOutputsKL2 {
class Pair;
inline thread_local Pair* hudPair=nullptr;
inline thread_local std::uint64_t localHudWindow=0;
inline SRWLOCK hudLock=SRWLOCK_INIT;
inline Pair* activeHud=nullptr;
inline std::uint64_t hudWindow=0;
struct HudLock {
    bool held=true;
    explicit HudLock(bool tryOnly=false){
        if(tryOnly)held=TryAcquireSRWLockExclusive(&hudLock)!=FALSE;
        else AcquireSRWLockExclusive(&hudLock);
    }
    ~HudLock(){Unlock();}
    void Unlock(){if(held){ReleaseSRWLockExclusive(&hudLock);held=false;}}
    HudLock(const HudLock&)=delete;
    HudLock& operator=(const HudLock&)=delete;
};
struct Key {
    std::uint64_t tick=0,present=0,session=0;
    bool operator==(const Key& other) const {
        return tick==other.tick&&present==other.present&&session==other.session;
    }
};

// The renderer owns this object on its render thread. Copy the completed
// colour before the engine starts drawing the next view into the backbuffer.
// Invalidate after Present; release default-pool resources before Reset.
class Pair {
    IDirect3DSurface9* surfaces[2]{};
    IDirect3DSurface9* presentedRight=nullptr;
    IDirect3DDevice9* owner=nullptr; // held alive by the render targets
    D3DSURFACE_DESC sourceDesc{};
    Key key{};
    unsigned captured=0;
    bool keepSamples=false;
    HudOutput hud;
    void EndHudLocked(){
        if(activeHud==this){activeHud=nullptr;++hudWindow;}
        if(hudPair==this)hudPair=nullptr;
    }
    void InvalidateLocked(){
        EndHudLocked();captured=0;
        if(presentedRight){presentedRight->Release();presentedRight=nullptr;}
    }
    void ResetLocked(){
        InvalidateLocked();
        for(auto*& surface:surfaces)if(surface){surface->Release();surface=nullptr;}
        hud.Reset();owner=nullptr;sourceDesc={};
    }
public:
    Pair()=default;
    Pair(const Pair&)=delete;
    Pair& operator=(const Pair&)=delete;
    ~Pair(){Reset();}
    void EndNativeHud(){HudLock guard;EndHudLocked();}
    void Invalidate(){HudLock guard;InvalidateLocked();}
    void Reset(){HudLock guard;ResetLocked();}
    // The caller holds the capture device's resource lock from lookup
    // through the very last use of each borrowed surface.
    bool Matches(const Key& candidate) const {return captured==3&&key==candidate;}
    static bool HudWindowOnThread(){return hudPair!=nullptr;}
    IDirect3DSurface9* Get(unsigned eye) const {
        if(eye>1||captured!=3)return nullptr;
        return eye==1&&presentedRight?presentedRight:surfaces[eye];
    }
    bool UsePresentedRight(IDirect3DDevice9* device,IDirect3DSurface9* back,const Key& candidate){
        HudLock guard;
        D3DSURFACE_DESC desc{};
        if(captured!=1||!(key==candidate)||owner!=device||!back||FAILED(back->GetDesc(&desc))||
           desc.Width!=sourceDesc.Width||desc.Height!=sourceDesc.Height||desc.Format!=sourceDesc.Format||
           desc.MultiSampleType!=sourceDesc.MultiSampleType||desc.MultiSampleQuality!=sourceDesc.MultiSampleQuality){
            InvalidateLocked();return false;
        }
        // The next native layers render onto this same right-eye colour.
        // The caller may publish the complete backbuffer before native Present.
        back->AddRef();presentedRight=back;captured=3;
        if(keepSamples){activeHud=hudPair=this;localHudWindow=++hudWindow;}
        return true;
    }
    template<class Draw> static HRESULT DrawHud(IDirect3DDevice9* device,Draw draw){
        if(!hudPair)return draw();
        // A draw can re-enter the hooks. Never wait on a nested draw, or
        // dereference a thread's old pair after another thread resets it.
        HudLock guard(true);if(!guard.held)return draw();
        if(activeHud!=hudPair||hudWindow!=localHudWindow){
            hudPair=nullptr;guard.Unlock();return draw();
        }
        if(activeHud->owner!=device){guard.Unlock();return draw();}
        return activeHud->hud.DrawIntoBoth(device,activeHud->surfaces[0],activeHud->presentedRight,draw);
    }
    bool Capture(IDirect3DDevice9* device,IDirect3DSurface9* source,unsigned eye,const Key& candidate,bool nativeHud=false){
        HudLock guard;
        D3DSURFACE_DESC desc{};
        if(!device||!source||eye>1||FAILED(source->GetDesc(&desc))||!(desc.Usage&D3DUSAGE_RENDERTARGET)||
           desc.Pool!=D3DPOOL_DEFAULT){InvalidateLocked();return false;}
        if(owner!=device||nativeHud!=keepSamples||desc.Width!=sourceDesc.Width||desc.Height!=sourceDesc.Height||desc.Format!=sourceDesc.Format||
           desc.MultiSampleType!=sourceDesc.MultiSampleType||desc.MultiSampleQuality!=sourceDesc.MultiSampleQuality){
            ResetLocked();owner=device;sourceDesc=desc;keepSamples=nativeHud;if(nativeHud)hud.Prepare(device);
        }
        if(!eye){key=candidate;InvalidateLocked();}
        else if(captured!=1||!(key==candidate)){InvalidateLocked();return false;}
        auto*& target=surfaces[eye];
        if(!target&&FAILED(device->CreateRenderTarget(desc.Width,desc.Height,desc.Format,nativeHud?desc.MultiSampleType:D3DMULTISAMPLE_NONE,
                                                     nativeHud?desc.MultiSampleQuality:0,FALSE,&target,nullptr))){
            InvalidateLocked();return false;
        }
        // Same-format, same-extent colour copy or MSAA resolve, with no
        // depth, viewport, shader, current render target or scene changes.
        if(!target||FAILED(device->StretchRect(source,nullptr,target,nullptr,D3DTEXF_NONE))){InvalidateLocked();return false;}
        captured|=1u<<eye;return true;
    }
};
}
