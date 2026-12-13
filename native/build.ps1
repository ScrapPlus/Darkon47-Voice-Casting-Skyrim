# Builds VoiceCasting.dll with CMake + vcpkg (VS 2022 Build Tools) and copies it to package\SKSE\Plugins.
#
#   CommonLibSSE-NG  <ClaudeCoding>\extern\CommonLibSSE-NG at commit 6d31e3244, its last MIT release (later ones are GPL), with submodules
#   vcpkg            <ClaudeCoding>\vcpkg, full history (vcpkg.json pins a builtin-baseline commit)
#   (<ClaudeCoding> is three folders up from this script, whichever drive it is on)
#
# The first build compiles CommonLibSSE-NG and the vcpkg packages and takes a while; later ones are quick.
param(
    [string]$Config = 'Release',
    [string]$CommonLib = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..\extern\CommonLibSSE-NG')),
    [string]$Vcpkg = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..\vcpkg')),
    [string]$BuildDir = (Join-Path $env:LOCALAPPDATA 'vcast-build-e')
)
# native tools write progress to stderr; that must not turn into an error
$ErrorActionPreference = 'Continue'
$root = $PSScriptRoot

$vsCmake = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
# MSYS2 / MinGW tools on PATH (Git for Windows' bash) confuse CMake's compiler detection
$clean = ($env:Path -split ';' | Where-Object { $_ -and $_ -notmatch 'msys|mingw|ucrt64|cygwin|\\usr\\bin' }) -join ';'
$env:Path = "$vsCmake;$clean"
$env:VCPKG_ROOT = $Vcpkg
$env:VCPKG_DISABLE_METRICS = '1'
$triplet = 'x64-windows-static-md'

# configure only when the project files changed since the last configure (it is the slow part)
$cache = Join-Path $BuildDir 'CMakeCache.txt'
$needConfigure = -not (Test-Path $cache)
if (-not $needConfigure) {
    $configured = (Get-Item $cache).LastWriteTime
    foreach ($f in 'CMakeLists.txt', 'vcpkg.json') {
        if ((Get-Item (Join-Path $root $f)).LastWriteTime -gt $configured) { $needConfigure = $true }
    }
}
if ($needConfigure) {
    cmake -S $root -B $BuildDir -G 'Visual Studio 17 2022' -A x64 `
        "-DCMAKE_TOOLCHAIN_FILE=$Vcpkg\scripts\buildsystems\vcpkg.cmake" `
        "-DVCPKG_TARGET_TRIPLET=$triplet" "-DVCPKG_HOST_TRIPLET=$triplet" `
        "-DCOMMONLIB_DIR=$CommonLib"
    if ($LASTEXITCODE -ne 0) { Write-Host "configure failed"; exit $LASTEXITCODE }
}

cmake --build $BuildDir --config $Config --parallel
if ($LASTEXITCODE -ne 0) { Write-Host "build failed"; exit $LASTEXITCODE }

$out = Join-Path $root 'package\SKSE\Plugins'
New-Item -ItemType Directory -Force $out | Out-Null
Copy-Item (Join-Path $BuildDir "$Config\VoiceCasting.dll") $out -Force
Write-Host "Packaged $out\VoiceCasting.dll"
exit 0
