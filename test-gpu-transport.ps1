param([string]$PackageDirectory='dist-kane-lynch2-vr-0.7.3')
$ErrorActionPreference='Stop'
$root=$PSScriptRoot
$bin = Join-Path (& (Join-Path $PSScriptRoot 'build/Resolve-Toolchain.ps1')) 'bin'
$cache=Join-Path $root '.cache-build'
New-Item -ItemType Directory -Force $cache | Out-Null
foreach($arch in @('i686','x86_64')) {
    $role=if($arch -eq 'i686'){'producer'}else{'consumer'}
    $libs=if($arch -eq 'i686'){@('-ld3d9','-luser32','-ladvapi32')}else{@('-ld3d11','-ldxgi','-luser32','-ladvapi32')}
    & "$bin\$arch-w64-mingw32-clang++.exe" -std=c++17 -O2 -static -municode -I "$root\src" -I "$root\vendor" "$root\tests\kl2_gpu_transport_fixture.cpp" -o "$cache\kl2-gpu-$role.exe" @libs
    if($LASTEXITCODE -ne 0){throw "GPU fixture compile failed: $role"}
}
& "$cache\kl2-gpu-producer.exe" "$cache\kl2-gpu-consumer.exe"
if($LASTEXITCODE -ne 0){throw 'Cross-architecture GPU test failed'}
& "$cache\kl2-gpu-producer.exe" "$cache\kl2-gpu-consumer.exe" baseline
if($LASTEXITCODE -ne 0){throw 'Cross-architecture baseline GPU test failed'}
& "$cache\kl2-gpu-producer.exe" "$cache\kl2-gpu-consumer.exe" msaa
if($LASTEXITCODE -ne 0){throw 'Cross-architecture MSAA GPU test failed'}
& "$bin\i686-w64-mingw32-clang++.exe" -std=c++17 -O2 -Wall -Wextra -Werror -static -municode "$root\tests\kl2_renderer_fixture.cpp" -o "$cache\kl2-renderer-fixture.exe" -lbcrypt
if($LASTEXITCODE -ne 0){throw 'Renderer fixture compile failed'}
$package=if([IO.Path]::IsPathRooted($PackageDirectory)){$PackageDirectory}else{Join-Path $root $PackageDirectory}
& "$cache\kl2-renderer-fixture.exe" $package
if($LASTEXITCODE -ne 0){throw 'Renderer ownership test failed'}
& "$bin\i686-w64-mingw32-clang++.exe" -std=c++17 -O2 -Wall -Wextra -Werror -static -municode "$root\tests\kl2_graphics_profile_fixture.cpp" -o "$cache\kl2-graphics-profile-fixture.exe" -lbcrypt -ladvapi32
if($LASTEXITCODE -ne 0){throw 'Graphics profile fixture compile failed'}
& "$cache\kl2-graphics-profile-fixture.exe"
if($LASTEXITCODE -ne 0){throw 'Graphics profile restore/ownership test failed'}
