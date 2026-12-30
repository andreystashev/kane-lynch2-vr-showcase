param([string]$Toolchain = '', [switch]$Optional)

# One compiler root for the launcher, game module, both VR hosts and fixtures.
$ErrorActionPreference = 'Stop'
if (!$Toolchain) { $Toolchain = $env:LLVM_MINGW_ROOT }
if (!$Toolchain) { $Toolchain = $env:VR_TOOLCHAIN }
if (!$Toolchain) { $Toolchain = Join-Path $PSScriptRoot '../tools/llvm-mingw-20261006-ucrt-x86_64' }
if (Test-Path -LiteralPath (Join-Path $Toolchain 'bin/i686-w64-mingw32-clang++.exe') -PathType Leaf) {
    return (Resolve-Path -LiteralPath $Toolchain).ProviderPath
}
if (!$Optional) {
    throw "LLVM-MinGW unavailable at $Toolchain. Set LLVM_MINGW_ROOT to the directory containing bin."
}
