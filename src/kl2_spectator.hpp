#pragma once
#include <dxgi1_3.h>

// Optional Windows Graphics Capture source. The projection shader renders
// directly into a flip-model back buffer. No CPU readback, encoder or pipe.
namespace KL2Spectator {
class Window {
    HWND window_=nullptr;
    IDXGISwapChain2* chain_=nullptr;
    HANDLE available_=nullptr;
    KL2OpenXR::Mirror* view_=nullptr;
    bool closing_=false;
    static LRESULT CALLBACK Procedure(HWND w,UINT message,WPARAM wp,LPARAM lp){
        if(message==WM_NCCREATE){
            auto* create=reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        if(message==WM_CLOSE){
            auto* self=reinterpret_cast<Window*>(GetWindowLongPtrW(w,GWLP_USERDATA));
            if(self)self->closing_=true;
            return 0;
        }
        if(message==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
        if(message==WM_ERASEBKGND)return 1;
        return DefWindowProcW(w,message,wp,lp);
    }
    bool Init(ID3D11Device* device,bool show){
        WNDCLASSW wc{};
        wc.lpfnWndProc=Procedure;wc.hInstance=GetModuleHandleW(nullptr);
        wc.lpszClassName=L"KL2VrSpectator";wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
        if(!RegisterClassW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        // Keep the client area at native 16:9 with no menu or borders.
        window_=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_APPWINDOW,wc.lpszClassName,L"KL2 VR - Spectator",
            WS_POPUP,0,0,1920,1080,nullptr,nullptr,wc.hInstance,this);
        if(!window_)return false;
        IDXGIDevice* dx=nullptr;IDXGIAdapter* adapter=nullptr;IDXGIFactory2* factory=nullptr;
        IDXGISwapChain1* swap=nullptr;
        DXGI_SWAP_CHAIN_DESC1 d{};d.Width=1920;d.Height=1080;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count=1;d.BufferCount=2;d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;d.AlphaMode=DXGI_ALPHA_MODE_IGNORE;
        d.Flags=DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        const bool ok=SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dx)))&&
            SUCCEEDED(dx->GetAdapter(&adapter))&&SUCCEEDED(adapter->GetParent(IID_PPV_ARGS(&factory)))&&
            SUCCEEDED(factory->CreateSwapChainForHwnd(device,window_,&d,nullptr,nullptr,&swap))&&
            SUCCEEDED(swap->QueryInterface(IID_PPV_ARGS(&chain_)));
        if(ok)factory->MakeWindowAssociation(window_,DXGI_MWA_NO_ALT_ENTER);
        KL2OpenXR::Release(swap);KL2OpenXR::Release(factory);KL2OpenXR::Release(adapter);KL2OpenXR::Release(dx);
        if(!ok||FAILED(chain_->SetMaximumFrameLatency(1)))return false;
        available_=chain_->GetFrameLatencyWaitableObject();
        if(!available_)return false;
        view_=new KL2OpenXR::Mirror;
        view_->width=d.Width;view_->height=d.Height;view_->eye=0;
        D3D11_RENDER_TARGET_VIEW_DESC target{};
        target.Format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;target.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
        if(FAILED(chain_->GetBuffer(0,IID_PPV_ARGS(&view_->texture)))||
           FAILED(device->CreateRenderTargetView(view_->texture,&target,&view_->target)))return false;
        KL2OpenXR::state.mirrors.push_back(view_);
        if(show)SetWindowPos(window_,HWND_BOTTOM,0,0,1920,1080,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        return true;
    }
public:
    Window()=default;
    Window(const Window&)=delete;
    Window& operator=(const Window&)=delete;
    ~Window(){Close();}
    bool Open(ID3D11Device* device,bool show=true){
        if(!device||window_||!KL2OpenXR::state.mirrors.empty())return false;
        closing_=false;
        if(Init(device,show))return true;
        Close();return false;
    }
    void Close(){
        if(view_)KL2OpenXR::DestroyMirror(nullptr,reinterpret_cast<ovrMirrorTexture>(view_));
        view_=nullptr;
        if(available_)CloseHandle(available_);
        available_=nullptr;KL2OpenXR::Release(chain_);
        if(window_)DestroyWindow(window_);
        window_=nullptr;
    }
    bool Active()const{return view_!=nullptr;}
    void Tick(){
        if(!view_)return;
        MSG msg{};
        while(PeekMessageW(&msg,window_,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        if(closing_||!IsWindow(window_)){Close();return;}
        // Never wait for the desktop or recording app on the headset thread.
        if(view_->ready){
            const auto hr=chain_->Present(0,DXGI_PRESENT_DO_NOT_WAIT);
            view_->ready=false;
            if(FAILED(hr)&&hr!=DXGI_ERROR_WAS_STILL_DRAWING){Close();return;}
            view_->paused=true;
        }
        if(view_->paused&&WaitForSingleObject(available_,0)==WAIT_OBJECT_0)view_->paused=false;
    }
};
} // namespace KL2Spectator
