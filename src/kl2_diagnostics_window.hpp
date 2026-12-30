#pragma once
#include "kl2_diagnostics_history.hpp"
#include "steam_launch_preflight.hpp"
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>

namespace Kl2DiagnosticsWindow {
using namespace Kl2DiagnosticsHistory;

inline const char* Descriptions[]={
    "Checks the game's window manager and verifies that the original main or pause menu is open.",
    "Checks the game's loading flags and observes a transition into controllable gameplay.",
    "Checks the player-camera code and verifies that the active camera belongs to the local player.",
    "Checks the rendering callbacks and verifies that the original scene view uses the player camera.",
    "Checks the movement code and observes the same local player's position change.",
    "Checks the skeleton and attachment code, then looks for the original player's rig and both hands.",
    "Checks the held weapon's native methods and verifies that it belongs to the local player.",
    "Checks the collision path and observes ammunition being spent by the same held weapon.",
    "Checks the native reload methods and observes the magazine refill from reserve ammo.",
    "Checks the release and physics code, then looks for a held object, a throw action and release."
};
static_assert(std::size(Descriptions)==Count);

enum Control { Browse=100, FindSteam, Start, ReportZip, OpenReports, Table };
inline constexpr UINT PollTimer=1;
inline constexpr COLORREF Ink=RGB(28,44,66),Muted=RGB(78,97,121);
inline constexpr COLORREF Green=RGB(23,108,62),Red=RGB(157,46,51);
inline constexpr COLORREF Paper=RGB(244,247,252);

inline Fs::path LocalData(){
    PWSTR path=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_CREATE,nullptr,&path)))return {};
    const Fs::path directory=Fs::path(path)/L"KaneLynch2OriginalDiagnostics";
    CoTaskMemFree(path);return directory;
}
inline std::wstring PickFolder(HWND owner,const std::wstring& game){
    IFileOpenDialog* dialog=nullptr;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};
    DWORD flags=0;
    dialog->GetOptions(&flags);
    dialog->SetOptions(flags|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"Select the Steam folder that contains kl2.exe");
    if(!game.empty()){
        IShellItem* current=nullptr;
        if(SUCCEEDED(SHCreateItemFromParsingName(Fs::path(game).parent_path().c_str(),nullptr,IID_PPV_ARGS(&current)))){
            dialog->SetFolder(current);current->Release();
        }
    }
    std::wstring folder;
    IShellItem* result=nullptr;
    if(SUCCEEDED(dialog->Show(owner))&&SUCCEEDED(dialog->GetResult(&result))){
        PWSTR path=nullptr;
        if(SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH,&path))){folder=path;CoTaskMemFree(path);}
        result->Release();
    }
    dialog->Release();return folder;
}
inline std::wstring Quote(const std::wstring& value){
    std::wstring quoted=L"\""+value;
    for(auto it=value.rbegin();it!=value.rend()&&*it==L'\\';++it)quoted+=L'\\';
    return quoted+L'"';
}

class Window {
    HINSTANCE instance_;
    HWND window_=nullptr,title_=nullptr,subtitle_=nullptr,path_=nullptr,browse_=nullptr,find_=nullptr;
    HWND edition_=nullptr,counts_=nullptr,table_=nullptr,detailTitle_=nullptr,detail_=nullptr;
    HWND status_=nullptr,start_=nullptr,report_=nullptr,open_=nullptr;
    HFONT normal_=nullptr,bold_=nullptr,heading_=nullptr;
    HBRUSH paper_=nullptr;
    int dpi_=96;
    Fs::path data_,historyFolder_,active_;
    std::wstring game_,setup_;
    std::string sha_;
    Checks disk_{};
    Results previous_,combined_;
    std::vector<Run> history_;
    Run current_;
    Kl2CompatibilityReport::Handle worker_;
    bool currentValid_=false,eligible_=false,layoutKnown_=false;

    int S(int n) const {return MulDiv(n,dpi_,96);}
    static void Text(HWND control,const std::wstring& text){SetWindowTextW(control,text.c_str());}
    HWND Control(const wchar_t* type,const wchar_t* name,DWORD extra,int id=0){
        return CreateWindowExW(0,type,name,WS_CHILD|WS_VISIBLE|extra,0,0,0,0,window_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance_,nullptr);
    }
    void Move(HWND control,int x,int y,int width,int height){
        MoveWindow(control,S(x),S(y),S(std::max(width,0)),S(std::max(height,0)),TRUE);
    }
    void Layout(){
        RECT bounds{};GetClientRect(window_,&bounds);
        const int w=MulDiv(bounds.right,96,dpi_),h=MulDiv(bounds.bottom,96,dpi_);
        Move(title_,20,15,w-40,37);
        Move(subtitle_,21,56,w-42,26);
        Move(path_,20,92,w-300,27);
        Move(browse_,w-272,90,116,30);
        Move(find_,w-148,90,128,30);
        Move(edition_,21,126,w-42,40);
        Move(counts_,21,168,w-42,25);
        Move(table_,20,197,w-40,h-372);
        const int columnWidths[]{w-40-146-157-175-24,146,157,175};
        for(unsigned i=0;i<std::size(columnWidths);++i)ListView_SetColumnWidth(table_,i,S(columnWidths[i]));
        Move(detailTitle_,21,h-164,w-42,22);
        Move(detail_,21,h-140,w-42,46);
        Move(status_,21,h-93,w-42,43);
        Move(start_,20,h-45,195,31);
        Move(report_,225,h-45,161,31);
        Move(open_,396,h-45,151,31);
    }
    void Build(){
        HDC screen=GetDC(window_);
        if(screen){dpi_=GetDeviceCaps(screen,LOGPIXELSX);ReleaseDC(window_,screen);}
        if(dpi_<=0)dpi_=96;
        paper_=CreateSolidBrush(Paper);
        normal_=CreateFontW(-S(15),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
        bold_=CreateFontW(-S(15),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
        heading_=CreateFontW(-S(28),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
        title_=Control(L"STATIC",L"Kane & Lynch 2 Compatibility",SS_LEFT|SS_NOPREFIX);
        subtitle_=Control(L"STATIC",L"Original Steam game  \u00b7  Read-only checks",SS_LEFT|SS_NOPREFIX);
        path_=Control(L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_READONLY|ES_AUTOHSCROLL);
        SendMessageW(path_,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(S(6),S(6)));
        browse_=Control(L"BUTTON",L"Choose folder...",BS_PUSHBUTTON|WS_TABSTOP,Browse);
        find_=Control(L"BUTTON",L"Find Steam game",BS_PUSHBUTTON|WS_TABSTOP,FindSteam);
        edition_=Control(L"STATIC",L"",SS_LEFT|SS_NOPREFIX);
        counts_=Control(L"STATIC",L"",SS_LEFT|SS_NOPREFIX);
        table_=Control(WC_LISTVIEWW,L"",LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS|WS_TABSTOP|WS_BORDER,Table);
        ListView_SetExtendedListViewStyle(table_,LVS_EX_DOUBLEBUFFER|LVS_EX_FULLROWSELECT|LVS_EX_GRIDLINES|LVS_EX_LABELTIP);
        const wchar_t* columns[]{L"Feature",L"Executable file",L"Loaded addresses",L"In-game observation"};
        for(unsigned i=0;i<std::size(columns);++i){
            LVCOLUMNW column{};column.mask=LVCF_TEXT;column.pszText=const_cast<wchar_t*>(columns[i]);
            ListView_InsertColumn(table_,i,&column);
        }
        for(unsigned i=0;i<Count;++i){
            auto text=Wide(Items[i].name);
            LVITEMW item{};item.mask=LVIF_TEXT;item.iItem=i;item.pszText=text.data();
            ListView_InsertItem(table_,&item);
        }
        detailTitle_=Control(L"STATIC",L"",SS_LEFT|SS_NOPREFIX);
        detail_=Control(L"STATIC",L"",SS_LEFT|SS_NOPREFIX);
        status_=Control(L"STATIC",L"",SS_LEFT|SS_NOPREFIX);
        start_=Control(L"BUTTON",L"Start Steam diagnostics",BS_DEFPUSHBUTTON|WS_TABSTOP,Start);
        report_=Control(L"BUTTON",L"Save report ZIP...",BS_PUSHBUTTON|WS_TABSTOP,ReportZip);
        open_=Control(L"BUTTON",L"Open reports folder",BS_PUSHBUTTON|WS_TABSTOP,OpenReports);
        for(HWND control:{title_,subtitle_,path_,browse_,find_,edition_,counts_,table_,detailTitle_,detail_,status_,start_,report_,open_})
            SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(control==title_?heading_:control==counts_||control==detailTitle_?bold_:normal_),FALSE);
        ListView_SetItemState(table_,0,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
        Layout();
        if(data_.empty())data_=LocalData();
        const auto saved=data_.empty()?std::wstring{}:Wide(Read(data_/L"game-path.txt",65536));
        Select(!saved.empty()&&Kl2SteamLaunch::File(saved)?saved:Kl2LauncherPaths::Discover());
    }

    static const wchar_t* Address(Check value,bool saved=false){
        switch(value){
        case Check::Match:return saved?L"Matched earlier":L"Matched";
        case Check::Mismatch:return L"Mismatch";
        case Check::Unreadable:return L"Unreadable";
        default:return L"Pending";
        }
    }
    std::wstring ExitText(const Run& run) const {
        if(run.exitCode.empty()||run.exitCode=="0")return {};
        wchar_t value[20]{};
        std::swprintf(value,std::size(value),L"0x%08lX",std::wcstoul(Wide(run.exitCode).c_str(),nullptr,10));
        return L"  Game exit code "+std::wstring(value)+L".";
    }
    std::wstring NextAction() const {
        if(!eligible_)return setup_;
        if(!layoutKnown_)return L"Save the report ZIP after the test to share evidence for this layout.";
        for(unsigned i=0;i<Throw;++i)if(!combined_.seen[i])return Wide(Items[i].evidence);
        for(unsigned i=0;i<Throw;++i)if(disk_[i]!=Check::Match||combined_.loaded[i]!=Check::Match)
            return L"Some address checks are still open. Save the report ZIP for review.";
        return L"Required original-game checks are complete. Headset and controller checks need a VR playtest.";
    }
    void Details(){
        const auto row=ListView_GetNextItem(table_,-1,LVNI_SELECTED);
        if(row<0||row>=Count)return;
        Text(detailTitle_,Wide(Items[row].name));
        Text(detail_,Wide(std::string(Descriptions[row])+" "+Items[row].evidence));
    }
    void Render(){
        combined_=previous_;
        if(currentValid_)combined_.Merge(current_);
        unsigned complete=0;
        SendMessageW(table_,WM_SETREDRAW,FALSE,0);
        for(unsigned i=0;i<Count;++i){
            const auto mapped=combined_.loaded[i];
            if(i<Throw&&disk_[i]==Check::Match&&mapped==Check::Match&&combined_.seen[i])++complete;
            const auto file=Address(disk_[i]);
            const auto memory=Address(mapped,!currentValid_||current_.loaded[i]!=Check::Match);
            const auto observation=currentValid_&&current_.seen[i]?L"Observed this run":combined_.seen[i]?L"Observed earlier":L"Not observed";
            ListView_SetItemText(table_,i,1,const_cast<wchar_t*>(file));
            ListView_SetItemText(table_,i,2,const_cast<wchar_t*>(memory));
            ListView_SetItemText(table_,i,3,const_cast<wchar_t*>(observation));
        }
        SendMessageW(table_,WM_SETREDRAW,TRUE,0);
        InvalidateRect(table_,nullptr,FALSE);
        Text(counts_,std::to_wstring(complete)+L" of "+std::to_wstring(Throw)+L" required checks confirmed   \u00b7   Throwable optional");
        std::wstring status;
        if(worker_.value){
            status=currentValid_?Wide(current_.phase):L"Checking the executable and requesting Steam startup...";
            if(currentValid_&&current_.outcome.empty())status+=L"  "+NextAction();
        }else if(currentValid_){
            if(current_.outcome=="original_checklist_observed"||current_.outcome=="original_game_exited")
                status=L"Session saved."+ExitText(current_)+L"  "+NextAction();
            else status=Wide(current_.phase)+ExitText(current_);
        }else if(!history_.empty()){
            const auto& latest=history_.back();
            status=L"Previous sessions restored."+ExitText(latest)+L"  "+NextAction();
        }else status=NextAction();
        Text(status_,status);
        EnableWindow(browse_,!worker_.value);EnableWindow(find_,!worker_.value);
        EnableWindow(start_,eligible_&&!worker_.value&&!data_.empty());
        EnableWindow(report_,!worker_.value&&!history_.empty());
        EnableWindow(open_,!history_.empty()||currentValid_);
        Details();
    }

    void Select(const std::wstring& selected){
        currentValid_=false;active_.clear();historyFolder_.clear();
        history_.clear();previous_={};disk_={};sha_.clear();eligible_=false;layoutKnown_=false;
        game_=Kl2SteamLaunch::Normalize(selected);
        Text(path_,game_.empty()?L"Select the installed Steam game folder":Fs::path(game_).parent_path().wstring());
        ExecutableIdentity identity;
        if(game_.empty()||!InspectExecutable(game_.c_str(),identity)){
            Text(edition_,L"kl2.exe could not be found or opened.");
            setup_=L"Use Find Steam game or choose the folder containing Steam's kl2.exe.";
            Render();return;
        }
        sha_=identity.sha256;
        const auto* layout=Kl2NativeStartLayout::Find(identity);
        layoutKnown_=layout!=nullptr;
        disk_=FileChecks(game_,layout);
        Kl2SteamLaunch::Plan plan;std::wstring error;
        eligible_=(identity.IsSteam()||identity.valveSignatureValid)&&Kl2SteamLaunch::Prepare(game_,plan,error)&&Sha(sha_);
        const auto name=identity.IsLowViolence()?L"Steam Low Violence":identity.IsSteam()?L"Steam Standard":L"Unrecognized Steam layout";
        if(!eligible_){
            setup_=(identity.IsSteam()||identity.valveSignatureValid)?
                L"This folder is not available as the registered Steam installation. Use Find Steam game or Steam's Installed Files > Browse.":
                ExecutableCheckText(identity.check);
        }else if(data_.empty()){
            setup_=L"Windows did not provide a local folder for saving diagnostic history.";
        }else setup_=L"Start the first campaign mission. Close the game normally when you are done.";
        Text(edition_,std::wstring(name)+L"   \u00b7   SHA-256 "+Wide(sha_.substr(0,12))+L"\r\n"+
            (eligible_?L"Registered Steam installation verified. Results are saved for this executable.":setup_));
        if(Sha(sha_)&&!data_.empty()){
            historyFolder_=data_/L"Reports"/Wide(sha_);
            LoadPrevious();
            if(eligible_){
                std::error_code wait;
                Fs::create_directories(data_,wait);
                VrModIni::File file;file.text=game_;
                std::string bytes;
                if(VrModIni::Encode(file,bytes)){
                    std::ofstream output(data_/L"game-path.txt",std::ios::binary|std::ios::trunc);
                    output.write(bytes.data(),bytes.size());
                }
            }
        }
        Render();
    }
    void LoadPrevious(){
        history_=History(historyFolder_,sha_,active_);previous_={};
        for(const auto& run:history_)previous_.Merge(run);
    }
    void Begin(){
        if(!eligible_||worker_.value||historyFolder_.empty())return;
        SYSTEMTIME now{};GetSystemTime(&now);
        wchar_t suffix[80]{};
        std::swprintf(suffix,std::size(suffix),L"%04u%02u%02u-%02u%02u%02u-%03u-%lu",unsigned(now.wYear),unsigned(now.wMonth),
            unsigned(now.wDay),unsigned(now.wHour),unsigned(now.wMinute),unsigned(now.wSecond),unsigned(now.wMilliseconds),GetCurrentProcessId());
        std::error_code error;
        const auto directory=historyFolder_/suffix;
        if(!Fs::create_directories(directory,error)){
            Text(status_,L"The diagnostic report folder could not be created.");return;
        }
        std::wstring module(32768,L'\0');
        const DWORD length=GetModuleFileNameW(nullptr,module.data(),static_cast<DWORD>(module.size()));
        if(!length||length>=module.size()){
            Text(status_,L"Windows could not resolve the diagnostic executable.");return;
        }
        module.resize(length);
        auto command=Quote(module)+L" --observe "+Quote(game_)+L" "+Quote(directory.wstring())+L" "+Wide(sha_);
        STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION process{};
        if(!CreateProcessW(module.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&process)){
            Text(status_,L"The diagnostics could not be started. Windows error "+std::to_wstring(GetLastError())+L".");return;
        }
        CloseHandle(process.hThread);worker_.value=process.hProcess;
        active_=directory;currentValid_=false;
        SetTimer(window_,PollTimer,400,nullptr);
        Render();
    }
    void Poll(){
        if(!worker_.value)return;
        const bool ended=WaitForSingleObject(worker_.value,0)==WAIT_OBJECT_0;
        Run run;
        if(ReadRun(active_,sha_,run)){current_=std::move(run);currentValid_=true;}
        if(ended){
            DWORD code=0;GetExitCodeProcess(worker_.value,&code);
            CloseHandle(worker_.value);worker_.value=nullptr;KillTimer(window_,PollTimer);
            active_.clear();LoadPrevious();
            if(!currentValid_){
                Render();
                if(code==5)Text(status_,L"The selected executable changed. Use Find Steam game to refresh the version.");
                else Text(status_,L"The diagnostic stopped before writing results. Diagnostic exit code "+std::to_wstring(code)+L".");
                return;
            }
            if(current_.outcome.empty())current_.phase="The diagnostic stopped early. Partial results were saved.";
        }
        Render();
    }
    void SaveZip(){
        if(worker_.value||history_.empty())return;
        wchar_t path[32768]=L"KL2-Compatibility-Report.zip";
        OPENFILENAMEW select{};select.lStructSize=sizeof(select);select.hwndOwner=window_;
        select.lpstrFilter=L"ZIP archives\0*.zip\0";select.lpstrFile=path;select.nMaxFile=std::size(path);
        select.lpstrDefExt=L"zip";select.Flags=OFN_OVERWRITEPROMPT|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
        if(!GetSaveFileNameW(&select))return;
        if(Export(path,sha_,history_))Text(status_,L"Report ZIP saved. Attach it to the GitHub issue.");
        else Text(status_,L"The ZIP could not be saved. Use Open reports folder to access the individual reports.");
    }
    LRESULT Notify(const NMHDR& hdr){
        if(hdr.hwndFrom!=table_)return 0;
        if(hdr.code==LVN_ITEMCHANGED){Details();return 0;}
        if(hdr.code!=NM_CUSTOMDRAW)return 0;
        auto& draw=*reinterpret_cast<NMLVCUSTOMDRAW*>(const_cast<NMHDR*>(&hdr));
        if(draw.nmcd.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;
        if(draw.nmcd.dwDrawStage==CDDS_ITEMPREPAINT)return CDRF_NOTIFYSUBITEMDRAW;
        const auto i=static_cast<unsigned>(draw.nmcd.dwItemSpec);
        if(draw.nmcd.dwDrawStage==(CDDS_ITEMPREPAINT|CDDS_SUBITEM)&&i<Count){
            draw.clrTextBk=(i%2)?RGB(246,249,253):RGB(255,255,255);
            const auto color=[](Check check){return check==Check::Match?Green:check==Check::Pending?Muted:Red;};
            if(draw.iSubItem==1)draw.clrText=color(disk_[i]);
            else if(draw.iSubItem==2)draw.clrText=color(combined_.loaded[i]);
            else if(draw.iSubItem==3)draw.clrText=combined_.seen[i]?Green:history_.empty()?Muted:Red;
            else draw.clrText=Ink;
        }
        return CDRF_DODEFAULT;
    }
    LRESULT Message(UINT message,WPARAM wp,LPARAM lp){
        switch(message){
        case WM_CREATE:Build();return 0;
        case WM_SIZE:Layout();return 0;
        case WM_GETMINMAXINFO:{
            auto& info=*reinterpret_cast<MINMAXINFO*>(lp);info.ptMinTrackSize={S(800),S(685)};return 0;
        }
        case WM_CTLCOLORSTATIC:
            SetTextColor(reinterpret_cast<HDC>(wp),reinterpret_cast<HWND>(lp)==title_?Ink:Muted);
            SetBkMode(reinterpret_cast<HDC>(wp),TRANSPARENT);
            return reinterpret_cast<LRESULT>(paper_);
        case WM_ERASEBKGND:{
            RECT bounds{};GetClientRect(window_,&bounds);FillRect(reinterpret_cast<HDC>(wp),&bounds,paper_);return 1;
        }
        case WM_NOTIFY:return Notify(*reinterpret_cast<NMHDR*>(lp));
        case WM_COMMAND:
            if(HIWORD(wp)!=BN_CLICKED)return 0;
            switch(LOWORD(wp)){
            case Browse:{
                const auto folder=PickFolder(window_,game_);
                if(!folder.empty())Select(Kl2LauncherPaths::Join(folder,L"kl2.exe"));
                break;
            }
            case FindSteam:Select(Kl2LauncherPaths::Discover());break;
            case Start:Begin();break;
            case ReportZip:SaveZip();break;
            case OpenReports:
                if(!historyFolder_.empty())ShellExecuteW(window_,L"open",historyFolder_.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
                break;
            }
            return 0;
        case WM_TIMER:if(wp==PollTimer)Poll();return 0;
        case WM_DESTROY:KillTimer(window_,PollTimer);PostQuitMessage(0);return 0;
        }
        return DefWindowProcW(window_,message,wp,lp);
    }
    static LRESULT CALLBACK Procedure(HWND hwnd,UINT message,WPARAM wp,LPARAM lp){
        if(message==WM_NCCREATE){
            auto* self=static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->window_=hwnd;
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        auto* self=reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        return self?self->Message(message,wp,lp):DefWindowProcW(hwnd,message,wp,lp);
    }
public:
    explicit Window(HINSTANCE instance,Fs::path data={}):instance_(instance),data_(std::move(data)){}
    ~Window(){
        for(auto font:{normal_,bold_,heading_})if(font)DeleteObject(font);
        if(paper_)DeleteObject(paper_);
    }
    int RunApp(int show){
        SetProcessDPIAware();
        INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&controls);
        WNDCLASSW wc{};wc.lpfnWndProc=Procedure;wc.hInstance=instance_;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);wc.lpszClassName=L"Kl2OriginalDiagnosticsWindow";
        if(!RegisterClassW(&wc))return 4;
        auto screen=GetDC(nullptr);
        const int dpi=GetDeviceCaps(screen,LOGPIXELSX);ReleaseDC(nullptr,screen);
        if(!CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,L"Kane & Lynch 2 Compatibility Diagnostic",
           WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,MulDiv(950,dpi,96),MulDiv(710,dpi,96),
           nullptr,nullptr,instance_,this))return 4;
        ShowWindow(window_,show);UpdateWindow(window_);
        MSG message{};
        while(GetMessageW(&message,nullptr,0,0)>0){
            if(!IsDialogMessageW(window_,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
        }
        return static_cast<int>(message.wParam);
    }
};
}
