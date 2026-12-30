param([string]$OutputDirectory = '.cache-build\on12-renderer',[switch]$EnableMemoryPolicy,[switch]$StockMemoryPolicy)
$ErrorActionPreference='Stop'
$root=$PSScriptRoot
$Toolchain = & (Join-Path $PSScriptRoot 'build/Resolve-Toolchain.ps1')
$clang=Join-Path $toolchain 'bin\i686-w64-mingw32-clang++.exe'
$cc=Join-Path $toolchain 'bin\i686-w64-mingw32-clang.exe'
$output=if([IO.Path]::IsPathRooted($OutputDirectory)){[IO.Path]::GetFullPath($OutputDirectory)}else{Join-Path $root $OutputDirectory}
New-Item -ItemType Directory -Force $output | Out-Null
$objects=@()
foreach($name in @('buffer','hook','trampoline','hde\hde32')){
    $obj=Join-Path $output ((Split-Path $name -Leaf)+'.obj')
    & $cc -O2 -c (Join-Path $root "vendor\minhook\src\$name.c") -o $obj
    if($LASTEXITCODE -ne 0){throw 'On12 MinHook compilation failed'}
    $objects+=$obj
}
$flags=@('-std=c++17','-O2','-Wall','-Wextra','-Werror','-static','-I',"$root\src",'-I',"$root\vendor\minhook\include")
& $clang @flags "$root\tests\kl2_on12_memory_fixture.cpp" @objects -o "$output\memory-policy-test.exe"
if($LASTEXITCODE -ne 0){throw 'On12 memory fixture compilation failed'}
if($EnableMemoryPolicy -and $StockMemoryPolicy){throw 'Select either bounded or stock memory policy'}
$policy=if($StockMemoryPolicy){'0'}else{'1'}
& $clang @flags "-DKL2_ON12_MEMORY_POLICY=$policy" "$root\src\renderers\on12_selector.cpp" "$root\src\renderers\on12_selector.def" @objects -shared '-Wl,--kill-at,--no-insert-timestamp' -o "$output\d3d9.dll"
if($LASTEXITCODE -ne 0){throw 'On12 selector build failed'}
& "$output\memory-policy-test.exe" "$output\d3d9.dll" $policy
if($LASTEXITCODE -ne 0){throw 'On12 memory fixture failed'}
Get-FileHash -Algorithm SHA256 "$output\d3d9.dll"
