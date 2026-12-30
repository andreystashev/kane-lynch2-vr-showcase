# Known issues

## Crashes and memory limits

Rare crashes are still reported in the Steam version during gameplay as well
as loading. This update does not resolve them or establish a single cause.

The original game is 32-bit. Its memory limits and built-in integrity checks
restrict what the VR mod can change. Crashes can still occur, most often during
mission loading, but also during gameplay. Long sessions and repeated chapter
changes can be problematic. If a transition crashes, restarting the game and
loading the next chapter from the menu may help.

Some rendering failures open a **Rendering_Setup** dialog on the desktop while
the headset keeps a frozen image. Logged graphics-resource errors and recovery
state help investigate this; the mod does not automatically recover that dialog.
A recorded API error alone does not establish the cause of a freeze or crash.

## Diagnostic logs

### Setup rejects your game executable

In the mod settings, select your `kl2.exe`, then choose **Try game and make
report…** and pick a folder. If Setup blocks installation, extract the Portable
ZIP to a separate folder and open `KaneLynch2VRSettings.exe` there.

If the mod author sends you a **Compatibility Preview** ZIP, extract it to a
new folder and open the settings there. The preview runs alongside your
installed mod and uses its own settings. Start with **Try game and make
report…** when the author asks for a report. If the author sends a gameplay
preview for your build, use **Check setup** and then **Save & play**.

The check compares 23 known code and data locations in the selected file. If
the copy can be verified in the Steam installation, it opens the desktop game
through Steam or observes the same game if it is already running. Allow up to
two minutes for Steam to open the game and up to 30 seconds for the startup
check. The report records when the game opens a window or exits during this
time, including the Windows exit code when available. It leaves the game open
and does not load the VR mod or change the executable.

- If the file cannot be opened or Steam has the game installed elsewhere,
  use **Find game** to select the Steam copy. A copied EXE can still be
  compared on disk.
- If Steam does not open the game, complete any launch prompt or update and
  try again. Close any existing VR session before checking clean startup.
- If the executable still fails **Check setup**, send the
  `KL2-compatibility-*.jsonl` file and any on-screen error to the mod author.
  The report contains hashes, the check results, and offsets within the game
  executable. The author can review candidate offsets and test a profile for
  your build. The report contains no memory dump or local file paths and is
  saved locally for you to share.

### A crash, freeze, or stutter during VR play

In VR settings, enable **Record diagnostic logs** before reproducing a problem,
then restart the mod. Logging is off by default. Each recorded game run keeps
its own folder under `logs/sessions/`, with related game, renderer and VR host
sources. Restarting or turning logging off does not erase earlier sessions.

After a crash or an error, run **Collect-KL2-Diagnostics.cmd** from the mod folder.
It creates a uniquely named ZIP in `diagnostics/`, including the latest five
recorded sessions, available older diagnostic files, package hashes and relevant
Windows crash events from the preceding 48 hours. Send that ZIP with the mod
version, renderer and the action or mission that failed. The export tool also
works after the game has closed and does not start or stop it.

Export limits or unavailable sources are listed in `collection.json`. Individual
logs are bounded, and the export does not delete any source session. Recorded
folders may be removed manually when no longer needed. Logging records
diagnostics and performance history; it does not enable video recording.

## Missing surfaces and texture detail

Some surfaces or objects can disappear and reappear at particular distances.
Texture detail can also change unexpectedly while moving. These issues are
not fully resolved.

## Movement, physical reloading and hands

Default traversal is **hold B to vault**, without entering cover. Physical
peeking and reloads adapt a third-person game; grips, contact points, poses and
scripted interactions can still need adjustment. See [Controls](CONTROLS.md).

Physical leaning adapts the first-person view and visible torso; the original
collision and damage model remain. Clearance protection does not replace that
system. Clipping or unwanted darkening can still occur. Recalibrate with a
0.65-second right stick click hold if the view feels misplaced.

Physical reloading is experimental. Unrecognized mechanisms can retain stock
reload. Ejected magazines are cosmetic and cannot be collected. Helicopter
movement stays within a bounded passenger area, rather than the entire vehicle.

Automatic VR rifle-scope zoom remains unavailable.

## Graphics and performance

DXVK can share stereo textures with the VR host on the GPU. If sharing is
unavailable, copying frames through system memory can reduce performance.
Heavy scenes and cutscenes may still stutter.

Frame rate varies between scenes and renderers. Lowering graphics settings or
resolution may help, but CPU limits can remain. See the
[renderer guide](INSTALLATION.md#renderers-and-performance).

New installations render both eye views from one game update in supported
gameplay. Other scenes can use sequential eye updates or a flat display.
Fast motion can still feel less smooth than the headset refresh rate suggests.

Changing graphics settings can leave a frozen image in the headset or disrupt
the hands. Restart the game after changing them. Close the game before changing
its renderer in mod settings.

## Launch and audio troubleshooting

- Use **Executable details** in the settings window to see the result and
  SHA-256. Include that result and the Steam Build ID when reporting a problem.
- Steam also distributes a signed Low Violence edition with a different game
  executable. Its code and data addresses require a separate VR profile.
  Executable details identifies the known Low Violence build.
- A narrow fallback offers confirmation for an unsigned file whose entire
  payload matches a known Steam executable. Approval applies to that file's
  SHA-256. Launch still uses the Steam installation registered for App 28000.
- If Steam stays on **Launching**, check for a pending Steam launch choice. In
  the game's Steam properties, choose **Play Kane & Lynch 2** rather than
  **Ask when starting** if the choice never appears.
- If a launcher file disappears or startup is blocked, check your security
  software's protection history. Include the warning and mod version when reporting a problem.
- Connect the headset before starting the game. If sound remains on the PC,
  check the selected connection and restart the game. SteamVR audio mirroring
  can also play sound on PC speakers while headset audio is working.

## Compatibility

This mod targets the single-player campaign.
Online co-op is unsupported. Installing this mod on both PCs does not
synchronize headset movement, hands, weapons or object transfers.
Compatibility and controller behaviour can vary between headsets and PC VR
applications.
