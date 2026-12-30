# Kane & Lynch 2 VR 0.7.3

## Two independent hands

- Aim and fire a different weapon in each hand, or carry two copies of the same gun. Each hand has its own trigger, weapon-specific crosshair and ammo display.
- Hold **Grip** to pick up and carry a weapon. Reach behind either shoulder with either hand to draw or stow it. You can carry two guns and keep two more on your shoulders.
- Stow a matching gun on an occupied shoulder to collect its ammo. Stowing a different model drops the old one. Compatible guns share loose rounds and keep separate magazines and chambers.
- Punch an enemy, strike with a gun or a held object, or throw a weapon to knock them down. You can also grab and throw extinguishers, gas cylinders and canisters while keeping a gun in your other hand.

## Reloading and aiming

- Press **X** for the left gun or **A** for the right. Take a fresh magazine from your belt, insert it and work the action when needed. You can eject a magazine with both hands occupied.
- Support a long gun with your free hand and shoulder it to steady your aim. Bringing the controllers close together smoothly returns aiming control to the firing hand. The virtual stock and reduced spread help with automatic fire, especially on SMGs.
- Open **Options > VR Settings** to change physical reloads, the original crosshair, hit markers and the red laser. Physical reloads are on by default.
- Improved pickups for weapons placed in missions, including long rifles. Fixed disappearing weapons around checkpoints, unintended reloads, sideways throws and vaulting with optimized rendering.

## Rendering and performance

The revised output pipeline keeps left and right images together from the game to the VR host. Supported gameplay renders both eyes from one game update. OpenXR can submit both views from a single texture array. The mod reduces repeated work on character models, weapon meshes, materials and the render queue.

- **DXVK** with GPU sharing is now the default for new installs. On supported hardware, Shared9 passes eye textures directly to the VR host on the GPU. This avoids copying full images through system memory.
- **D3D9On12** keeps its own GPU transfer path on compatible systems. It shares the improvements to scene preparation and stereo delivery.
- **Original Direct3D 9** benefits from the common CPU and stereo work. It remains available for compatibility. Shared9 requires DXVK.

| L04 at 3840 × 2160, DXVK | CPU copy | GPU sharing | Increase |
| --- | ---: | ---: | ---: |
| Standard settings | 26.0 pairs/s | 45.5 pairs/s | 75% |
| High settings with MSAA | 20.8 pairs/s | 41.1 pairs/s | 98% |

These short VR Render Lab tests compared transfer modes in the same development build without a headset. They measured complete stereo pairs received per second. The figures apply only to these DXVK modes. Gains over 0.6.41 depend on which mode you used before. Actual headset frame rate depends on the scene, hardware and runtime. Existing installations keep their renderer choice.

## Recording and source

- The optional recorder saves 1080p60 MP4 files. Press **Ctrl+F10** to start and **Ctrl+F11** to save. Recording works with diagnostic logging off. The recorder now handles encoder stalls separately from live frame capture.
- The mod source is available under the MIT license. The launcher and settings build from this repository. Third-party components keep their own licenses. You need your own copy of the game.

## Compatibility

The full VR inventory supports Steam Standard (build 3684) and GOG 1.1. This is a single-player release. There is no network synchronization of VR poses or items. Mission transitions can still stutter or crash. Close the game and the recorder before updating.
