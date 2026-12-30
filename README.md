# Kane & Lynch 2: Dog Days VR

**[Download 0.7.3 — Windows installer](https://github.com/andreystashev/kane-lynch2-vr/releases/download/v0.7.3/KaneLynch2VR-0.7.3-Setup.exe)** · [Portable ZIP](https://github.com/andreystashev/kane-lynch2-vr/releases/download/v0.7.3/KaneLynch2VR-0.7.3-Portable.zip) · [All releases](https://github.com/andreystashev/kane-lynch2-vr/releases) · [Release notes](RELEASE-NOTES.md)

An unofficial first-person VR mod for the PC campaign of **Kane & Lynch 2: Dog Days**. The game renders both eyes and drives its original character models with your headset and motion controllers.

You need your own Windows copy of the game. The full VR inventory targets Steam Standard (build 3684) and GOG 1.1. This independent project is unaffiliated with the original game's owners.

Support development on Boosty with a **[one-time donation](https://boosty.to/andreystashev/donate)** (no subscription required) or a [monthly subscription](https://boosty.to/andreystashev).

## What the mod adds

- Stereo rendering, positional tracking and physical leaning around cover.
- Each hand has its own trigger, aim, crosshair and wrist display. Carry two guns and keep two more in shoulder holsters. Either hand can reach either shoulder.
- Hold **Grip** to pick up a gun, extinguisher or canister. Let go to drop it or release mid-swing to throw it. A punch, a weapon strike or a thrown object can knock down an enemy.
- Physical magazines, revolver cylinders and charging handles on supported weapons. Compatible guns share reserve ammunition.
- Two-handed support, a virtual shoulder stock and adjustable aiming aids.
- Optional headset audio routing and a separate gameplay recorder.

## Install and play

1. Run the original game once and connect the headset using its PC app.
2. Run the Windows installer, confirm the game executable and choose a separate writable folder for the mod.
3. Open **Kane & Lynch 2 VR Settings**, check your headset connection and select **Save & play**.

The portable ZIP contains the same mod. Extract it to a writable directory and run `KaneLynch2VRSettings.exe`. Python is optional for players who want to record video.

[Installation](docs/INSTALLATION.md) · [Controls](docs/CONTROLS.md) · [Recording gameplay](RECORDING.md) · [Known issues](docs/KNOWN-ISSUES.md)

## Settings

Use **Options > VR Settings** in the game for the original crosshair, hit markers, physical reloads and red laser. The desktop app manages the game location, headset connection, renderer and diagnostic logging. Fresh installs use DXVK. Profiles are available for Meta Quest Link, Virtual Desktop, SteamVR and OpenXR.

## Performance

DXVK can pass both eye images to the VR host through shared GPU textures. In two 4K tests on mission L04, this delivered 75% and 98% more complete stereo pairs per second than copying through the CPU. These measurements compare transfer methods in a development build. See the [test conditions and renderer differences](RELEASE-NOTES.md#rendering-and-performance).

## Source and builds

[Build from source](docs/BUILD.md) covers the compiler, checks and installer. [Architecture](docs/ARCHITECTURE.md) maps the project. The original mod code is under the [MIT license](LICENSE). Third-party components retain their [own licenses](docs/THIRD-PARTY-NOTICES.md). No game files are included.

## Known limitations

- Frame delivery depends on the mission, graphics settings, renderer and headset. Loading transitions can stutter or crash.
- Some original animations, collision boundaries and scripted interactions can disagree with the VR view. Cutscenes use the original framing by default.
- This release targets the single-player campaign. It does not send headset, hand or weapon poses to other players.

## Feedback

Please include the version, mission, game edition, renderer, headset and connection in [issue reports](https://github.com/andreystashev/kane-lynch2-vr/issues). Describe whether the problem appears in the headset, game window or both. [Troubleshooting](docs/KNOWN-ISSUES.md#diagnostic-logs) explains how to collect and review optional logs.
