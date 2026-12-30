#pragma once
#include "smg_bolt_kl2.hpp"
#include "charging_handle_kl2.hpp"
#include <d3d9.h>

namespace SmgBoltKL2 {
// Supply only POSITION0 from a transient stream. Normals, UVs, shaders,
// lighting and shadow passes keep using the game's own buffers and material.
struct Positions {
    IDirect3DDevice9* device;
    IDirect3DVertexDeclaration9 *original=nullptr,*changed=nullptr;
    IDirect3DVertexBuffer9 *positions=nullptr,*prior=nullptr;
    UINT offset=0,stride=0;
    bool bound=false;
    explicit Positions(IDirect3DDevice9* d):device(d){}
    ~Positions(){
        if(bound){
            device->SetVertexDeclaration(original);
            device->SetStreamSource(1,prior,offset,stride);
        }
        if(prior)prior->Release();
        if(original)original->Release();
        if(changed)changed->Release();
        if(positions)positions->Release();
    }
    void Bind(INT base,UINT minimum,UINT n){
        const auto first=static_cast<std::int64_t>(base)+minimum;
        if(first<0||first>65536||FAILED(device->GetVertexDeclaration(&original))||!original)return;
        D3DVERTEXELEMENT9 layout[MAXD3DDECLLENGTH+1]{};
        UINT length=MAXD3DDECLLENGTH+1;
        if(FAILED(original->GetDeclaration(layout,&length))||length<3||length>MAXD3DDECLLENGTH+1||
           layout[length-1].Stream!=0xff)return;
        unsigned pos=length;
        for(unsigned i=0;i+1<length;++i){
            const auto& el=layout[i];
            if(el.Stream||el.Usage==D3DDECLUSAGE_POSITIONT||el.Usage==D3DDECLUSAGE_BLENDWEIGHT)return;
            if(el.Usage==D3DDECLUSAGE_POSITION){
                if(el.UsageIndex||el.Type!=D3DDECLTYPE_FLOAT3||el.Offset||pos!=length)return;
                pos=i;
            }
        }
        if(pos==length||FAILED(device->GetStreamSource(1,&prior,&offset,&stride)))return;
        UINT freq=0;
        if(FAILED(device->GetStreamSourceFreq(1,&freq))||freq!=1)return;
        auto vertex=layout[pos];vertex.Stream=1;
        for(unsigned i=pos;i+2<length;i++)layout[i]=layout[i+1];
        layout[length-2]=vertex;
        if(FAILED(device->CreateVertexDeclaration(layout,&changed))||
           FAILED(device->CreateVertexBuffer(UINT(first+n)*sizeof(Point),D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY,
                                             0,D3DPOOL_DEFAULT,&positions,nullptr)))return;
        void* mapped=nullptr;
        if(FAILED(positions->Lock(UINT(first)*sizeof(Point),n*sizeof(Point),&mapped,D3DLOCK_DISCARD)))return;
        std::memcpy(mapped,next.points,n*sizeof(Point));
        if(FAILED(positions->Unlock())||FAILED(device->SetStreamSource(1,positions,0,sizeof(Point))))return;
        bound=true;
        if(FAILED(device->SetVertexDeclaration(changed))){
            device->SetStreamSource(1,prior,offset,stride);
            bound=false;
        }
    }
};

// Render after the unchanged frame, before the material or pass changes.
template<class DrawIndexed>
bool DrawChargingHandle(IDirect3DDevice9* device,INT base,UINT min,UINT start,
                        const ChargingHandleKL2::Mesh& part,float cm,DrawIndexed draw){
    if(min>UINT_MAX-part.frameVertices||start>UINT_MAX-3*part.frameTriangles||
       part.firstVertex+part.vertices>part.frameVertices||part.firstTriangle+part.triangles>part.frameTriangles||
       part.vertices>sizeof(next.points)/sizeof(Point))return false;
    part.shape(next.points,cm);
    Positions tab(device);
    tab.Bind(base,min+part.firstVertex,part.vertices);
    return tab.bound&&SUCCEEDED(draw(device,D3DPT_TRIANGLELIST,base,min+part.firstVertex,
        part.vertices,start+3*part.firstTriangle,part.triangles));
}

// Resolve the actual LOD at the indexed draw, not at the bone callback.
// Always draw the stock receiver once, including unsupported LODs.
template<class DrawIndexed>
HRESULT DrawReceiver(IDirect3DDevice9* device,D3DPRIMITIVETYPE type,INT base,UINT min,UINT vertices,
                     UINT start,UINT count,ChargingHandleKL2::Draw handle,DrawIndexed draw){
    const HRESULT result=draw(device,type,base,min,vertices,start,count);
    if(!handle.key||FAILED(result))return result;
    const auto* mesh=type==D3DPT_TRIANGLELIST?handle.part->Select(vertices,count):nullptr;
    if(!mesh){
        if(handle.eye&&handle.part->detailed){
            ++handle.part->unmatched;
            handle.part->lastVertices.store(vertices,std::memory_order_relaxed);
            handle.part->lastTriangles.store(count,std::memory_order_relaxed);
        }
        return result;
    }
    const bool drawn=DrawChargingHandle(device,base,min,start,*mesh,handle.cm,draw);
    if(handle.eye){
        if(drawn&&mesh==handle.part->detailed)++handle.part->detailedDraws;
        handle.part->Acknowledge(handle.key,drawn);
    }
    return result;
}
}
