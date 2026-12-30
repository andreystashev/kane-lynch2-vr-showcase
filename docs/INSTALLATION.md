# Installation

You need Windows 10/11 x64, a PC VR headset and your own copy of **Kane & Lynch 2:
Dog Days**. Use a supported Windows Steam or GOG executable. The physical inventory supports Steam Standard (build 3684) and GOG 1.1.

## Install and launch

1. Install and run the game normally at least once.
2. Connect the headset using its PC application.
3. Run the VR mod installer. Use a separate mod folder, outside the game folder.
4. Open **Kane & Lynch 2 VR Settings**. Steam libraries are searched
   automatically; use **Find game** or select `kl2.exe` if needed.
5. Choose the connection and renderer, then use **Save & play**.

After setup, the **Kane & Lynch 2 VR** shortcut starts the game with your saved
choices. **Kane & Lynch 2 VR Settings** opens the settings window.

The portable ZIP is an alternative to the installer. Extract it into a separate
folder and open `KaneLynch2VRSettings.exe`. Keep all package files together.
The game is rediscovered on another PC; use **Find game** if its location changes.
If Setup rejects your `kl2.exe`, use **Try game and make report…** in the
portable settings. [What the report checks and how to share it](KNOWN-ISSUES.md#setup-rejects-your-game-executable).

## Headset connection

Choose the connection you are actually using, separately from the game renderer:

| Connection | Use with |
| --- | --- |
| Automatic | Automatic selection of an installed PC VR runtime. |
| Quest Link / Air Link (Meta) | The Meta Quest Link PC application. |
| Virtual Desktop (VDXR) | Virtual Desktop Streamer with VDXR selected. |
| SteamVR / Steam Link | A headset connected through SteamVR. |
| OpenXR | Your active OpenXR runtime, or an optional runtime JSON file. |

Start the corresponding PC VR application and connect the headset before
launching the mod. If Automatic chooses a different connection, select yours
explicitly. Leave the optional OpenXR runtime file blank for normal use.
Support can vary between headset and controller models.

## Renderers and performance

| Renderer | What to expect |
| --- | --- |
| **DXVK** (default) | Runs Direct3D 9 through Vulkan. Requires a compatible graphics driver. Shared9 transfers eye textures on the GPU when available. This is the recommended starting point. |
| **D3D9On12** | Uses Windows Direct3D 9 on Direct3D 12 and supports GPU image transfer on compatible systems. |
| **Original** | Uses the game's Direct3D 9 renderer. Uses the common stereo improvements and remains available for compatibility checks. |

The game can be CPU limited. Compare renderers at the same settings in
the same scene. Check the selected renderer after upgrading, as existing
settings take precedence over defaults.

Set resolution and graphics quality **inside the game**, then restart it.
Always close the game before selecting another renderer. Renderer changes
take effect on the next launch. Existing ReShade or other renderer files may
conflict with switching; the launcher reports this instead of replacing them.

## Updates and removal

Close the game before updating or uninstalling. Updates keep your mod settings;
the installer does not replace the game executable or saved games.

Uninstall through **Windows Settings > Apps**. Your mod configuration is kept.
An optional renderer installed beside the game is kept too. To return the game
to its original renderer, choose **Original**, launch once and close the game
before uninstalling the mod.
