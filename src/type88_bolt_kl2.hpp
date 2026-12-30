#pragma once
#include "charging_handle_kl2.hpp"

// W_MG_GP_Type88_01. The full-resolution frame has a painted guide on
// the right, opposite the belt. Projecting the slot through its UVs gives
// barrel coordinates X=8.44..20.70, Y=8.46..9.18 cm. The box feeds below it.
namespace Type88BoltKL2 {
using SmgBoltKL2::Point;
using ChargingHandleKL2::Model;
constexpr unsigned FrameVertices=1493,FrameTriangles=1172;
constexpr unsigned FirstVertex=1422,Vertices=36,FirstTriangle=1114,Triangles=26;
constexpr float Centre=19.45f,Height=8.86f,Side=4.43f,Stroke=7.5f;
inline void Shape(Point* dest,float cm){
    // Keep the feed hinge's original axes, normals, metal UVs and winding.
    // Its capped crossbar forms the paddle. The narrower stem disappears
    // into the receiver on one end and into the paddle on the other.
    const float x=Centre-cm;
    const auto point=[&](float along,float up,float side){return Model(x+along,Height+up,side);};
    const auto a=point(-1.38f,0,Side+.91f),b=point(-1.38f,-1.10f,Side);
    const auto c=point(-1.38f,0,Side-.91f),d=point(-1.38f,1.10f,Side);
    const auto e=point(1.13f,0,Side+.91f),f=point(1.13f,-1.10f,Side);
    const auto g=point(1.13f,0,Side-.91f),h=point(1.13f,1.10f,Side);
    const auto rear=point(-1.65f,0,Side),front=point(1.40f,0,Side);
    const auto u=point(-.94f,-.54f,Side),v=point(-.94f,.54f,Side);
    const auto w=point(.61f,-.54f,Side),t=point(.61f,.54f,Side);
    const auto i=point(-.57f,-.31f,1.57f),j=point(-.57f,.31f,1.57f);
    const auto k=point(.57f,-.31f,1.57f),l=point(.57f,.31f,1.57f);
    const Point mesh[]={a,b,e,f,g,c,h,d,e,a, u,v,i,j,t,w,l,k, v,t,j,l,i,k,u,w,
        f,g,front,h,e, c,b,rear,a,d};
    static_assert(sizeof(mesh)/sizeof(Point)==Vertices);
    std::memcpy(dest,mesh,sizeof mesh);
}

// The close-up mesh has a separate topology with six octagonal rings,
// chamfered ends and a bevel around the foot. Keep its native tangent
// space and the same contact centre as the lower detail mesh.
inline void CloseShape(Point* dest,float cm){
    const auto x=Centre-cm;
    const auto ring=[&](float along,float radius,unsigned sector){
        constexpr float d=.70710678f;
        constexpr float y[]={0,-d,-1,-d,0,d,1,d},z[]={1,d,0,-d,-1,-d,0,d};
        return Model(x+along,Height+1.10f*radius*y[sector%8],Side+.91f*radius*z[sector%8]);
    };
    for(unsigned i=0;i<9;++i){
        dest[8+i*2]=ring(1.13f,1,i);dest[9+i*2]=ring(.77f,1,i);
        dest[26+i]=ring(.67f,.92f,i);dest[35+i]=ring(-.92f,.92f,i);
        dest[44+i]=ring(-1.02f,1,i);dest[53+i]=ring(-1.38f,1,i);
    }
    // UV boundaries split the stem into two ends and a wrap. Weld the
    // positions across these boundaries without changing their attributes.
    constexpr unsigned char stem[]={
        17,18,16,19,20,23,22,21, 4,12,5,13,14,21,22,23,15,7,11,3,2,6,19,10,18,17,1,20,16,8,9,0,
        5,6,4,4,4,7,0,3,0,2,1,0};
    constexpr float side[]={Side,2.02f,1.73f,1.56f};
    constexpr float height[]={.54f,.35f,.315f,.27f};
    constexpr float rear[]={-.94f,-.64f,-.60f,-.57f};
    for(unsigned i=0;i<sizeof stem;++i){
        const auto row=stem[i]%4;
        const float fraction=.5f*float(stem[i]/8);
        const float along=rear[row]+fraction*(.57f+.04f*(row==0)-rear[row]);
        const float h=(i==35||i==40)?.47f:(i==36||i==38)?.395f:height[row];
        dest[i<8?i:54+i]=Model(x+along,Height+((stem[i]&4)?h:-h),side[row]);
    }
    constexpr unsigned char caps[]={1,10,9,11,12,3,4,2,0,8,7,15,6,14,5,13,
                                  6,13,14,15,7,0,5,12,8,11,9,10,2,3,4,1};
    for(unsigned i=0;i<sizeof caps;++i){
        const bool inner=caps[i]>=8;
        const float end=i<16?(inner?1.40f:1.13f):(inner?-1.65f:-1.38f);
        dest[98+i]=ring(end,inner?.65f:1.f,caps[i]);
    }
}
inline constexpr ChargingHandleKL2::Mesh closeUp{4060,4600,3640,130,4126,168,CloseShape};
inline ChargingHandleKL2::Part handle{{FrameVertices,FrameTriangles,FirstVertex,Vertices,FirstTriangle,Triangles,Shape},3,
    Model(Centre-.125f,Height,Side),Model(24.6f,9.12f,2.03f),{.0091f,.011f,.0153f},.007f,&closeUp};
}
