# Build from source

Use a Git checkout on Windows x64, PowerShell, Git, Python 3.10+ and the **20261006 UCRT x86_64** release of [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw/releases). Both i686 and x86_64 targets are required. The D3D9On12 selector build checks its output against the pinned binary, so a different compiler may fail this check. Use a Windows graphics session with D3D9, D3D11 and D3D9On12 support. No game files or headset are required for these checks.

## Runtime

From the repository root, set the toolchain path to the directory containing `bin`.

```powershell
$env:LLVM_MINGW_ROOT = 'C:\tools\llvm-mingw-20261006-ucrt-x86_64'
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-vr.ps1
```

The script generates localized lookup tables, compiles the 32-bit game module and launcher, builds both 64-bit VR hosts and the settings app, and runs the rendering, input, inventory, recording and OpenXR checks. It uses a single `.cache-build` directory. A successful build writes `package-ready.json` with `graphicsChecked` set to true in `dist-kane-lynch2-vr-0.7.3`. Keep the game closed when rebuilding that directory.

## Recorder and packaging checks

Install FFmpeg with libx264 on PATH to run video checks. See [Recording](../RECORDING.md) for playback capture dependencies.

```powershell
python -B tools-read/test_record_vr.py
python -B installer/test_stage_release.py
```

Tests use temporary files, private recorder messages and generated frames. These checks do not measure live headset performance.

## Windows installer

Install Inno Setup with `ISCC.exe` on PATH or pass `-Compiler` with its full path. Run from a Git checkout with the intended sources committed. The packager records the commit ID. When working from a source archive, initialize a local Git repository and commit the extracted sources first.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build-installer.ps1 -PackageDirectory dist-kane-lynch2-vr-0.7.3
```

The script validates the runtime receipt, builds the installation guard, runs staging and upgrade checks, and writes the installer, portable ZIP, checksums and release manifest in a new subdirectory of `dist-installer`. It runs the asset verifier before returning. Distribute only the verified assets. The local build report and compiler cache may include local paths.
