#pragma once
#include "launcher_paths.hpp"
#include "vr_options_kl2.hpp"
#include "game_renderer.hpp"
#include "kl2_launch_connection.hpp"
#include "launcher_child.hpp"
#include "steam_launch_preflight.hpp"
#include "kl2_low_violence_panel.hpp"
#include "launcher/settings/model.hpp"
#include <memory>

// KL2 options and launch callbacks for the local Win32 settings window.
namespace Kl2LauncherApp {
using namespace VrModLauncher;
struct Setting {
    const wchar_t* id;
    const wchar_t* section;
    const wchar_t* key;
    const wchar_t* label;
    const wchar_t* help;
    const wchar_t* fallback;
};
inline constexpr Setting Settings[] = {
    {L"diagnosticLogs", L"Diagnostics", L"EnableLogging", L"Record diagnostic logs",
     L"Record logs on the next launch to help investigate crashes or stutters. Earlier runs are kept.",
     L"0"}};
inline void PatchModifiers(VrModIni::File& file, const Model& model) {
    for (const auto& setting : Settings)
        VrModIni::Patch(file, setting.section, setting.key, model.Get(setting.id).value);
}
struct Session {
    std::wstring folder;
    std::vector<VrModIni::File> files;
};
inline std::vector<std::wstring> Connections() {
    std::vector<std::wstring> labels;
    for (const auto mode : VrModConnection::Modes)
        labels.push_back(VrModConnection::Label(mode));
    return labels;
}
inline VrModConnection::Mode SelectedConnection(const Model& model) {
    for (const auto mode : VrModConnection::Modes)
        if (model.Get(L"connection").value == VrModConnection::Label(mode))
            return mode;
    return VrModConnection::Mode::Invalid;
}
inline void Changed(Model& model) {
    model.Get(L"runtime").enabled = VrModConnection::IsOpenXR(SelectedConnection(model));
}
inline std::wstring SelectedGame(const std::wstring& folder, const Model& model) {
    return Kl2LauncherPaths::Resolve(folder, model.Get(L"game").value);
}
inline std::wstring RawDigest(const ExecutableIdentity& identity) {
    return std::wstring(identity.sha256, identity.sha256 + std::strlen(identity.sha256));
}
inline bool CheckGame(const std::wstring& folder, const Model& model, ExecutableIdentity& identity) {
    const auto game = SelectedGame(folder, model);
    return !game.empty() && InspectExecutable(game.c_str(), identity) &&
           (Kl2LowViolencePanel::Accepts(identity) ||
            (!Kl2LowViolencePanel::Enabled && !Kl2RegionalVR::Enabled && identity.CanConfirm() &&
             model.Get(L"confirmExecutable").value == L"1" &&
             model.Get(L"confirmedDigest").value == RawDigest(identity)));
}
inline void UpdateExecutableApproval(const std::wstring& folder, Model& model) {
    auto& confirmed = model.Get(L"confirmedDigest").value;
    auto& checkbox = model.Get(L"confirmExecutable").value;
    auto& previous = model.Get(L"confirmationPath").value;
    const auto game = SelectedGame(folder, model);
    if (game != previous) {
        previous = game;
        checkbox = L"0";
    }
    if (checkbox != L"1") {
        confirmed.clear();
        return;
    }
    if (!confirmed.empty())
        return;
    ExecutableIdentity identity;
    if (!game.empty() && InspectExecutable(game.c_str(), identity) && identity.CanConfirm())
        confirmed = RawDigest(identity);
    else
        checkbox = L"0";
}
inline bool Validate(const std::wstring& folder, Model& model, std::wstring& error) {
    if (!ValidateModel(model, error))
        return false;
    if (!VrModIni::Scalar(model.Get(L"runtime").value)) {
        error = L"The OpenXR runtime path must be a single line.";
        return false;
    }
    const auto connection = SelectedConnection(model);
    if (connection == VrModConnection::Mode::Invalid) {
        error = L"Choose a headset connection.";
        return false;
    }
    if (RendererIdentity::Parse(model.Get(L"renderer").value.c_str()) == GameRenderer::Kind::Unknown) {
        error = L"Choose a supported game renderer.";
        return false;
    }
    if (VrModConnection::IsOpenXR(connection) && !VrModIni::Trim(model.Get(L"runtime").value).empty()) {
        const auto runtime = Kl2LauncherPaths::ResolveFile(folder, model.Get(L"runtime").value);
        if (runtime.empty() || !VrModConnection::ValidateRuntime(runtime, error)) {
            if (error.empty())
                error = L"Choose a valid OpenXR runtime JSON manifest, or leave it empty for automatic "
                        L"detection.";
            return false;
        }
    }
    ExecutableIdentity identity;
    if (!CheckGame(folder, model, identity)) {
        if constexpr (Kl2LowViolencePanel::Enabled) {
            error = L"This flat-panel preview requires the exact signed Low Violence executable from the "
                    L"compatibility report. Use Find game to select Steam's installed copy.\r\n" +
                    ExecutableCheckReport(identity);
            return false;
        }
        error = Kl2RegionalVR::Report(identity) + L"\r\nUse Find game to select the installed Steam copy.";
        error += Kl2RegionalVR::Enabled ? L" This VR test requires signed Steam Low Violence."
                                        : L" If it is still rejected, use Try game and make report.";
        return false;
    }
    error.clear();
    return true;
}
inline bool Inspect(const std::wstring& folder, const Model& model, std::wstring& report) {
    auto checked = model;
    if (!Validate(folder, checked, report))
        return false;
    const auto game = SelectedGame(folder, model);
    ExecutableIdentity identity;
    if (!CheckGame(folder, model, identity)) {
        report = ExecutableCheckReport(identity);
        return false;
    }
    if (Kl2LowViolencePanel::Enabled || Kl2RegionalVR::Enabled || identity.IsSteam() ||
        identity.CanConfirm()) {
        Kl2SteamLaunch::Plan steam;
        if (!Kl2SteamLaunch::Prepare(game, steam, report))
            return false;
    }
    for (const auto* file : {L"LaunchVR.exe", L"KaneLynch2VR.dll", L"vr.ini"})
        if (!GameRenderer::Regular(Kl2LauncherPaths::Join(folder, file))) {
            report = L"Missing package file: " + std::wstring(file);
            return false;
        }
    const auto renderer = RendererIdentity::Parse(model.Get(L"renderer").value.c_str());
    if (!Kl2LowViolencePanel::Enabled && !Kl2RegionalVR::Enabled &&
        renderer != GameRenderer::Kind::Original && !GameRenderer::Bundle(folder, report, renderer))
        return false;
    Kl2LaunchConnection::Plan plan;
    if (!Kl2LaunchConnection::Prepare(folder, SelectedConnection(model), model.Get(L"runtime").value,
                                      MetaRuntime::Installed(true), plan, report))
        return false;
    report = L"Renderer and selected VR host verified.\r\n" + Kl2RegionalVR::Report(identity) +
             L"\r\nConnection: " + std::wstring(VrModConnection::Label(plan.connection.mode));
    if constexpr (Kl2LowViolencePanel::Enabled)
        report = L"Low Violence executable and selected VR host verified for the flat-panel "
                 L"test.\r\nConnection: " +
                 std::wstring(VrModConnection::Label(plan.connection.mode));
    if (!plan.connection.runtimeJson.empty())
        report += L"\r\nOpenXR runtime: " + plan.connection.runtimeJson;
    report += L"\r\nConnect the headset through the selected PC application before playing. This check does "
              L"not start a game or headset session.";
    return true;
}
inline bool Create(const std::wstring& folder, App& app, std::wstring& error) {
    auto session = std::make_shared<Session>();
    session->folder = folder;
    session->files.resize(2);
    if (!VrModIni::Load(Kl2LauncherPaths::Join(folder, L"vr.ini"), session->files[0], error, true) ||
        !VrModIni::Load(Kl2LauncherPaths::Join(folder, L"launcher.ini"), session->files[1], error))
        return false;
    app.id = L"KaneLynch2VRLauncher";
    app.title = L"Kane & Lynch 2 VR";
    app.heading = L"KANE & LYNCH 2  /  VR";
    app.description = L"0.7.3 — changes apply the next time you start the mod.";
    const auto game = Kl2LauncherPaths::Default(
        folder, VrModIni::Read(session->files[1], L"Launcher", L"GameExe", L""), Kl2LauncherPaths::Discover(),
        VrModIni::Read(session->files[0], L"Launcher", L"GamePath", L""));
    ExecutableIdentity selected;
    const auto storedApproval =
        VrModIni::Read(session->files[1], L"Launcher", L"ConfirmedExecutableSHA256", L"");
    const auto approved = !storedApproval.empty() && InspectExecutable(game.c_str(), selected) &&
                          selected.CanConfirm() && storedApproval == RawDigest(selected);
    const auto connection =
        VrModConnection::Parse(VrModIni::Read(session->files[0], L"Connection", L"Mode", L"Auto"));
    if (connection == VrModConnection::Mode::Invalid) {
        error = L"Unknown headset connection in vr.ini. Supported profiles: Auto, Meta, VDXR, SteamVR and "
                L"OpenXR.";
        return false;
    }
    const auto renderer = Kl2RegionalVR::Enabled
                              ? std::wstring(L"Original")
                              : VrModIni::Read(session->files[0], L"Launcher", L"Renderer", L"D3D9On12");
    if constexpr (Kl2LowViolencePanel::Enabled)
        app.description = L"Low Violence diagnostic run. Save & play opens a headset panel. Use the usual "
                          L"game controls and follow the F8 steps in README.md.";
    if constexpr (Kl2RegionalVR::Enabled)
        app.description = L"Steam Low Violence first-person VR test. Use Save & play, then follow README.md "
                          L"for one run and one diagnostic ZIP.";
    const std::vector<std::wstring> rendererChoices =
        Kl2RegionalVR::Enabled ? std::vector<std::wstring>{L"Original"}
                               : std::vector<std::wstring>{L"Original", L"DXVK", L"D3D9On12"};
    if (RendererIdentity::Parse(renderer.c_str()) == GameRenderer::Kind::Unknown) {
        error = L"Unknown renderer in vr.ini. Use Original, DXVK or D3D9On12.";
        return false;
    }
    app.model.pages.push_back(
        {L"connection",
         L"Connection & game",
         {{L"game",
           L"Game executable or folder",
           L"Find game detects Steam. You can also select kl2.exe or its folder. If setup rejects your copy "
           L"or startup fails, Try game and make report checks the file and may open the desktop game "
           L"through Steam.",
           game,
           Kind::File,
           {},
           true},
          {L"confirmExecutable",
           L"Allow this exact unsigned Steam executable",
           L"Available when the complete game payload matches. A changed file must qualify again. Steam "
           L"still starts the game.",
           approved ? L"1" : L"0",
           Kl2RegionalVR::Enabled ? Kind::Hidden : Kind::Boolean,
           {},
           true},
          {L"confirmedDigest", L"", L"", approved ? storedApproval : L"", Kind::Hidden, {}, true},
          {L"confirmationPath", L"", L"", Kl2LauncherPaths::Resolve(folder, game), Kind::Hidden, {}, true},
          {L"connection", L"Headset connection",
           L"Start Quest Link, Virtual Desktop Streamer, or SteamVR before playing.",
           VrModConnection::Label(connection), Kind::Choice, Connections(), true},
          {L"renderer", L"Game renderer",
           Kl2RegionalVR::Enabled ? L"This test uses the game's original Direct3D 9 renderer."
                                  : L"D3D9On12: GPU transfer. DXVK: Vulkan. Original: Direct3D 9. Change "
                                    L"graphics and resolution inside the game.",
           renderer, Kind::Choice, rendererChoices, true},
          {L"runtime",
           L"OpenXR runtime JSON (optional)",
           L"Leave blank for automatic detection, or select the runtime JSON.",
           VrModIni::Read(session->files[0], L"Connection", L"RuntimeJson", L""),
           Kind::File,
           {},
           VrModConnection::IsOpenXR(connection)}}});
    Page modifiers{L"modifiers", L"Modifiers", {}};
    for (const auto& setting : Settings) {
        const auto value = VrModIni::Integer(session->files[0], setting.section, setting.key,
                                             setting.fallback[0] == L'1' ? 1 : 0)
                               ? L"1"
                               : L"0";
        modifiers.fields.push_back({setting.id, setting.label, setting.help, value, Kind::Boolean, {}, true});
    }
    app.model.pages.push_back(std::move(modifiers));
    app.model.pages.push_back(
        {L"help",
         L"Controls & help",
         {{L"controls",
           L"GOG and Steam controls",
           L"Hold Grip to pick up and keep a weapon in either hand. Each trigger fires the weapon in that "
           L"hand. Release Grip to drop or throw it.\r\n"
           L"Release Grip behind either shoulder to store a weapon. Squeeze Grip there to draw it. Each "
           L"shoulder holds one weapon. Stow a matching weapon there to add its ammunition.\r\n"
           L"Grip the handle with your free hand and release the first grip to switch hands. "
           L"Hold the foregrip to steady your aim.\r\n"
           L"Press X or A to reload a single weapon. With two weapons, X reloads the left and A the "
           L"right. Take a magazine at your belt with Grip. Options > VR Settings controls physical reload, the crosshair, hit markers and laser.\r\n"
           L"Press Y to interact. Hold Y to show the HUD. Click and hold the left stick "
           L"while moving to sprint.",
           L"",
           Kind::Note,
           {},
           true},
          {L"throwControls",
           L"Throwing objects",
           L"Grip a portable extinguisher, canister or cylinder when the game offers pickup. "
           L"Release Grip during a swing to throw it or a held gun. Open your hand at rest to drop it.",
           L"",
           Kind::Note,
           {},
           true},
          {L"sharedControls",
           L"Movement and pause",
           L"Move with the left stick. Click to switch between walking and running. Lean to peek. Tap B to "
           L"crouch, stand or get up. Hold B near a low obstacle to vault.\r\n"
           L"Turn with the right stick. Hold its click to calibrate VR height and position. Press Menu to "
           L"pause.",
           L"",
           Kind::Note,
           {},
           true},
          {L"compatibilityHelp",
           L"Executable compatibility report",
           L"Choose Try game and make report and pick an output folder. The check reads the selected file "
           L"and watches up to 30 seconds of startup for the verified Steam installation. It may take about "
           L"two and a half minutes. Steam may show a launch prompt. The check leaves the game open and does "
           L"not enable VR.\r\n\r\n"
           L"If Steam cannot open the selected copy, use Find game and check any Steam prompts. If setup "
           L"still rejects the file, share the saved .jsonl report and any on-screen error with the mod "
           L"author. The report stays on your computer until you share it. Possible moved addresses need "
           L"review before the mod can use them.\r\n\r\n"
           L"For a problem during VR play, enable Record diagnostic logs, reproduce the issue and run "
           L"Collect-KL2-Diagnostics.cmd.",
           L"",
           Kind::Note,
           {},
           true}}});
    app.discover = [] { return Kl2LauncherPaths::Discover(); };
    app.changed = [folder](Model& model) {
        Changed(model);
        UpdateExecutableApproval(folder, model);
    };
    app.actions.push_back(
        {L"Executable details", [folder](const Model& model) {
             ExecutableIdentity identity;
             const auto game = SelectedGame(folder, model);
             if (!game.empty())
                 InspectExecutable(game.c_str(), identity);
             auto report = Kl2RegionalVR::Report(identity);
             if (Kl2LowViolencePanel::Enabled && Kl2LowViolencePanel::Matches(identity))
                 report += L"\r\nQualified for this flat-panel preview.";
             else if (!identity.Supported() && !Kl2RegionalVR::Accepts(identity))
                 report += L"\r\nUse Try game and make report to save a file comparison for the mod author.";
             MessageBoxW(GetActiveWindow(), report.c_str(), L"Kane & Lynch 2 VR executable check",
                         MB_OK | MB_ICONINFORMATION);
         }});
    app.supportLabel = L"Try game and make report...";
    app.support = [folder](const Model& model, const std::wstring& destination, std::wstring& report) {
        const auto game = SelectedGame(folder, model);
        if (game.empty()) {
            report = L"Select kl2.exe or use Find game before creating the report.";
            return false;
        }
        const auto launcher = Kl2LauncherPaths::Join(folder, L"LaunchVR.exe");
        auto command = Kl2LauncherPaths::Quote(launcher) + L" --compatibility-report " +
                       Kl2LauncherPaths::Quote(game) + L" " + Kl2LauncherPaths::Quote(destination);
        Kl2LauncherChild::Result child;
        if (!Kl2LauncherChild::Run(launcher, std::move(command), folder, child)) {
            report = L"Could not run LaunchVR.exe. Windows error " + std::to_wstring(child.error) + L".";
            return false;
        }
        report = Kl2LauncherChild::Text(child);
        if (report.empty())
            report = L"The compatibility check ended without a result. Launcher exit code " +
                     std::to_wstring(child.exitCode) + L".";
        return child.exitCode == 0;
    };
    app.validate = [folder](Model& model, std::wstring& message) { return Validate(folder, model, message); };
    app.save = [session](Model& model, std::wstring& message) {
        if (!Validate(session->folder, model, message))
            return false;
        // A running game may have changed only its four native options
        // since this window opened. Keep all other concurrent edit checks.
        VrModIni::File current;
        if(!VrModIni::Load(session->files[0].name,current,message,true))return false;
        if(current.bytes!=session->files[0].bytes){
            auto expected=session->files[0];
            for(const auto& option:Kl2VrOptions::options){
                const auto value=VrModIni::Read(current,option.section,option.key,L"");
                if((value==L"0"||value==L"1")&&value!=VrModIni::Read(expected,option.section,option.key,L""))
                    VrModIni::Patch(expected,option.section,option.key,value);
            }
            if(expected.text==current.text&&expected.encoding==current.encoding)
                session->files[0]=std::move(current);
        }
        auto next = session->files;
        VrModIni::Patch(next[1], L"Launcher", L"GameExe",
                        Kl2LauncherPaths::Portable(session->folder, model.Get(L"game").value,
                                                   Kl2LauncherPaths::Discover()),
                        false);
        VrModIni::Patch(
            next[1], L"Launcher", L"ConfirmedExecutableSHA256",
            model.Get(L"confirmExecutable").value == L"1" ? model.Get(L"confirmedDigest").value : L"", false);
        VrModIni::Patch(next[0], L"Launcher", L"Renderer", model.Get(L"renderer").value);
        VrModIni::Patch(next[0], L"Launcher", L"GamePath", L"", false);
        VrModIni::Patch(next[0], L"Connection", L"Mode", VrModConnection::Name(SelectedConnection(model)));
        const auto runtime = VrModIni::Trim(model.Get(L"runtime").value);
        const auto portableRuntime =
            runtime.empty() ? std::wstring{} : Kl2LauncherPaths::PortableFile(session->folder, runtime);
        VrModIni::Patch(next[0], L"Connection", L"RuntimeJson",
                        !runtime.empty() && portableRuntime.empty() ? runtime : portableRuntime, false);
        PatchModifiers(next[0], model);
        for (const auto* key : {L"GPUTransport", L"ForceImmediate", L"StableReloadCamera"})
            VrModIni::Patch(next[0], L"VR", key, L"1");
        VrModIni::Patch(next[0], L"VR", L"ForcePanel", L"0");
        VrModIni::Patch(next[0], L"Launcher", L"GraphicsProfile", L"Keep");
        VrModIni::Patch(next[0], L"Launcher", L"NativeResolution", L"1");
        return VrModIni::Save(session->files, std::move(next), message);
    };
    app.inspect = [folder](const Model& model, std::wstring& report) {
        return Inspect(folder, model, report);
    };
    app.launch = [folder](const Model& model, std::wstring& report,
                          std::function<void(const std::wstring&)> progress) {
        if (!Inspect(folder, model, report))
            return false;
        const auto launcher = Kl2LauncherPaths::Join(folder, L"LaunchVR.exe");
        auto command = Kl2LauncherPaths::Quote(launcher) + L" " +
                       Kl2LauncherPaths::Quote(Kl2LauncherPaths::Resolve(folder, model.Get(L"game").value));
        progress(L"Starting the game through its edition-specific launcher...");
        Kl2LauncherChild::Result child;
        if (!Kl2LauncherChild::Run(launcher, std::move(command), folder, child, progress)) {
            report = L"Could not run LaunchVR.exe. Windows error " + std::to_wstring(child.error);
            const auto output = Kl2LauncherChild::Text(child);
            if (!output.empty())
                report += L"\r\n" + output;
            return false;
        }
        const bool okay = child.exitCode == 0;
        report = okay ? L"The game launcher completed. Put on the headset to play."
                      : L"Launch failed (code " + std::to_wstring(child.exitCode) + L").";
        const auto output = Kl2LauncherChild::Text(child);
        if (!output.empty())
            report += L"\r\n" + output;
        return okay;
    };
    return ValidateModel(app.model, error);
}
} // namespace Kl2LauncherApp
