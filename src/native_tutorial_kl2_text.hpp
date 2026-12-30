#pragma once
#include "locales.generated.hpp"
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <algorithm>

// Named native tutorials and explicit pickup input tokens only. Contextual
// prose, subtitles, ordinary menus and incidental letters stay native.
namespace NativeTutorialKL2Text {
struct Options {
    bool directVault=true;
    unsigned weaponHand=1;
    bool manualReload=false,physicalInventory=false;
    bool operator==(const Options& other)const{
        return directVault==other.directVault&&weaponHand==other.weaponHand&&
            manualReload==other.manualReload&&physicalInventory==other.physicalInventory;
    }
};
inline void NormalizePath(std::string& section,std::string& key){
    std::replace(section.begin(),section.end(),'\\','/');std::replace(key.begin(),key.end(),'\\','/');
    if(key.empty()){const auto slash=section.find_last_of('/');if(slash!=section.npos){key=section.substr(slash+1);section.resize(slash);}}
    else if(const auto slash=key.find_last_of('/');slash!=key.npos){section=key.substr(0,slash);key.erase(0,slash+1);}
}
inline bool CoverInstruction(std::string_view source){
    std::string lower(source);for(auto& c:lower)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
    const auto letter=[](char c){return c>='a'&&c<='z';};
    bool cover=false;for(std::size_t at=lower.find("cover");at!=lower.npos;at=lower.find("cover",at+5))
        if((!at||!letter(lower[at-1]))&&(at+5==lower.size()||!letter(lower[at+5]))){cover=true;break;}
    const bool input=lower.find("press")!=lower.npos||lower.find("hold")!=lower.npos||lower.find("tap ")!=lower.npos||lower.find("button")!=lower.npos||lower.find("{tapcover}")!=lower.npos;
    const bool ruCover=source.find(KL2Locale::u8_2)!=source.npos||source.find(KL2Locale::u8_3)!=source.npos||source.find(KL2Locale::u8_4)!=source.npos;
    const bool ruInput=source.find(KL2Locale::u8_5)!=source.npos||source.find(KL2Locale::u8_6)!=source.npos||source.find(KL2Locale::u8_7)!=source.npos||
        source.find(KL2Locale::u8_8)!=source.npos||source.find(KL2Locale::u8_9)!=source.npos||source.find(KL2Locale::u8_10)!=source.npos||
        source.find(KL2Locale::u8_11)!=source.npos||source.find(KL2Locale::u8_12)!=source.npos||source.find(KL2Locale::u8_13)!=source.npos||
        source.find(KL2Locale::u8_14)!=source.npos||source.find(KL2Locale::u8_15)!=source.npos;
    return (cover&&input)||(ruCover&&ruInput);
}
inline bool Tutorial(std::string_view section,std::string_view key){
    if(section=="AllLevels/Interface")return key=="TutorialWeaponLocate"||key=="TutorialShootCanister"||key=="TutorialWeaponReload"||key=="TutorialWeaponSwitch";
    constexpr std::string_view suffix="/IngameBriefing";
    if(section.size()>160||section.size()<suffix.size()||section.substr(section.size()-suffix.size())!=suffix||key.size()>128)return false;
    return key.size()>20&&key[0]=='L'&&key[1]>='0'&&key[1]<='9'&&key[2]>='0'&&key[2]<='9'&&key.substr(3,16)=="_IngameBriefing_";
}
inline bool Obsolete(std::string_view key){
    return key.find("_Cover")!=key.npos||key.find("_Aim")!=key.npos||key.find("_PointOfInterest")!=key.npos||
           key.find("_LookAtKane")!=key.npos||key.find("_CamSide")!=key.npos||key.find("_Weapon")!=key.npos||key.find("_Vault")!=key.npos;
}
inline std::string Rewrite(std::string_view key,std::string_view source,const Options& o){
    // Original prose remains untouched for every ordinary tutorial/language.
    // Only replaced VR mechanics need new prose. Own text supports Russian
    // script and English fallback; no original localization resource is bundled.
    bool ru=false;for(std::size_t i=0;i+1<source.size();++i){const auto c=static_cast<unsigned char>(source[i]);if((c==0xD0||c==0xD1)&&(static_cast<unsigned char>(source[i+1])&0xC0)==0x80){ru=true;break;}}
    if(o.physicalInventory){
        if(key=="TutorialWeaponSwitch"||key.find("_SwapWeapon")!=key.npos)return ru?
            KL2Locale::u8_16:
            "Release Grip behind either shoulder to store a weapon. Squeeze Grip there to draw it.";
        if(key.find("_PickupWeapon")!=key.npos||key.find("_Weapon")!=key.npos)return ru?
            KL2Locale::u8_17:
            "Hold Grip near a weapon to pick it up. Release Grip during a swing to throw it.";
        if(key.find("_Aim")!=key.npos)return ru?
            KL2Locale::u8_18:
            "Aim with either hand and fire with its trigger. Use your free hand to grip the foregrip.";
    }
    if(key.find("_PointOfInterest")!=key.npos||key.find("_LookAtKane")!=key.npos)return ru?
        KL2Locale::u8_19:
        "VR: hold Y to show the interface and the game's points of interest.";
    if(key.find("_Aim")!=key.npos)return ru?
        (o.weaponHand==0?KL2Locale::u8_20:KL2Locale::u8_21):
        (o.weaponHand==0?"VR: aim by pointing your weapon hand. Left trigger: fire.":"VR: aim by pointing your weapon hand. Right trigger: fire.");
    if(key.find("_CoverSwitch")!=key.npos)return ru?
        (o.directVault?KL2Locale::u8_22:KL2Locale::u8_23):
        (o.directVault?"VR: move with the left stick and lean physically to peek. Hold B near a low obstacle to vault.":"VR: hold B and move the left stick to traverse cover. Tap B to leave cover.");
    if(key.find("_Cover")!=key.npos||key.find("_Vault")!=key.npos)return ru?
        (o.directVault?KL2Locale::u8_24:KL2Locale::u8_25):
        (o.directVault?"VR: face a nearby low obstacle and hold B to vault. Tap B to crouch or stand.":"VR: hold B to enter cover. Hold B and move the left stick to traverse or vault. Tap B to leave cover.");
    if(key.find("_Weapon")!=key.npos)return ru?KL2Locale::u8_26:"VR: look around to find weapons. Grip / X: pick up a nearby weapon. Hold Y for controller hints.";
    return ru?KL2Locale::u8_27:"VR: look around by turning your head. Right stick: turn. Camera shoulder switching is not needed.";
}
inline bool Russian(std::string_view text){for(unsigned char c:text)if(c==0xD0||c==0xD1)return true;return false;}
inline const char* Button(std::string_view token,std::string_view key,const Options& o){
    if(token=="TapObjectView")return "Y (hold)";
    if(token=="HoldPointOfInterest"||token=="HoldObjectView"||token=="HoldObjective")return "Y";
    if(o.physicalInventory){
        if(token=="TapUse"||token=="HoldUse"||token=="TapCloseCombat"||token=="HoldCloseCombat")return "Y";
        if(token=="TapReload")return "X / A";
        if(token=="TapCycleWeapon"||token=="HoldCycleWeapon")return "Grip (shoulder)";
        if(token=="TapPickupWeapon"||token=="HoldPickupWeapon")return "Grip";
        if(token=="TapFire"||token=="HoldFire")return "Trigger";
        if(token=="HoldSprint"||token=="HoldSprint2")return "Left stick click";
    }
    if(token=="TapUse"||token=="TapCloseCombat")return "X";
    if(token=="TapReload")return "A";
    if(token=="TapCycleWeapon")return "Y";
    if(token=="TapPickupWeapon")return "Grip / X";
    if(token=="TapFire")return o.weaponHand==0?"Left trigger":"Right trigger";
    if(token=="HoldSprint")return "A + Left stick";
    if(token=="HoldCrouch")return "B";
    if(token=="TapCover")return o.directVault?"B (hold)":"B";
    if(token=="HoldMoveForward"||token=="AnalogMoveY")return "Left stick";
    if(token=="AnalogMoveX")return key.find("_Crouch")!=key.npos?"B":"Left stick";
    if(token=="AnalogPointerX")return "Right stick";
    return nullptr;
}
// Strict UTF-8, no native private-font keyboard glyphs, controls or dangling
// tags. These are string views into copied game text, never native writes.
inline bool Utf8(std::string_view text,bool actionGlyphs=false){
    for(std::size_t i=0;i<text.size();){
        const auto c=static_cast<unsigned char>(text[i++]);std::uint32_t cp=c,min=0;unsigned extra=0;
        if(c<128){if((c<32&&c!='\n'&&c!='\r'&&c!='\t')||c==127)return false;continue;}
        if(c>=0xC2&&c<=0xDF){cp=c&31;extra=1;min=0x80;}
        else if(c>=0xE0&&c<=0xEF){cp=c&15;extra=2;min=0x800;}
        else if(c>=0xF0&&c<=0xF4){cp=c&7;extra=3;min=0x10000;}else return false;
        if(text.size()-i<extra)return false;
        while(extra--){const auto next=static_cast<unsigned char>(text[i++]);if((next&0xC0)!=0x80)return false;cp=cp*64+(next&63);}
        if(cp<min||cp>0x10FFFF||(cp>=0xD800&&cp<=0xDFFF)||
           (cp>=0xE000&&cp<=0xF8FF&&!(actionGlyphs&&cp==0xE100))||cp>=0xF0000)return false;
    }
    return true;
}
inline bool NavigationHint(std::string_view section,std::string_view source){
    return section=="AllLevels/Interface"&&(source.find("{HoldPointOfInterest}")!=source.npos||
        source.find("{HoldObjectView}")!=source.npos||source.find("{HoldObjective}")!=source.npos);
}
// Production uses this for owned pickup localization before font layout.
// Preserve native key decoration and caption; never replace ordinary prose.
inline bool ActionKey(std::string_view source,char button,std::string& output){
    if((button!='X'&&button!='A'&&button!='B')||source.empty()||source.size()>512)return false;
    constexpr std::string_view mark="\xEE\x84\x80";
    std::size_t first=0;while(first<source.size()&&(source[first]==' '||source[first]=='\t'))++first;
    std::size_t begin=first,end=first;
    if(source.substr(first,mark.size())==mark){begin+=mark.size();end=source.find(mark,begin);if(end==source.npos||end==begin||end-begin>24)return false;}
    else if(source.substr(first,17)=="{TapPickupWeapon}"){end=first+17;}
    else if(source.substr(first,8)=="{TapUse}"){end=first+8;}
    else if(first<source.size()&&source[first]=='{')return false;
    else if(first<source.size()&&(source[first]=='X'||source[first]=='A'||source[first]=='B')&&(first+1==source.size()||source[first+1]==' '))end=first+1;
    else return false;
    if(end-begin==1&&source[begin]==button)return false;
    output=source;output.replace(begin,end-begin,1,button);return true;
}
inline bool ContextActionLabel(std::string_view source,std::string& output,bool shield=false,bool recovery=false,
                               bool physical=false,bool weaponPickup=false){
    constexpr std::string_view marker="\xEE\x84\x80";
    const char* use=recovery?"B":!physical?"X":weaponPickup?"Grip":"Y";
    const char* melee=shield?"A":physical?"Y":"X";
    const auto button=[&](std::string_view key)->const char*{
        if(key=="TapPickupWeapon"||key=="HoldPickupWeapon")return physical&&!recovery?"Grip":use;
        if(key=="TapUse"||key=="HoldUse"||key=="TapPickup")return use;
        if(key=="TapCloseCombat"||key=="HoldCloseCombat")return melee;
        if(recovery&&(key=="TapCover"||key=="HoldCover"||key=="HoldCrouch"))return "B";
        if(key=="TapReload")return physical?"X / A":"A";
        if(key=="TapCycleWeapon")return physical?"Grip":"Y";
        if(key=="HoldPointOfInterest"||key=="HoldObjectView"||key=="TapObjectView"||key=="HoldObjective")return "Y";
        return nullptr;
    };
    std::string next;next.reserve(source.size());
    bool changed=false;
    const auto glyph=[&](const char* mapped){next+=marker;next+=mapped;next+=marker;changed=true;};
    for(std::size_t i=0;i<source.size();){
        if(source[i]=='{'){
            const auto end=source.find('}',i+1);
            if(end==source.npos)return false;
            const auto* mapped=button(source.substr(i+1,end-i-1));
            if(mapped)glyph(mapped);
            else next+=source.substr(i,end-i+1);
            i=end+1;continue;
        }
        if(source.substr(i,marker.size())==marker){
            const auto begin=i+marker.size(),end=source.find(marker,begin);
            if(end==source.npos)return false;
            const auto key=source.substr(begin,end-begin);
            if(key=="E"||key=="F"||(recovery&&key=="C"))glyph(key=="F"&&!recovery?melee:use);
            else next+=source.substr(i,end+marker.size()-i);
            i=end+marker.size();continue;
        }
        next+=source[i++];
    }
    if(!changed){
        const auto start=source.find_first_not_of(" \t");
        if(start==source.npos||(source[start]!='E'&&source[start]!='F'&&!(recovery&&source[start]=='C')))return false;
        if(start+1<source.size()&&source[start+1]!=' '&&source[start+1]!=':'&&source[start+1]!='\t')return false;
        next=source.substr(0,start);
        glyph(source[start]=='F'&&!recovery?melee:use);
        next+=source.substr(start+1);
    }
    output=std::move(next);return true;
}
inline bool RecoveryLabel(std::string_view source,std::string& output){
    constexpr std::string_view marker="\xEE\x84\x80";
    std::size_t start=std::string_view::npos,size=0;
    for(const auto key:{std::string_view("{TapCover}"),std::string_view("{HoldCrouch}"),
                        std::string_view("{HoldCover}"),std::string_view("{TapUse}")}){
        if((start=source.find(key))!=source.npos){size=key.size();break;}
    }
    if(start==source.npos){
        // Native localization can already have resolved the keyboard glyph.
        // Replace the isolated C/E inside the original key caption or prose.
        for(std::size_t i=0;i<source.size();++i){
            if(source[i]!='C'&&source[i]!='E')continue;
            const auto word=[](unsigned char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||c>=128;};
            const bool keyed=i>=marker.size()&&source.substr(i-marker.size(),marker.size())==marker&&source.substr(i+1,marker.size())==marker;
            if(keyed||((i==0||!word(source[i-1]))&&(i+1==source.size()||!word(source[i+1])))){start=i;size=1;break;}
        }
    }
    if(start==source.npos)return false;
    output=source;output.replace(start,size,1,'B');return true;
}
inline bool Adapt(std::string_view section,std::string_view key,std::string_view source,const Options& o,std::string& output){
    if(source.empty()||source.size()>2048||o.weaponHand>1)return false;
    if(o.physicalInventory&&section=="AllLevels/Interface/UseActions"&&key.substr(0,11)=="CloseCombat"){
        output.clear();return true;
    }
    if(o.directVault&&section=="AllLevels/Interface"&&CoverInstruction(source)){
        output=Russian(source)?KL2Locale::u8_28:"Tap B to crouch or stand. Hold B near a low obstacle to vault.";return true;
    }
    if(section=="AllLevels/Interface/UseActions"&&(key=="DownNotDeadGetUp"||key=="DownNotDeadGetUpInCover"))
        return RecoveryLabel(source,output);
    if(section=="AllLevels/Interface"&&key=="TutorialWeaponLocate"){output.clear();return true;}
    if(o.physicalInventory&&Tutorial(section,key)&&key.find("Reload")!=key.npos){
        if(!Utf8(source,true))return false;
        output=Russian(source)?
            KL2Locale::u8_29:
            "Press X or A to reload. With two weapons, X reloads the left and A the right.";
        return true;
    }
    if(o.manualReload&&Tutorial(section,key)&&(key.find("Reload")!=key.npos||key=="TutorialWeaponReload")){
        output=Russian(source)?KL2Locale::u8_30:"Tap A to eject the magazine.";return true;
    }
    if(section=="AllLevels/Interface/UseActions"&&(key.substr(0,6)=="PickUp"||(key.substr(0,10)=="Throwable_"&&key.find("_PickUp")!=key.npos))){
        if(o.physicalInventory)return Utf8(source,true)&&ContextActionLabel(source,output,false,false,true,key=="PickUpWeaponNoText");
        std::string changed;if(!Utf8(source)||!ActionKey(source,'X',changed))return false;
        const auto at=changed.find_first_not_of(" \t");if(at==changed.npos||changed[at]!='X')return false;
        changed.replace(at,1,"\xEE\x84\x80" "X" "\xEE\x84\x80");output=std::move(changed);return true;
    }
    if((!Tutorial(section,key)&&!NavigationHint(section,source))||source.empty()||source.size()>2048||!Utf8(source)||o.weaponHand>1)return false;
    if(!Tutorial(section,key)&&NavigationHint(section,source)){
        std::string next(source);
        for(const auto token:{"{HoldPointOfInterest}","{HoldObjectView}","{HoldObjective}"}){
            std::size_t at=0;while((at=next.find(token,at))!=next.npos){
                const auto length=std::char_traits<char>::length(token);std::size_t end=at+length;
                while(end<next.size()&&next[end]==' ')++end;
                next.replace(at,end-at,"Y (hold) ");at+=9;
            }
        }output=std::move(next);return true;
    }
    if(Tutorial(section,key)&&(Obsolete(key)||(o.physicalInventory&&
       (key=="TutorialWeaponSwitch"||key.find("_PickupWeapon")!=key.npos||key.find("_SwapWeapon")!=key.npos)))){
        output=Rewrite(key,source,o);return true;
    }
    std::string next;next.reserve(source.size()+32);bool changed=false;
    for(std::size_t i=0;i<source.size();){
        if(source[i]=='}')return false;
        if(source[i]!='{'){next+=source[i++];continue;}
        const auto end=source.find('}',i+1);if(end==source.npos||end-i>48)return false;
        const auto* label=Button(source.substr(i+1,end-i-1),key,o);if(!label)return false;
        next+=label;changed=true;i=end+1;
    }
    if(!changed||next.size()>2048)return false;output=std::move(next);return true;
}
}
