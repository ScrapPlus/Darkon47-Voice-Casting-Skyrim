# Builds VoiceCastingSpike.esp from Spriggit/ and compiles Source/Scripts into Scripts/.
#
# Reuses the toolchain from Favour-of-Deific-Royalty (Spriggit CLI, Creation Kit Papyrus compiler).
#
# Usage: .\build.ps1 [-Plugin] [-Scripts]   (no switches = both)
#        .\build.ps1 -Package 0.0.1         (build both, then zip to Skyrim Mods\Dist)
param(
    [switch]$Plugin,
    [switch]$Scripts,
    [string]$Package,
    [string]$Tools = "$PSScriptRoot\..\..\Favour-of-Deific-Royalty",
    [string]$ModsDir = "C:\Games\Skyrim\mods",
    [string]$VanillaSource = "$env:TEMP\fop-vanilla-source\Source\Scripts",
    [string]$GameDir = "D:\SteamLibrary\steamapps\common\Skyrim Special Edition"
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$espName = "VoiceCastingSpike.esp"
if (-not $Plugin -and -not $Scripts) { $Plugin = $true; $Scripts = $true }

if (Test-Path "$env:USERPROFILE\.dotnet\dotnet.exe") {
    $env:DOTNET_ROOT = "$env:USERPROFILE\.dotnet"
    $env:PATH = "$env:USERPROFILE\.dotnet;$env:PATH"
}

if ($Plugin) {
    & "$Tools\SpriggitTool\Spriggit.CLI.exe" deserialize -i "$root\Spriggit" -o "$root\$espName" -p Spriggit.Json.Skyrim -v 0.36.14
    if ($LASTEXITCODE -ne 0) { throw "Spriggit deserialize failed" }
}

if ($Scripts) {
    if (-not (Test-Path "$VanillaSource\Actor.psc")) {
        Write-Host "Extracting vanilla script sources to $VanillaSource"
        Expand-Archive "$GameDir\Data\Scripts.zip" -DestinationPath (Split-Path (Split-Path $VanillaSource)) -Force
    }
    $imports = @(
        "$root\Source\Scripts",
        "$ModsDir\skyrimnet\Source\Scripts",
        "$ModsDir\PapyrusUtil SE - Modders Scripting Utility Functions\Scripts\Source",
        "$ModsDir\Skyrim Script Extender (SKSE64)\Scripts\Source",
        $VanillaSource
    ) -join ";"
    New-Item -ItemType Directory -Force "$root\Scripts" | Out-Null
    $ErrorActionPreference = "Continue"
    # no -op: the optimiser silently produced no .pex for VCSpike_PlayerAlias (assembler hang)
    & "$Tools\papyrus-compiler\PapyrusCompiler.exe" "$root\Source\Scripts" -all -f="TESV_Papyrus_Flags.flg" -i="$imports" -o="$root\Scripts" 2>&1 |
        Where-Object { "$_" -match '\.psc\(\d|Batch compile|Failed on' } | ForEach-Object { "$_" }
    if ($LASTEXITCODE -ne 0) { throw "Papyrus compile failed" }
    $ErrorActionPreference = "Stop"
}

if ($Package) {
    # each version gets its own zip in the shared Skyrim Mods\Dist folder; earlier zips are kept
    $dist = Join-Path (Split-Path (Split-Path $root)) "Dist"
    $zip = "$dist\VoiceCasting-Spike-$Package.zip"
    if (Test-Path $zip) { throw "$zip already exists - bump the version" }
    $stage = Join-Path ([IO.Path]::GetTempPath()) "vcspike-stage"
    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    New-Item -ItemType Directory -Force "$stage\Scripts\Source", $dist | Out-Null
    Copy-Item "$root\$espName" $stage
    Copy-Item "$root\Scripts\*.pex" "$stage\Scripts"
    Copy-Item "$root\Source\Scripts\*.psc" "$stage\Scripts\Source"
    Copy-Item -Recurse "$root\SKSE" $stage
    Push-Location $stage
    tar -a -cf $zip *
    Pop-Location
    if ($LASTEXITCODE -ne 0) { throw "tar failed" }
    Write-Host "Packaged $zip"
}
