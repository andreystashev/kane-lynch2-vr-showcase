#pragma once
#include "charging_handle_kl2.hpp"

// Hawk Bullpup / Buqiang 300BP. Its five-node rig contains no movable
// bolt. Reuse the receiver's own capped octagonal strip for a cocking
// tab in the opening under the carry handle. Only POSITION0 changes.
namespace BullpupBoltKL2 {
using SmgBoltKL2::Point;
using ChargingHandleKL2::Model;
constexpr unsigned FrameVertices=1274,FrameTriangles=1446;
constexpr unsigned FirstVertex=336,Vertices=32,FirstTriangle=344,Triangles=26;
constexpr float Centre=10.55f,Height=16.05f,Midline=-.84f,Stroke=7.5f;
inline void Shape(Point* dest,float cm){
    // The original front cap, rim and rear cap have independent UV seams.
    // Weld their positions exactly. The foot enters the receiver and the
    // beveled top flares out for a two-sided finger purchase.
    struct Corner {float height,side;};
    constexpr Corner rim[]={{14.05f,-.71f},{14.6f,-1.11f},{17.09f,-2.03f},{17.62f,-1.54f},
                            {17.62f,1.54f},{17.09f,2.03f},{14.6f,1.11f},{14.05f,.71f}};
    constexpr unsigned char map[Vertices]={
        1,2,0,3,7,4,5,6, 0,8,1,9,2,10,11,3,4,12,5,13,14,6,15,7, 12,11,13,10,9,14,15,8};
    for(unsigned i=0;i<Vertices;++i){
        const auto corner=rim[map[i]&7];
        const float face=(map[i]&8)?-.76f:.76f;
        const float rake=.10f*(corner.height-Height);
        dest[i]=Model(Centre+face+rake-cm,corner.height,Midline+corner.side);
    }
}
inline ChargingHandleKL2::Part handle{{FrameVertices,FrameTriangles,FirstVertex,Vertices,FirstTriangle,Triangles,Shape},17,
    Model(Centre,Height,Midline),Model(-6.75f,12.61f,-2.51f),{.0203f,.016f,.008f},.016f};
}
