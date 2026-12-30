param(
    [string]$OutputDirectory = 'dist-kane-lynch2-vr-0.7.3',
    [string]$Toolchain = ''
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$Toolchain = & (Join-Path $PSScriptRoot 'build/Resolve-Toolchain.ps1') -Toolchain $Toolchain
$dist = if([IO.Path]::IsPathRooted($OutputDirectory)){[IO.Path]::GetFullPath($OutputDirectory)}else{[IO.Path]::GetFullPath((Join-Path $root $OutputDirectory))}
$cache = Join-Path $root '.cache-build'
New-Item -ItemType Directory -Force $dist, "$cache\x86", "$cache\x64" | Out-Null
# Serialize this workspace's compiler cache and refuse to replace loaded files.
$buildLock = [IO.File]::Open((Join-Path $cache 'build.lock'),[IO.FileMode]::OpenOrCreate,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
$previousToolchain = $env:LLVM_MINGW_ROOT
try {
$env:LLVM_MINGW_ROOT = $Toolchain
foreach($process in @(Get-Process kl2,KaneLynch2VRHost,KaneLynch2OpenXRHost,KaneLynch2VRSettings,LaunchVR -ErrorAction SilentlyContinue)) {
    foreach($module in @($process.Modules)) {
        if($module.ModuleName -in @('KaneLynch2VR.dll','KaneLynch2VRHost.exe','KaneLynch2OpenXRHost.exe','KaneLynch2VRSettings.exe','LaunchVR.exe') -and
           [string]::Equals([IO.Path]::GetDirectoryName($module.FileName),$dist,[StringComparison]::OrdinalIgnoreCase)) {
            throw "Package is in use by PID $($process.Id): $dist. Close that session or select a new -OutputDirectory."
        }
    }
}

$bin = Join-Path $toolchain 'bin'
$clang32 = Join-Path $bin 'i686-w64-mingw32-clang++.exe'
$clang64 = Join-Path $bin 'x86_64-w64-mingw32-clang++.exe'
$cc32 = Join-Path $bin 'i686-w64-mingw32-clang.exe'
$cc64 = Join-Path $bin 'x86_64-w64-mingw32-clang.exe'
foreach($compiler in @($clang32,$clang64,$cc32,$cc64)){
    if(-not (Test-Path $compiler)){ throw "Missing compiler: $compiler" }
}

$src = Join-Path $root 'src'
$versionMatch=[regex]::Match([IO.File]::ReadAllText((Join-Path $src 'kane_lynch2_vr.cpp')), '(\d+\.\d+\.\d+)-kane-lynch2-vr')
if(-not $versionMatch.Success){throw 'Missing production version'}
$packageVersion=$versionMatch.Groups[1].Value
$mh = Join-Path $root 'vendor\minhook'
$mhInclude = Join-Path $mh 'include'

function CompileEach($cc, $sources, $objDir, $flags) {
    $objects = @()
    foreach($source in $sources){
        $obj = Join-Path $objDir (([IO.Path]::GetFileNameWithoutExtension($source)) + '.obj')
        $unitFlags = @()
        if($gameModule.cFlags) {
            foreach($item in $gameModule.cFlags.PSObject.Properties) {
                if((Join-Path $root $item.Name) -eq $source){ $unitFlags = @($item.Value) }
            }
        }
        & $cc @flags @unitFlags -c $source -o $obj 2>&1 | ForEach-Object { Write-Host "  $_" }
        if($LASTEXITCODE -ne 0){ throw "Compilation failed: $source" }
        $objects += $obj
    }
    return $objects
}

# A partial rebuild must not be selected as current.
'{"schema":1,"graphicsChecked":false}' | Set-Content -LiteralPath (Join-Path $dist 'package-ready.json') -Encoding UTF8
Write-Host "== Reproducible owned D3D9On12 selector =="
& (Join-Path $root 'build-on12-renderer.ps1')
if(-not $?){throw 'D3D9On12 selector build/test failed'}
if((Get-FileHash "$cache\on12-renderer\d3d9.dll" -Algorithm SHA256).Hash -ne (Get-FileHash "$root\vendor\d3d9on12-x86\d3d9.dll" -Algorithm SHA256).Hash){
    throw 'D3D9On12 selector differs from pinned vendor binary. Rebuild with the documented LLVM-MinGW toolchain.'
}


& python -B (Join-Path $root 'build/locales.py') (Join-Path $cache 'locales.generated.hpp')
if ($LASTEXITCODE) {throw 'Language compilation failed'}
Write-Host "== KaneLynch2VR.dll (x86 game module) =="
$gameModule = Get-Content -Raw -LiteralPath (Join-Path $root 'build/game-module.json') | ConvertFrom-Json
$gameSources = $gameModule.cpp | ForEach-Object { Join-Path $root $_ }
$hookSources = $gameModule.c | ForEach-Object { Join-Path $root $_ }
$gameLibraries = $gameModule.libraries | ForEach-Object { "-l$_" }
$mh32 = CompileEach $cc32 $hookSources "$cache\x86" @('-O2')
# Check the actual optimized guard object, including its x86 exception table.
$guardTest = Join-Path $cache 'x86/render-read-kl2-test.exe'
& $clang32 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $cache -I $src (Join-Path $src 'render_read_kl2_test.cpp') (Join-Path $cache 'x86/render_read_kl2.obj') -o $guardTest
if($LASTEXITCODE -ne 0){throw 'Render reader fixture build failed'}
& $guardTest
if($LASTEXITCODE -ne 0){throw 'Render reader guard failed'}
$queueTest = Join-Path $cache 'x86/render-queue-kl2-test.exe'
& $clang32 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $cache -I $src (Join-Path $src 'render_dispatch_kl2_test.cpp') (Join-Path $cache 'x86/render_read_kl2.obj') -o $queueTest
if($LASTEXITCODE -ne 0){throw 'Render queue fixture build failed'}
& $queueTest
if($LASTEXITCODE -ne 0){throw 'Render queue guard failed'}
$bindingTest = Join-Path $cache 'x86/render-binding-kl2-test.exe'
& $clang32 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $cache -I $src -I $mhInclude (Join-Path $src 'native_material_kl2_test.cpp') -o $bindingTest
if($LASTEXITCODE -ne 0){throw 'Shader binding fixture build failed'}
& $bindingTest
if($LASTEXITCODE -ne 0){throw 'Shader binding layout failed'}
$mod32 = CompileEach $clang32 $gameSources "$cache\x86" @(
    '-std=c++17','-O2','-Wall','-Wextra','-Werror','-I',$mhInclude,'-I',$cache,'-I',$src
)
& $clang32 ($mod32 + $mh32) -shared -static -o "$dist\KaneLynch2VR.dll" @gameLibraries 2>&1 | ForEach-Object { Write-Host "  $_" }
if($LASTEXITCODE -ne 0){ throw "Link failed: KaneLynch2VR.dll" }

Write-Host "== LaunchVR.exe (x86 launcher) =="
$launch32 = CompileEach $clang32 @("$src\launcher.cpp","$src\audio_guard.cpp","$src\audio_route.cpp") "$cache\x86" @('-std=c++17','-O2','-Wall','-Wextra','-Werror','-municode','-I',$cache,'-I',$src)
& $clang32 $launch32 -static -municode -o "$dist\LaunchVR.exe" -lbcrypt -lole32 -luuid -ldsound -ladvapi32 2>&1 | ForEach-Object { Write-Host "  $_" }
if($LASTEXITCODE -ne 0){ throw "Link failed: LaunchVR.exe" }

Write-Host '== KaneLynch2VRSettings.exe (Win32 settings) =='
& $clang32 -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -mwindows -I $cache -I $src "$src\settings_ui.cpp" -o "$dist\KaneLynch2VRSettings.exe" -lbcrypt -lcomdlg32 -lcomctl32 -lshell32 -lole32 -lgdi32 -luser32 -ladvapi32 -ldwmapi -luxtheme
if($LASTEXITCODE -ne 0){throw 'Settings UI build failed'}
foreach($renderer in @('dxvk','d3d9on12')) {
    $rendererOutput=Join-Path $dist "renderer-$renderer-x86"
    New-Item -ItemType Directory -Force $rendererOutput | Out-Null
    Copy-Item "$root\vendor\$renderer-x86\*" $rendererOutput -Force
}

Write-Host "== KaneLynch2VRHost.exe (x64 Meta compositor) =="
$host64 = CompileEach $clang64 @("$src\kane_lynch2_vr_host.cpp") "$cache\x64" @('-std=c++17','-O2','-municode','-I',$cache,'-I',$src,'-I',"$root\vendor")
& $clang64 $host64 -static -municode -o "$dist\KaneLynch2VRHost.exe" -ld3d11 -ldxgi -luser32 -ladvapi32 2>&1 | ForEach-Object { Write-Host "  $_" }
if($LASTEXITCODE -ne 0){ throw "Link failed: KaneLynch2VRHost.exe" }

Write-Host '== KaneLynch2OpenXRHost.exe (x64 OpenXR compositor) =='
& $clang64 -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -DKL2_OPENXR_HOST=1 -I $cache -I $src -I "$root\vendor" "$src\kane_lynch2_vr_host.cpp" -o "$dist\KaneLynch2OpenXRHost.exe" -ld3d11 -ldxgi -luser32 -ladvapi32
if($LASTEXITCODE -ne 0){throw 'Link failed: KaneLynch2OpenXRHost.exe'}
foreach($dependency in @('openxr_loader.dll','OPENXR-LICENSE','JSONCPP-LICENSE','OPENVR-LICENSE')){Copy-Item (Join-Path "$root\vendor" $dependency) $dist -Force}


if (!(Test-Path -LiteralPath "$dist\vr.ini")) { Copy-Item "$root\vr-release.ini" "$dist\vr.ini" }
foreach ($item in @('LICENSE','Collect-KL2-Diagnostics.cmd','Collect-KL2-Diagnostics.ps1','Launch-KaneLynch2-VR.cmd','KaneLynch2VRSettings.cmd','Record-KaneLynch2-VR.cmd','THIRD-PARTY-AUDIO.txt','RECORDING.md')) {
    Copy-Item (Join-Path $root $item) $dist -Force
}
New-Item -ItemType Directory -Force (Join-Path $dist 'tools-read') | Out-Null
Copy-Item "$root\tools-read\record-vr.py" "$dist\tools-read" -Force
function Write-KL2BuildManifest([bool]$DevelopmentBuild) {
    $files = @{}
    foreach ($name in @('LaunchVR.exe','KaneLynch2VR.dll','KaneLynch2VRHost.exe',
                        'KaneLynch2VRSettings.exe','KaneLynch2OpenXRHost.exe','openxr_loader.dll')) {
        $files[$name] = (Get-FileHash -LiteralPath (Join-Path $dist $name) -Algorithm SHA256).Hash.ToLowerInvariant()
    }
    $ready = @{schema=1; version=$packageVersion; graphicsChecked=(!$DevelopmentBuild); files=$files}

    $temporaryReady = Join-Path $dist 'package-ready.json.tmp'
    $ready | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $temporaryReady -Encoding UTF8
    Move-Item -LiteralPath $temporaryReady -Destination (Join-Path $dist 'package-ready.json') -Force
}

$tests = @('vr_inventory_kl2_test','native_helicopter_kl2_test','native_dual_kl2_test',
    'native_weapon_kl2_test','native_skin_math_test','native_rig_math_test','stereo_pair_tests',
    'native_hands_kl2_test','native_camera_math_test','release_policy_test',
    'hands_tests','native_throwable_kl2_test','native_vault_kl2_test','vr_inventory_world_kl2_test',
    'native_weapon_obstacle_kl2_test','weapon_hands/primary_alignment_test',
    'weapon_hands/stable_029_test','weapon_hands/held_pose_test')
foreach ($test in $tests) {
    $out = Join-Path $cache ((Split-Path $test -Leaf)+'.exe')
    & $clang32 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $cache -I $src -I $mhInclude "$src\$test.cpp" -o $out -lbcrypt
    if ($LASTEXITCODE) { throw "Cannot build $test" }
    & $out
    if ($LASTEXITCODE) { throw "Failed $test" }
}
$vaultTest=Join-Path $cache 'native_vault_hooks_kl2_test.exe'
& $clang32 -std=c++17 -O2 -msse2 -Wall -Wextra -Werror -static -I $cache -I $src -I $mhInclude "$src\native_vault_hooks_kl2_test.cpp" @mh32 -o $vaultTest -lbcrypt
if($LASTEXITCODE -ne 0){throw 'Vault and pose fixture compile failed'}
& $vaultTest
if($LASTEXITCODE -ne 0){throw 'Vault and pose fixture failed'}
$recordingTest=Join-Path $cache 'kl2-recording-mirror-x64.exe'
& $clang64 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $cache -I $src -I "$root\vendor" "$root\tests\kl2_recording_mirror_test.cpp" -o $recordingTest -ld3d11 -ldxgi
if($LASTEXITCODE -ne 0){throw 'Recording mirror adapter compile failed'}
& $recordingTest
if($LASTEXITCODE -ne 0){throw 'Recording mirror demand/cadence/ABI checks failed'}

    $stereoOutputsTest=Join-Path $cache 'kl2_native_stereo_outputs-x86.exe'
    & $clang32 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $cache -I $src "$src\native_stereo_outputs_kl2_test.cpp" -o $stereoOutputsTest -ld3d9 -luser32
    if($LASTEXITCODE -ne 0){throw 'Native stereo output fixture compile failed'}
    & $stereoOutputsTest
    if($LASTEXITCODE -ne 0){throw 'Native stereo output fixture failed'}
    $readbackTest=Join-Path $cache 'kl2_cpu_readback_fixture-x86.exe'
    & $clang32 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $cache -I $src -I $mhInclude "$root\tests\kl2_cpu_readback_fixture.cpp" @mh32 -o $readbackTest -ld3d9 -luser32
    if($LASTEXITCODE -ne 0){throw 'Actual readback lifetime fixture compile failed'}
    & $readbackTest
    if($LASTEXITCODE -ne 0){throw 'Actual readback lifetime fixture failed'}

& "$root\test-gpu-transport.ps1" -PackageDirectory $dist
if(-not $?){throw 'Graphics transport failed'}
    $openxrTest=Join-Path $cache 'kl2-openxr-adapter-test.exe'
    & $clang64 -std=c++17 -O2 -Wall -Wextra -Werror -static -I $cache -I $src -I "$root\vendor" "$src\kl2_openxr_adapter_test.cpp" -o $openxrTest -ld3d11 -ldxgi -luser32 -ladvapi32 -lgdi32 -luuid
    if($LASTEXITCODE -ne 0){throw 'Production OpenXR/hand pose fixture compile failed'}
    & $openxrTest
    if($LASTEXITCODE -ne 0){throw 'Production OpenXR/hand pose fixture failed'}

Write-KL2BuildManifest $false
Write-Host "Package $dist"
} finally {
    $env:LLVM_MINGW_ROOT = $previousToolchain
    $buildLock.Dispose()
}
