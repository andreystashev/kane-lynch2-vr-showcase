#pragma once
#include <array>
#include <string>
#include <string_view>

namespace Kl2VrOptions {
struct Option { const char *name,*label; const wchar_t *section,*key; int fallback; };
inline constexpr Option options[]={
    {"KL2VRCrosshair","Original game crosshair",L"VR",L"NativeReticle",0},
    {"KL2VRHits","Hit markers",L"VR",L"HitMarkers",1},
    {"KL2VRReload","Physical reload",L"Hands",L"PhysicalReload",1},
    {"KL2VRLaser","Red laser",L"Hands",L"DebugAimRay",1}
};
inline std::string Page(bool front){
    // Use the native two-column PC layout, including its localised value strings.
    std::string page=R"(<Window Name="KL2VRSettings" LocaleBasePath="AllLevels/Menu/Options" Template="WindowOptionsDefault">
<GuiElement Template="OptionsDefault"/>
<GuiElement Type="GUIGroup" Template="ScreenBaseSize">
<GuiElement Template="DoubleBackgroundTemplate"/>
<GuiElement Template="OptionsDefault2"/>
<GuiElement Template="GrayedOptions"/>)";
    page+="<GuiElement Type=\"TextBlock\" Text=\"%VR Settings\" X=\""+std::string(front?"-110":"-100")+"\" Y=\""+std::string(front?"394":"292")+
          "\" Disabled=\"True\" AlignH=\"Left\" Font=\"Text\" FadeInTime=\"0.2\" FadeInDelay=\"0.3\"/>";
    std::string arrows=R"(<GuiElement GeomSpace="2" Template="OptionsGroup">)";
    std::string values=R"(<GuiElement Template="OptionsGroup">)",buttons;
    unsigned i=0;
    for(const auto &entry:options){
        const auto id=std::string(entry.name),row=std::to_string(122+i*34),num=std::to_string(++i);
        page+="<GuiElement AnimX=\"670\" Template=\"Line\" Graphic=\"Line_Medium_01#0"+num+"\" AnimY=\""+std::to_string(112+i*34)+"\"/>";
        for(bool right:{false,true})
            arrows+="<GuiElement Template=\"OptionsArrow"+std::string(right?"R":"L")+"_T\" X=\"0\" Message=\""+(right?"Increase":"Decrease")+
                "\" FocusParent=\""+id+"\" Receiver=\""+id+"\" Y=\""+std::to_string(81+i*34)+"\"/>";
        values+="<GuiElement Template=\"OptionValueText\" Name=\""+id+"Value\" Y=\""+row+"\"/>";
        buttons+="<GuiElement Template=\"OptionsToggler_T\" Name=\""+id+"\" Text=\"%"+entry.label+
            "\" FocusGraphic=\"OMfbr#0"+num+"\" TextReceiver=\""+id+"Value\" Y=\""+row+
            "\"><Text Text=\"/Menu/Generic/Disabled\"/><Text Text=\"/Menu/Generic/Enabled\"/></GuiElement>";
    }
    return page+arrows+"</GuiElement>"+values+"</GuiElement>"+buttons+R"(
<GuiElement Template="OptionsDefault3"/>
<GuiElement Type="GUIGroup" Navigation="Horizontal" Template="BottomFramePosSize">
<GuiElement Type="GUIGroup" W="151" H="40" X="873" Y="0">
<GuiElement Name="KVRBackFocus" Graphic="FocusBar_short_03#02" Template="BF_FocusBar" MouseFocusW="151" AlignH="Center" AlignV="Center" X="436"/>
<GuiElement Template="BackButtonNoXPos_PC" AlignH="Center" AlignV="Center" X="0" FocusGraphic="KVRBackFocus" Link="False" ActivateButton="ZW_LBUTTON"/>
</GuiElement></GuiElement>
<GuiElement Template="ButtonBack_INV_GT" RequiresWindowFocus="True" Cancel="True" Name="KVRBack"/>
<GuiElement Name="OptionsHelp" Template="HelpText_GT"/>
</GuiElement></Window>)";
}
inline bool Extend(std::string_view xml,std::string& out){
    if(xml.find("<Windows>")==xml.npos||xml.find("KL2VRSettings")!=xml.npos||
       xml.find("Name=\"OptionsToggler_T\"")==xml.npos||xml.rfind("</Windows>")==xml.npos)return false;
    std::string edit(xml);
    const bool front=xml.find("Name=\"OMfbl#09\"")!=xml.npos;
    if(!front){
        const auto bar=edit.find("<GuiElement Name=\"OMfbl#05\"");
        if(bar==edit.npos)return false;
        const auto end=edit.find("/>",bar);
        if(end==edit.npos)return false;
        edit.insert(end+2,R"(<GuiElement Name="OMfbl#06" Y="283" Graphic="FocusBar_short#06" AlignH="Left" Template="FocusBar" MouseFocusW="239"/>)");
    }
    for(const std::string name:{"OptionsMenu","OptionsMenuL00","OptionsMenuFA"}){
        const auto start=edit.find("<Window Name=\""+name+"\"");
        if(start==edit.npos){if(name=="OptionsMenu")return false;continue;}
        const auto end=edit.find("</Window>",start);
        const auto at=edit.find(front?"Template=\"CreditButton\" FocusGraphic=\"OMfbl#08\"":"Window=\"OptionsControllerMenu\"",start);
        if(end==edit.npos||at>=end)return false;
        const auto close=edit.find("/>",at);
        if(close>=end)return false;
        const int row=front?9:name=="OptionsMenuL00"?4:6;
        edit.insert(close+2,"<GuiElement Type=\"OpenWindow\" Template=\"OptionButton\" Window=\"KL2VRSettings\" Text=\"%VR Settings\" FocusGraphic=\"OMfbl#0"+
                    std::to_string(row)+"\" FadeInDelay=\"0.30\" X=\""+std::string(front?"-110":name=="OptionsMenuL00"?"-113":"-100")+"\" Y=\""+std::to_string(88+34*row)+"\"/>");
    }
    edit.insert(edit.rfind("</Windows>"),Page(front));
    out.swap(edit);return true;
}
}
