# Architecture

The original game runs in a 32-bit process. Each VR host runs separately as a 64-bit process. The game module and host exchange poses, stereo frame identifiers and surface references through local shared memory.

| Location | Responsibility |
| --- | --- |
| `src/launcher.cpp`, `src/launcher/`, `src/profile.hpp` | Game selection, supported builds, launch and renderer selection |
| `build/game-module.json` | Translation units and libraries for the game DLL |
| `src/weapon_hands/`, `src/native_reload_kl2.cpp` | Tracked hands, weapon ownership, holsters, throws and physical reloads |
| `src/native_hud_kl2.cpp` | Original game HUD elements positioned for VR |
| `src/renderers/`, `src/native_stereo_views_kl2.hpp` | Renderer integration and stereo view preparation |
| `src/vr_bridge.cpp`, `src/gpu_shared9_producer.hpp` | Stereo frame transfer, DXVK texture sharing and CPU fallback |
| `src/kane_lynch2_vr_host.cpp` | Meta and OpenXR submission, pose updates and timing |
| `src/recording_mirror.hpp`, `tools-read/record-vr.py` | Opt-in compositor capture and MP4 encoding |
| `locales/`, `build/locales.py` | Localized game and device names used for recognition |
| `tests/`, `src/*test*.cpp` | Graphics integration fixtures and unit checks |
| `installer/` | Inno Setup project, release allowlist and installation checks |
| `vendor/` | Pinned third-party headers, libraries and renderer bundles |

The recorder discovers a live game using its shared-memory header and checks the process identity. The host publishes frames only while a separate recording request is active. Diagnostic logging is independent of recording.
