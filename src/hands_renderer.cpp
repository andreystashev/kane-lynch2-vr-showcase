#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include "hands_renderer.hpp"
#include "hands_ipc.hpp"
#include "hands_math.hpp"
#include "native_hand_geometry.hpp"
#include "aim_ray_math.hpp"
#include "physical_reload_geometry_kl2.hpp"
#include "native_hand_hud_kl2.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace {
using namespace NativeCameraMath;
struct Vertex {float x,y,z;DWORD color;};
constexpr float pi=3.14159265358979323846f;
std::atomic<bool> enabled{true},connected{false};
std::atomic<std::uint32_t> validHands{0},ageMs{0};
std::atomic<std::uint64_t> frames{0},handCount{0},failures{0};
HandsIPC::Consumer consumer;
HandsIPC::Frame paired{};
std::uint64_t pairedId=~std::uint64_t(0);
bool originKnown=false;
std::uint32_t originAck=0;
double originSampleTime=0;

struct Builder {
    Vec3 origin,axisX,axisY,axisZ;
    std::vector<Vertex>& vertices;
    Vec3 CameraPoint(Vec3 local) const {
        return Add(origin,Add(Add(Scale(axisX,local.x),Scale(axisY,local.y)),Scale(axisZ,local.z)));
    }
    void Triangle(Vec3 a,Vec3 b,Vec3 c,DWORD color) {
        // Simple directional shading gives glove/finger volume without
        // touching the game's lights or materials.
        const Vec3 normal=Cross(Subtract(b,a),Subtract(c,a));
        const float length=std::sqrt(Dot(normal,normal));
        float shade=.72f;
        if(length>1e-9f)shade=.55f+.45f*std::fabs(Dot(Scale(normal,1.f/length),{.3f,.65f,.7f}));
        const auto channel=[&](int shift){return static_cast<DWORD>(((color>>shift)&255)*shade);};
        const DWORD shaded=0xff000000|(channel(16)<<16)|(channel(8)<<8)|channel(0);
        for(Vec3 local:{a,b,c}){const auto point=CameraPoint(local);vertices.push_back({point.x,point.y,point.z,shaded});}
    }
    void Ring(float x,float yRadius,float zRadius,float nextX,float nextY,float nextZ,DWORD color) {
        constexpr unsigned sides=12;
        for(unsigned i=0;i<sides;++i) {
            const float a=2*pi*i/sides,b=2*pi*(i+1)/sides;
            const Vec3 p0{x,std::cos(a)*yRadius,std::sin(a)*zRadius};
            const Vec3 p1{x,std::cos(b)*yRadius,std::sin(b)*zRadius};
            const Vec3 q0{nextX,std::cos(a)*nextY,std::sin(a)*nextZ};
            const Vec3 q1{nextX,std::cos(b)*nextY,std::sin(b)*nextZ};
            Triangle(p0,p1,q0,color);Triangle(p1,q1,q0,color);
        }
    }
    void Capsule(Vec3 from,Vec3 to,float radius,DWORD color) {
        Vec3 axis=Subtract(to,from);const float length=std::sqrt(Dot(axis,axis));
        if(length<.001f)return;
        axis=Scale(axis,1.f/length);
        Vec3 side=Cross(axis,std::fabs(axis.z)<.8f?Vec3{0,0,1}:Vec3{0,1,0});
        side=Scale(side,1.f/std::sqrt(Dot(side,side)));const Vec3 up=Cross(axis,side);
        constexpr unsigned sides=8,rings=6;
        Vec3 previous[sides]{};
        for(unsigned ring=0;ring<rings;++ring) {
            // Rounded caps and a straight centre, rather than screen discs.
            const float t=ring/static_cast<float>(rings-1);
            const float axial=t*length;
            const float cap=ring==0||ring==rings-1?.1f:(ring==1||ring==rings-2?.85f:1.f);
            Vec3 current[sides];
            for(unsigned i=0;i<sides;++i) {
                const float angle=2*pi*i/sides;
                current[i]=Add(Add(from,Scale(axis,axial)),Add(Scale(side,std::cos(angle)*radius*cap),Scale(up,std::sin(angle)*radius*cap)));
            }
            if(ring)for(unsigned i=0;i<sides;++i) {
                const unsigned j=(i+1)%sides;
                Triangle(previous[i],previous[j],current[i],color);
                Triangle(previous[j],current[j],current[i],color);
            }
            std::memcpy(previous,current,sizeof(previous));
        }
    }
    void Finger(const NativeHandGeometry::Finger& finger,DWORD color) {
        // A single skin passes through the native joint centres. Separate
        // capped phalanges/spheres leave bead-shaped joints when curled.
        constexpr unsigned steps=3,rings=3*steps+3,sides=12;
        const auto unit=[](Vec3 value,Vec3 fallback) {
            const float length=std::sqrt(Dot(value,value));
            return length>1e-6f?Scale(value,1.f/length):fallback;
        };
        Vec3 direction[3];float length[3];
        for(unsigned i=0;i<3;++i) {
            const auto segment=Subtract(finger.joint[i+1],finger.joint[i]);
            length[i]=std::sqrt(Dot(segment,segment));direction[i]=unit(segment,{1,0,0});
        }
        const Vec3 slope[4]={Scale(direction[0],length[0]),
            Scale(unit(Add(direction[0],direction[1]),direction[1]),std::min(length[0],length[1])*.8f),
            Scale(unit(Add(direction[1],direction[2]),direction[2]),std::min(length[1],length[2])*.8f),
            Scale(direction[2],length[2])};
        const float radius=finger.radius;
        Vec3 centre[rings],tangent[rings];float widths[rings];
        centre[0]=Subtract(finger.joint[0],Scale(direction[0],radius*.55f));tangent[0]=direction[0];widths[0]=.95f;
        constexpr float jointWidth[4]={1.f,.94f,.8f,.65f};
        unsigned ringIndex=1;
        for(unsigned segment=0;segment<3;++segment)for(unsigned sample=0;sample<steps;++sample) {
            const float t=sample/static_cast<float>(steps),t2=t*t,t3=t2*t;
            const auto a=finger.joint[segment],b=finger.joint[segment+1],m=slope[segment],n=slope[segment+1];
            // Cubic interpolation passes through every native joint while
            // rounding the skin between them, rather than using hard mitres.
            centre[ringIndex]=Add(Add(Scale(a,2*t3-3*t2+1),Scale(m,t3-2*t2+t)),
                                  Add(Scale(b,-2*t3+3*t2),Scale(n,t3-t2)));
            tangent[ringIndex]=unit(Add(Add(Scale(a,6*t2-6*t),Scale(m,3*t2-4*t+1)),
                                       Add(Scale(b,-6*t2+6*t),Scale(n,3*t2-2*t))),direction[segment]);
            widths[ringIndex++]=jointWidth[segment]*(1-t)+jointWidth[segment+1]*t;
        }
        centre[ringIndex]=finger.joint[3];tangent[ringIndex]=direction[2];widths[ringIndex++]=.65f;
        centre[ringIndex]=Add(finger.joint[3],Scale(direction[2],radius*.3f));
        tangent[ringIndex]=direction[2];widths[ringIndex]=.4f;
        Vec3 surface[rings][sides];
        Vec3 side=unit(Cross(tangent[0],std::fabs(tangent[0].z)<.8f?Vec3{0,0,1}:Vec3{0,1,0}),{0,1,0});
        for(unsigned ring=0;ring<rings;++ring) {
            // Project the previous side into the new cross-section. This
            // transports its orientation through bends without sudden rolls.
            const Vec3 projected=Subtract(side,Scale(tangent[ring],Dot(side,tangent[ring])));
            side=unit(projected,unit(Cross(tangent[ring],std::fabs(tangent[ring].z)<.8f?Vec3{0,0,1}:Vec3{0,1,0}),{0,1,0}));
            const Vec3 up=Cross(tangent[ring],side);
            for(unsigned i=0;i<sides;++i) {
                const float angle=2*pi*i/sides;
                surface[ring][i]=Add(centre[ring],Scale(Add(Scale(side,std::cos(angle)),Scale(up,std::sin(angle))),radius*widths[ring]));
            }
        }
        for(unsigned ring=0;ring+1<rings;++ring)for(unsigned i=0;i<sides;++i) {
            const unsigned j=(i+1)%sides;
            Triangle(surface[ring][i],surface[ring][j],surface[ring+1][i],color);
            Triangle(surface[ring][j],surface[ring+1][j],surface[ring+1][i],color);
        }
        const Vec3 tip=Add(finger.joint[3],Scale(direction[2],radius*.65f));
        for(unsigned i=0;i<sides;++i)Triangle(surface[rings-1][i],surface[rings-1][(i+1)%sides],tip,color);
    }
    bool Hand(unsigned side,float grip,float trigger) {
        NativeHandGeometry::Shape shape;
        if(!NativeHandGeometry::Fallback(side,grip,trigger,shape))return false;
        const DWORD glove=0xff96948d,cuff=0xff293139;
        Ring(-.04f,.027f,.015f,-.012f,.025f,.013f,cuff);
        for(unsigned ring=0;ring+1<NativeHandGeometry::PalmRings;++ring)
            for(unsigned i=0;i<NativeHandGeometry::RingSides;++i) {
                const unsigned j=(i+1)%NativeHandGeometry::RingSides;
                Triangle(shape.palm[ring][i],shape.palm[ring][j],shape.palm[ring+1][i],glove);
                Triangle(shape.palm[ring][j],shape.palm[ring+1][j],shape.palm[ring+1][i],glove);
            }
        for(unsigned i=0;i<NativeHandGeometry::RingSides;++i)
            Triangle(shape.palmFront,shape.palm[NativeHandGeometry::PalmRings-1][i],
                     shape.palm[NativeHandGeometry::PalmRings-1][(i+1)%NativeHandGeometry::RingSides],glove);
        for(const auto& finger:shape.finger)Finger(finger,glove);
        return true;
    }
};

template<class T> void Release(T*& object){if(object){object->Release();object=nullptr;}}
constexpr D3DRENDERSTATETYPE renderTypes[]={D3DRS_LIGHTING,D3DRS_FOGENABLE,D3DRS_ALPHABLENDENABLE,
    D3DRS_ALPHATESTENABLE,D3DRS_CULLMODE,D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_STENCILENABLE,
    D3DRS_SPECULARENABLE,D3DRS_SCISSORTESTENABLE,D3DRS_FILLMODE,D3DRS_CLIPPING,D3DRS_COLORWRITEENABLE,
    D3DRS_SRGBWRITEENABLE,D3DRS_VERTEXBLEND,D3DRS_INDEXEDVERTEXBLENDENABLE,D3DRS_CLIPPLANEENABLE,
    D3DRS_SHADEMODE,D3DRS_MULTISAMPLEMASK,D3DRS_SRCBLEND,D3DRS_DESTBLEND,D3DRS_BLENDOP,D3DRS_SEPARATEALPHABLENDENABLE};
constexpr D3DTRANSFORMSTATETYPE transformTypes[]={D3DTS_WORLD,D3DTS_VIEW,D3DTS_PROJECTION};
constexpr D3DTEXTURESTAGESTATETYPE stageTypes[]={D3DTSS_COLOROP,D3DTSS_COLORARG1,D3DTSS_ALPHAOP,D3DTSS_ALPHAARG1};
struct Scope {
    IDirect3DDevice9* device;
    IDirect3DStateBlock9* state=nullptr;
    IDirect3DSurface9* target[4]{},*depth=nullptr;
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
    DWORD renders[std::size(renderTypes)]{},stages[std::size(stageTypes)]{},stage1=0;
    D3DMATRIX transforms[3]{};
    IDirect3DVertexShader9* vertexShader=nullptr;
    IDirect3DPixelShader9* pixelShader=nullptr;
    IDirect3DVertexDeclaration9* declaration=nullptr;
    IDirect3DVertexBuffer9* stream=nullptr;
    UINT streamOffset=0,streamStride=0;
    UINT streamFrequency=1;
    IDirect3DBaseTexture9* textures[8]{};
    unsigned targets=0;
    bool saved=false,ownScene=false;
    bool Save(bool fullStateBlock=true) {
        D3DCAPS9 caps{};
        if(FAILED(device->GetDeviceCaps(&caps))||FAILED(device->GetViewport(&viewport))||
           FAILED(device->GetScissorRect(&scissor)))return false;
        targets=std::min(4u,static_cast<unsigned>(caps.NumSimultaneousRTs));
        if(!targets)return false;
        for(unsigned i=0;i<targets;++i) {
            const HRESULT result=device->GetRenderTarget(i,&target[i]);
            if(FAILED(result)&&(i==0||result!=D3DERR_NOTFOUND))return false;
        }
        const HRESULT depthResult=device->GetDepthStencilSurface(&depth);
        if(FAILED(depthResult)&&depthResult!=D3DERR_NOTFOUND)return false;
        for(unsigned i=0;i<std::size(renderTypes);++i)if(FAILED(device->GetRenderState(renderTypes[i],&renders[i])))return false;
        for(unsigned i=0;i<std::size(stageTypes);++i)if(FAILED(device->GetTextureStageState(0,stageTypes[i],&stages[i])))return false;
        if(FAILED(device->GetTextureStageState(1,D3DTSS_COLOROP,&stage1)))return false;
        for(unsigned i=0;i<3;++i)if(FAILED(device->GetTransform(transformTypes[i],&transforms[i])))return false;
        if(FAILED(device->GetVertexShader(&vertexShader))||FAILED(device->GetPixelShader(&pixelShader))||
           FAILED(device->GetVertexDeclaration(&declaration))||
           FAILED(device->GetStreamSource(0,&stream,&streamOffset,&streamStride))||FAILED(device->GetStreamSourceFreq(0,&streamFrequency)))return false;
        for(unsigned i=0;i<8;++i)if(FAILED(device->GetTexture(i,&textures[i])))return false;
        if(fullStateBlock){
            if(FAILED(device->CreateStateBlock(D3DSBT_ALL,&state)))return false;
            // Explicit capture also covers implementations with incomplete preset blocks.
            if(FAILED(state->Capture()))return false;
        }
        saved=true;return true;
    }
    bool Restore() {
        if(!saved)return true;
        bool okay=true;
        // State blocks do not restore RT/depth; bind them explicitly before
        // restoring viewport/scissor, which SetRenderTarget may reset.
        for(unsigned i=1;i<targets;++i)if(FAILED(device->SetRenderTarget(i,nullptr)))okay=false;
        if(FAILED(device->SetDepthStencilSurface(nullptr)))okay=false;
        if(FAILED(device->SetRenderTarget(0,target[0])))okay=false;
        for(unsigned i=1;i<targets;++i)if(FAILED(device->SetRenderTarget(i,target[i])))okay=false;
        if(FAILED(device->SetDepthStencilSurface(depth)))okay=false;
        if(state&&FAILED(state->Apply()))okay=false;
        // Some D3D9 implementations report successful state-block Apply while
        // omitting individual states. Explicitly restore every state touched
        // by this pass as well as DrawPrimitiveUP's stream-0 side effect.
        for(unsigned i=0;i<std::size(renderTypes);++i)if(FAILED(device->SetRenderState(renderTypes[i],renders[i])))okay=false;
        for(unsigned i=0;i<std::size(stageTypes);++i)if(FAILED(device->SetTextureStageState(0,stageTypes[i],stages[i])))okay=false;
        if(FAILED(device->SetTextureStageState(1,D3DTSS_COLOROP,stage1)))okay=false;
        for(unsigned i=0;i<3;++i)if(FAILED(device->SetTransform(transformTypes[i],&transforms[i])))okay=false;
        if(FAILED(device->SetVertexDeclaration(declaration))||FAILED(device->SetVertexShader(vertexShader))||
           FAILED(device->SetPixelShader(pixelShader))||
           FAILED(device->SetStreamSource(0,stream,streamOffset,streamStride))||FAILED(device->SetStreamSourceFreq(0,streamFrequency)))okay=false;
        for(unsigned i=0;i<8;++i)if(FAILED(device->SetTexture(i,textures[i])))okay=false;
        if(FAILED(device->SetViewport(&viewport))||FAILED(device->SetScissorRect(&scissor)))okay=false;
        if(ownScene&&FAILED(device->EndScene()))okay=false;
        saved=false;return okay;
    }
    ~Scope(){Restore();for(auto& value:target)Release(value);Release(depth);Release(state);
        Release(vertexShader);Release(pixelShader);Release(declaration);Release(stream);
        for(auto& texture:textures)Release(texture);}
};
} // namespace

namespace HandsRenderer {
void Initialize(const wchar_t* folder) {
    const std::wstring path=std::wstring(folder)+L"vr.ini";
    enabled.store(GetPrivateProfileIntW(L"Hands",L"Enabled",1,path.c_str())!=0);
}
bool Draw(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer,
          const VRIPC::EyeMetadata& metadata,const float eyeOffset[3]) {
    validHands.store(0);
    if(!enabled.load()||!device||!backbuffer||!eyeOffset||metadata.poseValid!=VRIPC::kSceneFrame)return false;
    const DWORD now=GetTickCount();
    HandsIPC::Frame latest{};
    const bool fresh=consumer.Open(GetCurrentProcessId())&&consumer.Read(latest,now);
    connected.store(fresh);
    if(!fresh){pairedId=~std::uint64_t(0);originKnown=false;return false;}
    if(!latest.present||!latest.mounted||!HandsMath::ValidPose(latest.head))return false;
    if(!originKnown) {
        originKnown=true;originAck=latest.recenterAck;originSampleTime=0;
    } else if(originAck!=latest.recenterAck) {
        originAck=latest.recenterAck;originSampleTime=latest.sensorTime;
        pairedId=~std::uint64_t(0);
    }
    // Images captured before recenter still use the previous tracking origin.
    // Wait for an image sampled in the new origin before accepting its wrists.
    if(originSampleTime>0&&metadata.sensorTime<originSampleTime)return false;
    const auto pair=metadata.frameId>>1;
    if(pair!=pairedId||paired.recenterAck!=latest.recenterAck){paired=latest;pairedId=pair;}
    ageMs.store(now-paired.tick);
    if(!HandsIPC::Fresh(now,paired.tick))return false;
    // A recenter creates a different tracking coordinate system. Never draw
    // wrists from a new origin over a substantially older image pose.
    if(metadata.sensorTime>0&&paired.sensorTime>0&&std::fabs(metadata.sensorTime-paired.sensorTime)>.25)return false;
    float projection[16];
    if(!ApplyEyeProjection(projection,metadata.fov,.03f,10.f,false))return false;
    std::vector<Vertex> vertices;vertices.reserve(13000);
    unsigned count=0;
    for(unsigned side=0;side<2;++side) {
        const auto& wrist=paired.hands[side];
        if(!HandsMath::ValidPose(wrist))continue;
        const Vec3 reach=Subtract(Vec3{wrist.position[0],wrist.position[1],wrist.position[2]},
            Vec3{paired.head.position[0],paired.head.position[1],paired.head.position[2]});
        if(Dot(reach,reach)>2.25f)continue;
        Vec3 origin,x,y,z;
        if(!HandsMath::EyePoint(wrist,side,{},metadata.headOrientation,metadata.headPosition,eyeOffset,origin)||
           !HandsMath::EyePoint(wrist,side,{1,0,0},metadata.headOrientation,metadata.headPosition,eyeOffset,x)||
           !HandsMath::EyePoint(wrist,side,{0,1,0},metadata.headOrientation,metadata.headPosition,eyeOffset,y)||
           !HandsMath::EyePoint(wrist,side,{0,0,1},metadata.headOrientation,metadata.headPosition,eyeOffset,z))continue;
        Builder builder{origin,Subtract(x,origin),Subtract(y,origin),Subtract(z,origin),vertices};
        if(builder.Hand(side,paired.grip[side],paired.trigger[side]))++count;
    }
    validHands.store(count);
    if(!count||vertices.empty())return false;
    // The game's final depth may belong to a different postprocess target.
    // Paint the glove triangles from back to front for self-occlusion while
    // leaving that native depth untouched.
    std::vector<std::array<Vertex,3>> triangles(vertices.size()/3);
    for(std::size_t i=0;i<triangles.size();++i)
        for(unsigned j=0;j<3;++j)triangles[i][j]=vertices[i*3+j];
    std::sort(triangles.begin(),triangles.end(),[](const auto& a,const auto& b){
        return a[0].z+a[1].z+a[2].z>b[0].z+b[1].z+b[2].z;
    });
    for(std::size_t i=0;i<triangles.size();++i)
        for(unsigned j=0;j<3;++j)vertices[i*3+j]=triangles[i][j];
    Scope scope{device};
    if(!scope.Save()){++failures;return false;}
    const HRESULT begin=device->BeginScene();
    if(FAILED(begin)&&begin!=D3DERR_INVALIDCALL){++failures;return false;}
    scope.ownScene=SUCCEEDED(begin);
    bool okay=true;
    const auto check=[&](HRESULT result){if(FAILED(result))okay=false;};
    for(unsigned i=1;i<scope.targets;++i)check(device->SetRenderTarget(i,nullptr));
    check(device->SetDepthStencilSurface(nullptr));check(device->SetRenderTarget(0,backbuffer));
    D3DSURFACE_DESC description{};
    check(backbuffer->GetDesc(&description));
    if(!description.Width||!description.Height){++failures;return false;}
    const D3DVIEWPORT9 viewport{0,0,description.Width,description.Height,0.f,1.f};
    check(device->SetViewport(&viewport));
    D3DMATRIX identity{};identity._11=identity._22=identity._33=identity._44=1.f;
    D3DMATRIX proj;std::memcpy(&proj,projection,sizeof(proj));
    check(device->SetTransform(D3DTS_WORLD,&identity));check(device->SetTransform(D3DTS_VIEW,&identity));
    check(device->SetTransform(D3DTS_PROJECTION,&proj));
    check(device->SetVertexShader(nullptr));check(device->SetPixelShader(nullptr));
    check(device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE));
    for(unsigned i=0;i<8;++i)check(device->SetTexture(i,nullptr));
    check(device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));
    check(device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE));
    check(device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_DISABLE));
    check(device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    check(device->SetRenderState(D3DRS_LIGHTING,FALSE));check(device->SetRenderState(D3DRS_FOGENABLE,FALSE));
    check(device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE));check(device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE));
    check(device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE));check(device->SetRenderState(D3DRS_ZENABLE,D3DZB_FALSE));
    check(device->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));check(device->SetRenderState(D3DRS_STENCILENABLE,FALSE));
    check(device->SetRenderState(D3DRS_SPECULARENABLE,FALSE));check(device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE));
    check(device->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID));check(device->SetRenderState(D3DRS_CLIPPING,TRUE));
    check(device->SetRenderState(D3DRS_COLORWRITEENABLE,0xf));check(device->SetRenderState(D3DRS_SRGBWRITEENABLE,FALSE));
    check(device->SetRenderState(D3DRS_VERTEXBLEND,D3DVBF_DISABLE));check(device->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE,FALSE));
    check(device->SetRenderState(D3DRS_CLIPPLANEENABLE,0));check(device->SetRenderState(D3DRS_SHADEMODE,D3DSHADE_GOURAUD));
    check(device->SetRenderState(D3DRS_MULTISAMPLEMASK,0xffffffff));
    if(okay)check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,static_cast<UINT>(vertices.size()/3),vertices.data(),sizeof(Vertex)));
    const bool restored=scope.Restore();
    if(!okay||!restored){++failures;return false;}
    ++frames;handCount+=count;return true;
}
Stats Snapshot(){return {enabled.load(),connected.load(),validHands.load(),ageMs.load(),frames.load(),handCount.load(),failures.load()};}
bool DrawHeadFade(IDirect3DDevice9* device,IDirect3DSurface9* target,float alpha){
    if(!std::isfinite(alpha)||alpha<=.001f)return true;
    if(!device||!target)return false;
    D3DSURFACE_DESC desc{};if(FAILED(target->GetDesc(&desc)))return false;
    Scope saved{device};if(!saved.Save())return false;
    const auto begin=device->BeginScene();if(FAILED(begin)&&begin!=D3DERR_INVALIDCALL)return false;saved.ownScene=SUCCEEDED(begin);
    bool okay=true;const auto check=[&](HRESULT hr){if(FAILED(hr))okay=false;};
    for(unsigned i=1;i<saved.targets;++i)check(device->SetRenderTarget(i,nullptr));
    check(device->SetDepthStencilSurface(nullptr));check(device->SetRenderTarget(0,target));
    const D3DVIEWPORT9 viewport{0,0,desc.Width,desc.Height,0,1};check(device->SetViewport(&viewport));
    D3DMATRIX identity{};identity._11=identity._22=identity._33=identity._44=1;
    check(device->SetTransform(D3DTS_WORLD,&identity));check(device->SetTransform(D3DTS_VIEW,&identity));check(device->SetTransform(D3DTS_PROJECTION,&identity));
    check(device->SetVertexShader(nullptr));check(device->SetPixelShader(nullptr));check(device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE));
    check(device->SetStreamSourceFreq(0,1));for(unsigned i=0;i<8;++i)check(device->SetTexture(i,nullptr));
    check(device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));check(device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE));
    check(device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));check(device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE));
    check(device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    check(device->SetRenderState(D3DRS_LIGHTING,FALSE));check(device->SetRenderState(D3DRS_FOGENABLE,FALSE));
    check(device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));check(device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));
    check(device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));check(device->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD));
    check(device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,FALSE));check(device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE));
    check(device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE));check(device->SetRenderState(D3DRS_ZENABLE,FALSE));
    check(device->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));check(device->SetRenderState(D3DRS_STENCILENABLE,FALSE));
    check(device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE));check(device->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID));
    check(device->SetRenderState(D3DRS_SPECULARENABLE,FALSE));check(device->SetRenderState(D3DRS_SRGBWRITEENABLE,FALSE));
    check(device->SetRenderState(D3DRS_VERTEXBLEND,D3DVBF_DISABLE));check(device->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE,FALSE));
    check(device->SetRenderState(D3DRS_CLIPPLANEENABLE,0));check(device->SetRenderState(D3DRS_MULTISAMPLEMASK,0xFFFFFFFF));
    check(device->SetRenderState(D3DRS_COLORWRITEENABLE,D3DCOLORWRITEENABLE_RED|D3DCOLORWRITEENABLE_GREEN|D3DCOLORWRITEENABLE_BLUE));
    const auto color=static_cast<DWORD>(std::clamp(alpha,0.f,1.f)*255.f+.5f)<<24;
    const Vertex vertices[]={{-1,-1,.5f,color},{-1,1,.5f,color},{1,1,.5f,color},{-1,-1,.5f,color},{1,1,.5f,color},{1,-1,.5f,color}};
    if(okay)check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,2,vertices,sizeof(Vertex)));
    const bool restored=saved.Restore();if(!okay||!restored)++failures;return okay&&restored;
}

bool DrawReload(IDirect3DDevice9* device,IDirect3DSurface9* target,const CameraPose& eye,const float* projection,
                const PhysicalReloadKL2::Visual& visual,std::uint32_t now){
    if(!device||!target||!projection||!ValidatePose(eye,.05f))return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(projection[i]))return false;
    auto mesh=PhysicalReloadGeometryKL2::Build(visual,now);if(mesh.vertices.empty())return false;
    D3DSURFACE_DESC desc{};if(FAILED(target->GetDesc(&desc)))return false;
    // Use the same untextured XYZ path as the established aiming laser.
    // Pretransformed TEX1 vertices made the first magazine draw introduce
    // a new inherited fixed-function/UV pipeline in the live On12 renderer.
    struct Triangle {Vertex points[3]{};float depth=0;};std::vector<Triangle> triangles;
    for(std::size_t i=0;i+2<mesh.vertices.size();i+=3){Triangle next;bool okay=true;
        for(unsigned j=0;j<3;++j){const auto& v=mesh.vertices[i+j];const auto d=Subtract(v.point,eye.position);
            const Vec3 camera{Dot(d,eye.basis.right),Dot(d,eye.basis.up),Dot(d,eye.basis.forward)};
            okay=okay&&Finite(camera);next.depth+=camera.z;next.points[j]={camera.x,camera.y,camera.z,v.color};}
        if(okay)triangles.push_back(next);}
    if(triangles.empty())return false;
    std::sort(triangles.begin(),triangles.end(),[](const auto& a,const auto& b){return a.depth>b.depth;});
    std::vector<Vertex> vertices;vertices.reserve(triangles.size()*3);for(const auto& triangle:triangles)for(auto v:triangle.points)vertices.push_back(v);
    Scope saved{device};if(!saved.Save())return false;
    const auto begin=device->BeginScene();if(FAILED(begin)&&begin!=D3DERR_INVALIDCALL)return false;saved.ownScene=SUCCEEDED(begin);
    bool okay=true;const auto check=[&](HRESULT hr){if(FAILED(hr))okay=false;};
    for(unsigned i=1;i<saved.targets;++i)check(device->SetRenderTarget(i,nullptr));
    check(device->SetDepthStencilSurface(nullptr));check(device->SetRenderTarget(0,target));
    const D3DVIEWPORT9 viewport{0,0,desc.Width,desc.Height,0,1};check(device->SetViewport(&viewport));
    D3DMATRIX identity{};identity._11=identity._22=identity._33=identity._44=1;D3DMATRIX p;std::memcpy(&p,projection,sizeof(p));
    check(device->SetTransform(D3DTS_WORLD,&identity));check(device->SetTransform(D3DTS_VIEW,&identity));check(device->SetTransform(D3DTS_PROJECTION,&p));
    check(device->SetVertexShader(nullptr));check(device->SetPixelShader(nullptr));check(device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE));
    check(device->SetStreamSourceFreq(0,1));for(unsigned i=0;i<8;++i)check(device->SetTexture(i,nullptr));
    check(device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));check(device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE));
    check(device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));check(device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE));
    check(device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    check(device->SetRenderState(D3DRS_LIGHTING,FALSE));check(device->SetRenderState(D3DRS_FOGENABLE,FALSE));
    check(device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));check(device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));
    check(device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));check(device->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD));
    check(device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,FALSE));
    check(device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE));check(device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE));
    check(device->SetRenderState(D3DRS_ZENABLE,FALSE));check(device->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));
    check(device->SetRenderState(D3DRS_STENCILENABLE,FALSE));check(device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE));
    check(device->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID));check(device->SetRenderState(D3DRS_COLORWRITEENABLE,15));
    check(device->SetRenderState(D3DRS_SRGBWRITEENABLE,FALSE));check(device->SetRenderState(D3DRS_VERTEXBLEND,D3DVBF_DISABLE));
    check(device->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE,FALSE));check(device->SetRenderState(D3DRS_CLIPPLANEENABLE,0));
    check(device->SetRenderState(D3DRS_MULTISAMPLEMASK,0xffffffff));
    check(device->SetRenderState(D3DRS_CLIPPING,TRUE));check(device->SetRenderState(D3DRS_SPECULARENABLE,FALSE));check(device->SetRenderState(D3DRS_SHADEMODE,D3DSHADE_GOURAUD));
    if(okay)check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,UINT(vertices.size()/3),vertices.data(),sizeof(Vertex)));
    const bool restored=saved.Restore();return okay&&restored;
}
bool DrawAimRays(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer,const CameraPose& eye,const float* projection,
                 Vec3 muzzle,Vec3 shot,Vec3 wrist,float units,const Vec3* freshNativeHit,float muzzlePreviewMetres){
    if(!device||!backbuffer||!projection||!ValidatePose(eye,.05f)||!Finite(muzzle)||!Finite(shot)||!Finite(wrist)||
       !std::isfinite(units)||units<1||units>1000)return false;
    D3DSURFACE_DESC desc{};if(FAILED(backbuffer->GetDesc(&desc)))return false;
    AimRayMath::SpotTransform spot;
    const auto geometry=AimRayMath::Build(eye,projection,muzzle,shot,wrist,units,desc.Width,desc.Height,freshNativeHit,muzzlePreviewMetres,&spot);
    if(!geometry.lineVertices&&!geometry.dotVertices)return false;
    // Restore the exact states this overlay touches, without capturing
    // and applying a full driver state block for each eye.
    Scope scope{device};if(!scope.Save(false))return false;
    const HRESULT begin=device->BeginScene();if(FAILED(begin)&&begin!=D3DERR_INVALIDCALL)return false;scope.ownScene=SUCCEEDED(begin);
    bool okay=true;const auto check=[&](HRESULT r){if(FAILED(r))okay=false;};
    for(unsigned i=1;i<scope.targets;++i)check(device->SetRenderTarget(i,nullptr));
    check(device->SetDepthStencilSurface(nullptr));check(device->SetRenderTarget(0,backbuffer));
    const D3DVIEWPORT9 viewport{0,0,desc.Width,desc.Height,0,1};check(device->SetViewport(&viewport));
    D3DMATRIX identity{};identity._11=identity._22=identity._33=identity._44=1;D3DMATRIX p;std::memcpy(&p,projection,sizeof(p));
    D3DMATRIX world=identity;
    world._11=spot.rx;world._22=spot.ry;
    world._31=spot.centre.x;world._32=spot.centre.y;world._33=spot.centre.z;
    check(device->SetTransform(D3DTS_WORLD,&world));check(device->SetTransform(D3DTS_VIEW,&identity));check(device->SetTransform(D3DTS_PROJECTION,&p));
    check(device->SetVertexShader(nullptr));check(device->SetPixelShader(nullptr));check(device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE));
    for(unsigned i=0;i<8;++i)check(device->SetTexture(i,nullptr));
    check(device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));check(device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE));
    check(device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));check(device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE));
    check(device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    check(device->SetRenderState(D3DRS_LIGHTING,FALSE));check(device->SetRenderState(D3DRS_FOGENABLE,FALSE));
    check(device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));check(device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE));
    check(device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));check(device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
    check(device->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD));check(device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,FALSE));
    check(device->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID));check(device->SetRenderState(D3DRS_SHADEMODE,D3DSHADE_GOURAUD));
    check(device->SetRenderState(D3DRS_SPECULARENABLE,FALSE));
    check(device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE));check(device->SetRenderState(D3DRS_ZENABLE,D3DZB_FALSE));
    check(device->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));check(device->SetRenderState(D3DRS_STENCILENABLE,FALSE));
    check(device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE));check(device->SetRenderState(D3DRS_SRGBWRITEENABLE,FALSE));
    check(device->SetRenderState(D3DRS_COLORWRITEENABLE,0xf));check(device->SetRenderState(D3DRS_VERTEXBLEND,D3DVBF_DISABLE));
    check(device->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE,FALSE));check(device->SetRenderState(D3DRS_CLIPPLANEENABLE,0));
    check(device->SetRenderState(D3DRS_CLIPPING,TRUE));check(device->SetRenderState(D3DRS_MULTISAMPLEMASK,0xffffffff));
    if(okay){
        // Only the ribbon changes. The GPU positions the unit disc in the
        // same draw, using this eye's WORLD and projection transforms.
        auto vertices=AimRayMath::Template;
        auto* first=vertices.data()+12-geometry.lineVertices;
        std::copy_n(geometry.lines.begin(),geometry.lineVertices,first);
        check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,(geometry.lineVertices+geometry.dotVertices)/3,
            first,sizeof(*first)));
    }
    return scope.Restore()&&okay;
}
} // namespace HandsRenderer
