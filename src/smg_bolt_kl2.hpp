#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

// Only the next matching indexed draw of an owned frame may consume this.
// Never edit an original VB, the resource table, or a shared weapon pose.
namespace SmgBoltKL2 {
struct Point {float x,y,z;};
struct Draw {
    unsigned vertices,triangles;
    Point points[1847];
};
inline thread_local Draw next{};
inline unsigned Triangles(unsigned n){
    switch(n){
    case 1847:return 2387;
    case 1423:return 1494;
    case 1638:return 1730;
    case 1807:return 1648; // Nianshi 700
    case 1794:return 1682; // suppressed 500
    case 1704:return 1598; // 500
    default:return 0;
    }
}
inline bool Moving(unsigned n,unsigned i){
    if(n==1807)return i-549u<4||i-1061u<4||i-1485u<4||i-1641u<4||i-1761u<4;
    if(n==1794)return i-104u<36;
    if(n==1704)return i-92u<36;
    if(n==1847)return i>=1765&&i<=1798;
    return (n==1423||n==1638)&&((i>=496&&i<=505)||(i>=1119&&i<=1186));
}
inline bool Prepare(const unsigned char* data,unsigned n,float metres){
    next.vertices=0;
    if(!(metres>0&&metres<=.15f)||!Triangles(n))return false;
    const bool side=n==1847;
    // The SA61's two buttons run the length of the side slots. The
    // measured 75 mm controller stroke maps to 105 mm of visible travel.
    const float travel=side?std::min(metres*140.f,10.5f):std::min(metres*100.f,(n==1423||n==1638)?5.0f:7.5f);
    for(unsigned i=0;i<n;i++){
        auto& p=next.points[i];
        std::memcpy(&p,data+40*i,sizeof p);
        if(!(std::fabs(p.x)<(n==1807?52:50)&&std::fabs(p.y)<20&&std::fabs(p.z)<5))return false;
        if(!Moving(n,i))continue;
        // Each island is disconnected in the original index buffer. Reject
        // other LODs and exports even if the vertex count happens to match.
        if(side){
            if(p.x<29.6f||p.x>31.95f||p.y<6.1f||p.y>8.5f||
               (i<1782?(p.z<-2.21f||p.z>-1.1f):(p.z<2.7f||p.z>3.8f)))return false;
        }else if(n==1807){
            if(p.x<19.1f||p.x>23.5f||p.y<6.45f||p.y>7.7f||p.z<-1.5f||p.z>-.5f)return false;
        }else if(n==1794||n==1704){
            if(p.x<16.f||p.x>18.15f||p.y<8.25f||p.y>10.45f||p.z<.15f||p.z>1.5f)return false;
        }else if(p.x<17.8f||p.x>19.8f||p.y<8.1f||p.y>9.8f||p.z<-.3f||p.z>1.45f)return false;
        p.x-=.985348f*travel;p.y+=.170447f*travel;p.z+=.006054f*travel;
    }
    next.triangles=Triangles(n);
    next.vertices=n;
    return true;
}
}
