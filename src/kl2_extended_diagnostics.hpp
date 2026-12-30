#pragma once
#include "kl2_compatibility_report.hpp"
#include "kl2_low_violence_observe.hpp"
#include "native_hands_kl2_profile.hpp"
#include "native_weapon_integration_kl2_profile.hpp"
#include "reload_blocked_count_kl2.hpp"
#include "reload_native_cleanup_kl2.hpp"
#include "reload_native_ready_kl2.hpp"
#include "reload_native_request_kl2.hpp"
#include <array>

namespace Kl2ExtendedDiagnostics {
namespace Layout=Kl2NativeStartLayout;
using Kl2LowViolenceRun::Sample;
using Kl2CompatibilityReport::Handle;
using Kl2CompatibilityReport::Report;

enum Feature { Menu, Loading, Camera, Renderer, Movement, Hands, Weapon, Fire, Reload, Throw, Count };
struct Item {const char* id;const char* name;const char* evidence;};
inline constexpr std::array<Item,Count> Items{{
    {"menu","Menu and pause","Open the main menu or pause the game."},
    {"loading","Mission loading","Start the first campaign mission and enter gameplay."},
    {"camera","Player camera","Enter the mission and look around."},
    {"renderer","Native view and renderer","Enter the mission so the game binds a scene view to the player camera."},
    {"movement","Player movement","Walk several steps in the mission."},
    {"hands","Skeleton and hand attachments","Reach gameplay so the player skeleton and native hand attachments are present."},
    {"weapon","Weapon ownership","Hold the starter weapon, or equip one if necessary."},
    {"fire","Firing and collision data","Aim at a wall and fire a few shots with the same weapon."},
    {"reload","Native reload","With spare ammo, reload the same weapon after firing and wait for the animation to finish."},
    {"throw","Native throwable (optional)","If you encounter a canister or tank, hold it for a second, then throw it."}
}};

enum class Check { Pending, Match, Mismatch, Unreadable };
using Checks=std::array<Check,Count>;

template<class Read>
Checks CheckSites(const Read& reader,std::uint32_t base,const Layout::Layout& p,
                  const char* source,Report* report){
    Checks checks;checks.fill(Check::Match);
    bool unreadable=false;
    std::string checkedRvas;
    const auto read=[&](std::uint32_t rva,void* out,std::size_t bytes){
        const bool ok=reader(rva,out,bytes);
        if(report){
            if(!checkedRvas.empty())checkedRvas+=',';
            checkedRvas+='['+std::to_string(rva)+','+std::to_string(bytes)+','+(ok?"true":"false")+']';
        }
        unreadable|=!ok;
        return ok;
    };
    const auto absolute=[&](std::uint64_t at,void* out,std::size_t bytes){
        return at>=base&&at-base<=UINT32_MAX&&read(static_cast<std::uint32_t>(at-base),out,bytes);
    };
    const auto match=[&](std::uint32_t rva,const void* expected,std::size_t bytes){
        std::array<unsigned char,128> found{};
        return bytes<=found.size()&&read(rva,found.data(),bytes)&&!std::memcmp(found.data(),expected,bytes);
    };
    const auto record=[&](Feature feature,const char* check,std::uint32_t rva,bool result){
        const auto state=result?Check::Match:unreadable?Check::Unreadable:Check::Mismatch;
        if(state==Check::Mismatch||checks[feature]==Check::Match)checks[feature]=state;
        if(report)report->Write(std::string("{\"event\":\"profile_check\",\"source\":\"")+source+"\",\"feature\":\""+
            Items[feature].id+"\",\"check\":\""+check+"\",\"representativeRva\":"+std::to_string(rva)+
            ",\"match\":"+(result?"true":"false")+",\"unreadable\":"+(unreadable?"true":"false")+
            ",\"readsRvaLengthReadable\":["+checkedRvas+"]}");
        checkedRvas.clear();unreadable=false;
    };
    record(Menu,"gui_window_stack",p.menu.getElements,NativeMenuKL2::Profile(base,absolute,p.menu));
    record(Loading,"loading_state_writes",p.loading.setActive,NativeLoadingKL2::Profile(base,absolute,0,p.loading));
    record(Camera,"camera_copy_and_gpu",p.camera.copy,Layout::CameraCore(read,base,p.camera));
    record(Camera,"camera_getters",p.camera.playerGetter,Layout::CameraAnchors(read,p.camera));
    record(Renderer,"view_call_sites",p.stereo.bindSite,Layout::StereoSites(read,p.stereo));
    record(Renderer,"view_dispatch_slots",p.stereo.bind.slot,Layout::StereoSlots(read,base,p.stereo));
    record(Renderer,"view_registration",p.stereo.addCamera,Layout::StereoRegistration(read,base,p));
    record(Renderer,"render_thread_fence",p.fence.dispatch,Layout::RendererFenceSites(read,base,p.fence));
    record(Movement,"ground_movement_dispatch",p.movement.groundType+0x78,
        Layout::Pointer(read,p.movement.groundType+0x78,base,p.movement.integrate));
    record(Hands,"skeleton_palette",p.skeleton.paletteStore,NativeHandsKL2Profile::SkeletonSites(read,base,p));
    record(Hands,"geometry_binders",p.skeleton.geometryBinder[0],NativeHandsKL2Profile::GeometrySites(read,base,p));
    record(Hands,"actor_attachments",p.skeleton.attachActor,NativeHandsKL2Profile::AttachmentSites(read,base,p));
    record(Weapon,"held_weapon_integration",p.weaponIntegration.rigidBinder,NativeWeaponIntegrationKL2Profile::Sites(read,base,p));
    record(Fire,"room_collision",p.collision.roomRay,NativeProjectileKL2Collision::RaySites(read,base,p.collision));
    record(Reload,"reload_action",p.reload.start,NativeReloadKL2Profile::ActionSites(read,base,p.reload));
    record(Reload,"ammo_access",p.reload.getCount,NativeReloadKL2Profile::AmmoSites(read,base,p));
    record(Reload,"ammo_write_guard",p.reload.fireCall,ReloadBlockedCountKL2::Profile(match,p.reload));
    record(Reload,"native_request",p.manualReload.request,ReloadNativeRequestKL2::Profile(match,p));
    record(Reload,"native_ready",p.manualReload.readyGetter,ReloadNativeReadyKL2::Profile(match,p));
    record(Reload,"native_cleanup",p.manualReload.clearGate,ReloadNativeCleanupKL2::Profile(match,p));
    record(Reload,"magazine_descriptor",p.reloadRender.descriptor,NativeReloadKL2Profile::DescriptorSites(read,base,p.reloadRender));
    record(Reload,"magazine_render",p.reloadRender.renderGlobal,NativeReloadKL2Profile::RenderSites(read,base,p));
    record(Throw,"release_and_physics",p.throwable.releaseCall,NativeThrowableKL2Ownership::Sites(read,base,p.throwable));
    return checks;
}

inline const char* Flag(bool value){return value?"true":"false";}
class Progress {
    Sample previous_;
    std::uint64_t reloadUntil_=0,throwUntil_=0;
    int reloadAmmo_=-1,reloadReserve_=-1;
    bool loadingSeen_=false,reloadActionSeen_=false,throwActionSeen_=false;
    std::uint32_t throwItem_=0;
public:
    std::array<bool,Count> observed{};
    bool mission=false,resourcesComplete=false,pauseOrMenu=false;
    bool shot=false,room=false,shotSource=false,throwHeld=false;
    bool reloadAction=false;
    Sample current;
    void Update(const Sample& now,std::uint32_t reloadType,std::uint64_t tick){
        current=now;
        pauseOrMenu|=now.menuDepth>0;
        observed[Menu]=pauseOrMenu;
        loadingSeen_|=now.loadingActive==1;
        resourcesComplete|=now.loadingComplete;
        const bool playing=now.loadingActive==0&&now.menuDepth==0&&now.player&&now.pose;
        mission|=playing;
        observed[Loading]|=loadingSeen_&&playing;
        observed[Camera]|=playing&&now.camera&&now.geometry;
        observed[Renderer]|=playing&&now.draw&&now.leftView&&now.viewOwnsCamera;
        observed[Hands]|=playing&&now.leftHand&&now.rightHand&&now.rig;
        observed[Weapon]|=playing&&(now.leftItem||now.rightItem)&&now.weaponBacklink&&now.weaponMethods;
        room|=playing&&now.collisionRoom;
        shotSource|=playing&&now.shotSource;
        if(!playing||!previous_.playerIdentity||now.playerIdentity!=previous_.playerIdentity||
           now.cameraIdentity!=previous_.cameraIdentity){
            reloadUntil_=throwUntil_=0;
            reloadActionSeen_=throwActionSeen_=false;throwItem_=0;
            previous_=playing?now:Sample{};
            return;
        }
        const auto delta=NativeCameraMath::Subtract(now.position,previous_.position);
        observed[Movement]|=now.movementId>=0&&NativeCameraMath::Dot(delta,delta)>0.02f*0.02f;
        const bool sameItem=now.itemIdentity&&now.itemIdentity==previous_.itemIdentity&&
            now.itemSerial==previous_.itemSerial&&now.ammo>=0&&previous_.ammo>=0;
        const bool reloading=now.actionOwner&&now.actionType==reloadType;
        if(!sameItem){
            reloadUntil_=0;
            reloadActionSeen_=false;
        }else{
            const bool firing=now.ammo<previous_.ammo&&now.reserve==previous_.reserve&&now.shotSource;
            shot|=firing;
            if(firing){reloadUntil_=0;reloadActionSeen_=false;}
            if(reloading){
                reloadAction=true;
                if(!reloadUntil_||tick>reloadUntil_){
                    reloadAmmo_=previous_.ammo;reloadReserve_=previous_.reserve;
                    reloadUntil_=tick+10000;
                }
                reloadActionSeen_=true;
            }
            if(reloadUntil_&&tick<=reloadUntil_&&reloadActionSeen_&&
               now.ammo>reloadAmmo_&&now.reserve<reloadReserve_){
                observed[Reload]=true;reloadUntil_=0;reloadActionSeen_=false;
            }else if(reloadUntil_&&tick>reloadUntil_){
                reloadUntil_=0;reloadActionSeen_=false;
            }
        }
        observed[Fire]=shot&&room&&shotSource;
        if(throwUntil_&&tick>throwUntil_){
            throwUntil_=0;throwItem_=0;throwActionSeen_=false;
        }
        if(now.heldThrowable&&now.throwIdentity){
            throwHeld=true;
            if(now.throwIdentity!=throwItem_){
                throwItem_=now.throwIdentity;
                throwActionSeen_=false;
            }
            throwUntil_=tick+8000;
        }
        if(throwItem_&&now.throwIdentity==throwItem_&&now.throwAction){
            throwActionSeen_=true;throwUntil_=tick+8000;
        }
        observed[Throw]|=throwActionSeen_&&!now.heldThrowable;
        previous_=now;
    }
    std::string Evidence() const {
        const auto& s=current;
        return std::string("{\"event\":\"original_sample\",\"menuDepth\":")+std::to_string(s.menuDepth)+
            ",\"loadingActive\":"+std::to_string(s.loadingActive)+",\"loadingSeen\":"+Flag(loadingSeen_)+
            ",\"resourcesCompleteSeen\":"+Flag(resourcesComplete)+",\"gameplaySeen\":"+Flag(mission)+
            ",\"playerTypeRva\":"+std::to_string(s.playerType)+",\"drawTypeRva\":"+std::to_string(s.drawType)+
            ",\"movementTypeRva\":"+std::to_string(s.movementType)+",\"movementId\":"+std::to_string(s.movementId)+
            ",\"itemTypeRva\":"+std::to_string(s.itemType)+",\"actionTypeRva\":"+std::to_string(s.actionType)+
            ",\"ammo\":"+std::to_string(s.ammo)+",\"reserve\":"+std::to_string(s.reserve)+
            ",\"viewOwnsCamera\":"+Flag(s.viewOwnsCamera)+",\"rightViewSeenInSample\":"+Flag(s.rightView)+
            ",\"cameraPose\":"+Flag(s.pose)+",\"rig\":"+Flag(s.rig)+
            ",\"hands\":["+Flag(s.leftHand)+","+Flag(s.rightHand)+"],\"heldWeapon\":"+Flag(s.weaponBacklink)+
            ",\"roomSeen\":"+Flag(room)+",\"shotSourceSeen\":"+Flag(shotSource)+",\"ammoSpentBySameWeapon\":"+Flag(shot)+
            ",\"reloadActionSeen\":"+Flag(reloadAction)+",\"throwableHeldSeen\":"+Flag(throwHeld)+
            ",\"throwActionInSample\":"+Flag(s.throwAction)+",\"heldThrowableInSample\":"+Flag(s.heldThrowable)+"}";
    }
};

inline std::string Html(const std::string& input){
    std::string out;
    for(char c:input){
        switch(c){
        case '&':out+="&amp;";break;
        case '<':out+="&lt;";break;
        case '>':out+="&gt;";break;
        default:out+=c;
        }
    }
    return out;
}

inline Checks FileChecks(const std::wstring& game,const Layout::Layout* layout,Report* report=nullptr){
    GameProfileDetail::File file(game.c_str());
    LARGE_INTEGER size{};Kl2CompatibilityScan::Image image;
    const auto read=[&](std::uint64_t offset,void* out,DWORD bytes){
        return GameProfileDetail::ReadAt(file.value,offset,out,bytes);
    };
    if(!layout||file.value==INVALID_HANDLE_VALUE||!GetFileSizeEx(file.value,&size)||
       !Kl2CompatibilityScan::Parse(read,size.QuadPart,false,image))return {};
    const auto rva=[&](std::uint32_t offset,void* out,std::size_t bytes){
        for(const auto& section:{image.text,image.readOnly}){
            if(offset<section.rva)continue;
            const auto position=offset-section.rva;
            if(position<section.bytes&&bytes<=section.bytes-position)
                return read(std::uint64_t(section.raw)+position,out,static_cast<DWORD>(bytes));
        }
        return false;
    };
    return CheckSites(rva,image.preferredBase,*layout,"disk",report);
}

class Checklist {
    const Layout::Layout* layout_=nullptr;
    std::wstring path_;
    std::string edition_,sha_;
    Checks disk_{},mapped_{};
    bool reading_=false,ui_=false;
    std::string outcome_;
    bool gameExited_=false;
    DWORD exitCode_=0;
public:
    Progress progress;
    explicit Checklist(const std::wstring& journal,bool ui=false):path_(journal),ui_(ui){
        path_.replace(path_.size()-6,6,L".html");
    }
    const std::wstring& Path() const {return path_;}
    const Layout::Layout* Profile() const {return layout_;}
    void CheckFile(const std::wstring& game,const ExecutableIdentity& identity,Report& report){
        edition_=Kl2CompatibilityReport::CheckName(identity.check);sha_=identity.sha256;
        layout_=Layout::Find(identity);
        disk_=FileChecks(game,layout_,&report);
    }
    template<class Read>
    bool CheckMapped(const Read& read,std::uint32_t base,Report& report){
        if(!layout_)return false;
        mapped_=CheckSites(read,base,*layout_,"original_image",&report);
        return std::all_of(mapped_.begin(),mapped_.end(),[](Check check){return check==Check::Match;});
    }
    bool Ready() const {
        for(unsigned i=0;i<Throw;++i)
            if(disk_[i]!=Check::Match||mapped_[i]!=Check::Match||!progress.observed[i])return false;
        return true;
    }
    bool ThrowableDone() const {
        return disk_[Throw]==Check::Match&&mapped_[Throw]==Check::Match&&progress.observed[Throw];
    }
    const char* Next() const {
        if(!layout_)return "No installed profile matched this executable. Share the report for inspection.";
        if(!progress.mission)return "Start the first campaign mission. If the game closes during loading, the report records the last readable state.";
        if(!progress.observed[Menu])return "Open the pause menu once, then resume the mission.";
        if(!progress.observed[Loading])return "Start or restart the mission once so the diagnostic can observe the loading transition.";
        for(unsigned i=Camera;i<Throw;++i)if(!progress.observed[i])return Items[i].evidence;
        if(!Ready())return "The game actions were observed. Some required addresses remain unconfirmed. Close the game normally and share the report.";
        if(!ThrowableDone())return "Optional. If a canister or tank is nearby, hold it for a second and throw it. Otherwise close the game normally.";
        return "The original-game checklist is ready. Close the game normally to finalize the report.";
    }
    bool Save(const Report& report,const char* phase,bool refresh=false){
        if(ui_)SaveView(report,phase);
        const auto cell=[](Check check){
            switch(check){
            case Check::Match:return "<td class=ok>Matched</td>";
            case Check::Mismatch:return "<td class=bad>Mismatch</td>";
            case Check::Unreadable:return "<td class=bad>Unreadable</td>";
            default:return "<td class=pending>Unchecked</td>";
            }
        };
        std::string html=R"HTML(<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>KL2 compatibility report</title>
<style>body{font:16px system-ui,sans-serif;margin:32px auto;padding:0 16px;max-width:1040px;background:#10151d;color:#e7edf6}h1{margin:.3em 0}p{line-height:1.5}table{border-collapse:collapse;width:100%}th,td{padding:10px;text-align:left;border-bottom:1px solid #384256}th{vertical-align:bottom}td{vertical-align:top}.ok{color:#9ae8ae}.bad{color:#ff918e}.pending{color:#ffbcb9}.note{color:#b8c8dc}pre,code{overflow-wrap:anywhere;white-space:pre-wrap}details{margin:20px 0}</style>)HTML";
        if(refresh)html+="<meta http-equiv=\"refresh\" content=\"3\">";
        html+="<h1>Kane &amp; Lynch 2 compatibility report</h1><p>"+Html(phase)+"</p>";
        if(refresh)html+="<p class=note>This page refreshes while diagnostics are running. The report is ready to share after the console finishes.</p>";
        if(!edition_.empty())html+="<p>Executable <code>"+Html(edition_)+"</code><br>SHA-256 <code>"+Html(sha_)+"</code></p>";
        unsigned observed=0,matched=0;
        for(unsigned i=0;i<Throw;++i){
            if(progress.observed[i])++observed;
            if(disk_[i]==Check::Match&&mapped_[i]==Check::Match)++matched;
        }
        html+="<p><strong>"+std::to_string(matched)+" / "+std::to_string(Throw)+" required address groups matched</strong> in the file and loaded image. <strong>"+
            std::to_string(observed)+" / "+std::to_string(Throw)+" required game events observed.</strong> Throwable evidence is tracked separately.</p>";
        if(reading_&&refresh)html+="<p><strong>"+std::string(Next())+"</strong></p>";
        if(!reading_&&refresh)html+="<p>Complete any Steam launch prompts, then start the first campaign mission.</p>";
        html+="<table><thead><tr><th>Feature</th><th>Executable</th><th>Loaded addresses</th><th>Original game</th><th>Evidence to collect</th></tr></thead><tbody>";
        for(unsigned i=0;i<Count;++i){
            html+="<tr><td>"+std::string(Items[i].name)+"</td>"+cell(disk_[i])+cell(mapped_[i])+
                (progress.observed[i]?"<td class=ok>Observed</td>":"<td class=pending>Not observed</td>")+
                "<td>"+Items[i].evidence+"</td></tr>";
        }
        html+="<tr class=note><td>VR output and controls</td><td colspan=3>VR playtest required</td><td>Headset stereo, controller hands and aiming, physical reload and throw trajectory.</td></tr>";
        html+="<tr class=note><td>Other mod features</td><td colspan=3>Outside this check</td><td>HUD changes, VR cutscenes and cover behavior.</td></tr></tbody></table>";
        html+="<details><summary>Technical evidence (JSON Lines)</summary><pre>";
        const HANDLE journal=CreateFileW(report.path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
        if(journal!=INVALID_HANDLE_VALUE){
            LARGE_INTEGER length{};DWORD actual=0;
            if(GetFileSizeEx(journal,&length)&&length.QuadPart>=0&&length.QuadPart<=2*1024*1024){
                std::string bytes(static_cast<std::size_t>(length.QuadPart),'\0');
                if(ReadFile(journal,bytes.data(),static_cast<DWORD>(bytes.size()),&actual,nullptr)&&actual==bytes.size())
                    html+=Html(bytes);
            }
            CloseHandle(journal);
        }
        html+="</pre></details></html>";
        const auto temporary=path_+L".tmp";
        FILE* output=_wfopen(temporary.c_str(),L"wb");
        if(!output)return false;
        const bool wrote=std::fwrite(html.data(),1,html.size(),output)==html.size();
        const bool closed=std::fclose(output)==0;
        if(wrote&&closed&&MoveFileExW(temporary.c_str(),path_.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
        DeleteFileW(temporary.c_str());return false;
    }
    void Reading(){reading_=true;}
    void GameExit(DWORD code){gameExited_=true;exitCode_=code;}
    void SaveView(const Report& report,const char* phase) const {
        const auto name=path_.substr(path_.find_last_of(L"/\\")+1);
        std::string stage=phase;
        std::replace(stage.begin(),stage.end(),'\r',' ');
        std::replace(stage.begin(),stage.end(),'\n',' ');
        std::string disk,mapped,observed;
        for(unsigned i=0;i<Count;++i){
            disk+=char('0'+static_cast<int>(disk_[i]));
            mapped+=char('0'+static_cast<int>(mapped_[i]));
            observed+=progress.observed[i]?'1':'0';
        }
        const std::string data="KL2-view-1\n"+sha_+"\n"+std::string(name.begin(),name.end())+"\n"+disk+"\n"+mapped+"\n"+
            observed+"\n"+outcome_+"\n"+stage+"\n"+
            (gameExited_?std::to_string(exitCode_):"")+"\n";
        const auto path=report.path.substr(0,report.path.find_last_of(L"/\\")+1)+L"checklist.state";
        const auto temporary=path+L".tmp";
        FILE* file=_wfopen(temporary.c_str(),L"wb");
        if(!file)return;
        const bool wrote=std::fwrite(data.data(),1,data.size(),file)==data.size();
        const bool closed=std::fclose(file)==0;
        if(wrote&&closed&&MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return;
        DeleteFileW(temporary.c_str());
    }

    int Finish(Report& report,const char* outcome,const wchar_t* help){
        outcome_=outcome;
        const auto code=report.Finish(outcome,help);
        VrModIni::File message;message.text=help;
        std::string phase;
        if(!VrModIni::Encode(message,phase))phase="Diagnostics finished.";
        if(!Save(report,phase.c_str())){
            Kl2CompatibilityReport::PrintText(L"The HTML report could not be saved. Share the JSONL report shown above.\n");
            return 4;
        }
        Kl2CompatibilityReport::PrintText(L"Share this HTML report:\n"+path_+L"\n");
        return code;
    }
};
}
