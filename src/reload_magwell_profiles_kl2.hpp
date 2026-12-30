#pragma once
#include <cstring>
#include "native_weapon_kl2_math.hpp"
#include <cmath>

// Measured from the original installed L01/L08/F01 frame vertices. The
// bone-wide frame boxes contain proxies/other parts and cannot locate ports.
// Match both raw frame/clip definitions and cumulative binds before using a
// measured plane. No runtime vertex-resource layout is inferred here.
namespace ReloadMagwellProfilesKL2 {
using namespace NativeCameraMath;namespace M=NativeWeaponKL2Math;
struct Signature {Vec3 centre{},half{};CameraPose bind{};};
struct Profile {Signature frame{},clip{};float mouthFromClipCentre=0;const char* name=nullptr;bool magazineOnly=false;unsigned feedAxis=1;};
inline const Profile* Profiles(unsigned& count){
    static const Profile profiles[]={
        {{{-.904759049f,-7.92223835f,-.444412231f},{1.88514459f,13.5438337f,13.1330423f},
          {{{.985348284f,-.170446888f,-.006053562f},{.170542806f,.985073686f,.023345361f},{-.001984061f,.024035702f,-.999709129f}},{13.9417219f,5.18564987f,-.330612540f}}},
         {{-.803302467f,-13.2413588f,-.339361727f},{.826317132f,8.79759693f,1.66699314f},
          {{{.985348284f,-.170446888f,-.006053594f},{.170542806f,.985073686f,.023345361f},{-.001984092f,.024035707f,-.999709129f}},{11.4332533f,6.22163582f,-.279677063f}}},
         3.50971040f,"original_mac10"},
        {{{-.037603378f,.964423656f,8.71274090f},{2.96658421f,11.0640869f,17.6935616f},
          {{{.985348284f,-.170446724f,-.006053708f},{.170542642f,.985073686f,.023345366f},{-.001984207f,.024035731f,-.999709129f}},{13.2956686f,1.23766553f,.634154379f}}},
         {{-.037601590f,-5.12876892f,-.095453978f},{1.36033928f,4.52220535f,2.41267657f},
          {{{.995913029f,.090316936f,.000194907f},{-.090295359f,.995622993f,.024116674f},{-.001984090f,.024035709f,-.999709129f}},{22.4737644f,5.71037722f,.723475516f}}},
         2.69929223f,"original_raked_smg"},
        // AK74 L08 and F01 have identical authored geometry and binds. The
        // receiver's lower lip is measured inside the clip cross-section;
        // the stock/trigger guard and shadow proxy cannot define its well.
        {{{1.23284340f,-1.67260790f,15.4519138f},{3.14069986f,12.8210545f,47.3318710f},
          {{{.985348344f,-.170446560f,-.006053722f},{.170542493f,.985073745f,.023345362f},{-.001984225f,.024035731f,-.999709189f}},{13.3829012f,1.74153614f,.646095514f}}},
         {{.660840511f,-2.03879523f,.433741927f},{1.03434932f,9.54200649f,4.15462112f},
          {{{.965103209f,.261833072f,.004379748f},{-.261862189f,.964813828f,.023716446f},{-.001984108f,.024035709f,-.999709129f}},{24.4586105f,-2.79675555f,1.05127597f}}},
         5.84374807f,"original_ak74"},
        // Original Hawk bullpup has only frame and clip: no slide bone.
        {{{-27.4797592f,-0.7977705f,0.0722517967f},{40.1593018f,14.2920561f,2.05378842f},{{{-7.14191992e-05f,-0.0477046371f,0.998861492f},{0.167434543f,0.984760165f,0.0470431447f},{0.985883176f,-0.16724728f,-0.00791707356f}},{38.670742f,0.474207997f,0.775752783f}}},{{-0.0266931057f,-1.48886919f,-0.0498315096f},{4.66348553f,7.38339567f,1.23822224f},{{{-7.14191992e-05f,-0.0477046371f,0.998861492f},{0.167434543f,0.984760165f,0.0470431447f},{0.985883176f,-0.16724728f,-0.00791707356f}},{-7.48036623f,1.63181698f,0.980245709f}}},5.75549428f,"original_hawk_bullpup",true},
        // Type88 ammunition box feeds upward along Y despite its wider X.
        {{{-0.152402401f,-1.70189857f,22.3405876f},{9.18684578f,15.9161949f,58.5610771f},{{{0.985348284f,-0.170446724f,-0.00605384447f},{0.170542657f,0.985073686f,0.0233453643f},{-0.001984342f,0.0240357537f,-0.999709129f}},{14.806119f,1.61135185f,-0.148991689f}}},
         {{-0.0569643974f,1.26616192f,-0.306101799f},{9.69589996f,6.57851458f,3.82167959f},{{{0.985348284f,-0.170446724f,-0.00605384447f},{0.170542657f,0.985073686f,0.0233453643f},{-0.001984342f,0.0240357537f,-0.999709129f}},{25.3001194f,-2.57259178f,0.774016201f}}},
         3.28858475f,"original_type88_box",true,1},
        // QBU88 front receiver lip; the actual clip and bolt are separate.
        {{{-0.0526287556f,3.71627212f,9.31488037f},{2.59911752f,10.9952507f,44.9724655f},{{{0.985348344f,-0.17044656f,-0.00605372153f},{0.170542493f,0.985073745f,0.0233453624f},{-0.00198422535f,0.0240357313f,-0.999709189f}},{13.0719318f,1.79532814f,0.64800781f}}},
         {{0.283865273f,-5.87450314f,-0.453976393f},{0.812712491f,3.83207726f,3.19118905f},{{{0.985348344f,-0.17044656f,-0.00605360279f},{0.170542493f,0.985073745f,0.0233453624f},{-0.00198410847f,0.0240357108f,-0.999709189f}},{-1.63071251f,9.19781399f,1.39143753f}}},
         1.63844411f,"original_qbu88",false,1}
    };count=unsigned(sizeof(profiles)/sizeof(profiles[0]));return profiles;
}
inline bool Same(Vec3 a,Vec3 b){return Finite(a)&&Finite(b)&&std::fabs(a.x-b.x)<=.0001f&&std::fabs(a.y-b.y)<=.0001f&&std::fabs(a.z-b.z)<=.0001f;}
inline bool Same(const Signature& a,const Signature& b){return Same(a.centre,b.centre)&&Same(a.half,b.half)&&Same(a.bind.position,b.bind.position)&&
    Same(a.bind.basis.forward,b.bind.basis.forward)&&Same(a.bind.basis.up,b.bind.basis.up)&&Same(a.bind.basis.right,b.bind.basis.right);}
// L02 Police Hawk side handle. Its long axis points out of the
// receiver (-mesh Z). The sawn-off uses a different bind and slide.
inline bool PoliceHawkSlide(const Signature& slide){
    static constexpr Signature police{
        {2.446474f,2.334054f,-23.943691f},{1.15381f,.879006f,.139098f},
        {{{.985348f,-.170447f,-.006054f},{.170543f,.985074f,.023345f},{-.001984f,.024036f,-.999709f}},
         {57.035286f,-.700394f,.672621f}}};
    return Same(slide,police);
}
inline Vec3 PoliceHawkInset(const Basis& bone,float units){
    return Scale(bone.right,-.0035f*units);
}
inline float SlideDistance(float travel,bool police){
    // In receiver coordinates the rear edge starts at 32.27 cm and
    // the guide ends at 26.65 cm. Keep a millimetre of engagement.
    return police?std::min(travel,.055f):travel;
}
inline bool NamedBox(const Signature& frame,const Signature& clip,const char* name){
    unsigned count=0;const auto* profiles=Profiles(count);
    for(unsigned i=0;i<count;++i)if(profiles[i].magazineOnly&&
        std::strcmp(profiles[i].name,name)==0&&Same(frame,profiles[i].frame)&&Same(clip,profiles[i].clip))return true;
    return false;
}
inline bool Bullpup(const Signature& frame,const Signature& clip){return NamedBox(frame,clip,"original_hawk_bullpup");}
inline bool Type88(const Signature& frame,const Signature& clip){return NamedBox(frame,clip,"original_type88_box");}
inline bool MagazineOnly(const Signature& frame,const Signature& clip){
    unsigned count=0;const auto* profiles=Profiles(count);
    for(unsigned i=0;i<count;++i)if(profiles[i].magazineOnly&&Same(frame,profiles[i].frame)&&Same(clip,profiles[i].clip))return true;
    return false;
}
inline bool Mouth(const Signature& frame,const Signature& clip,const CameraPose& currentClipBone,CameraPose& output,const char** profileName=nullptr,unsigned* feedAxis=nullptr){
    if(!ValidatePose(currentClipBone,.05f))return false;
    unsigned count=0;const auto* profiles=Profiles(count);
    for(unsigned i=0;i<count;++i){if(Same(frame,profiles[i].frame)&&Same(clip,profiles[i].clip)){
        auto next=currentClipBone;
        auto local=clip.centre;const auto axis=profiles[i].feedAxis;
        if(axis==0)local.x+=profiles[i].mouthFromClipCentre;else if(axis==1)local.y+=profiles[i].mouthFromClipCentre;else if(axis==2)local.z+=profiles[i].mouthFromClipCentre;else return false;
        next.position=Add(currentClipBone.position,M::Transform(currentClipBone.basis,local));
        if(!ValidatePose(next,.05f))return false;output=next;if(profileName)*profileName=profiles[i].name;if(feedAxis)*feedAxis=axis;return true;
    }}return false;
}
}
