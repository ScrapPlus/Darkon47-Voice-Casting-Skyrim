# Builds VoiceCasting.esp from Spriggit/ and compiles Source/Scripts into Scripts/.
#
# Reuses the toolchain from Favour-of-Deific-Royalty (Spriggit CLI, Creation Kit Papyrus compiler).
#
# Usage: .\build.ps1 [-Plugin] [-Scripts]   (no switches = both)
#        .\build.ps1 -Package 0.0.1         (build both, then zip to Skyrim Mods\Dist)
#        .\build.ps1 -PackageAddons         (zip each add-on at its VERSION, from native\build.ps1's DLLs)
#        then commit, push and .\release.ps1: a GitHub release, which the nexus.yml workflow
#        uploads to the Nexus Mods page
param(
    [switch]$Plugin,
    [switch]$Scripts,
    [string]$Package,
    [switch]$PackageAddons,
    [string]$Tools = "$PSScriptRoot\..\Favour-of-Deific-Royalty",
    [string]$ModsDir = "C:\Games\MantrasOfMara\mods",
    [string]$VanillaSource = "$env:TEMP\fop-vanilla-source\Source\Scripts",
    [string]$GameDir = "D:\SteamLibrary\steamapps\common\Skyrim Special Edition"
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$espName = "VoiceCasting.esp"
if (-not $Plugin -and -not $Scripts -and -not $PackageAddons) { $Plugin = $true; $Scripts = $true }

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
        "$ModsDir\powerofthree's Papyrus Extender\Source\scripts",
        "$ModsDir\JContainers SE\scripts\source",
        "$Tools\papyrus-compiler\imports",
        "$ModsDir\Skyrim Script Extender (SKSE64)\Scripts\Source",
        $VanillaSource
    ) -join ";"
    New-Item -ItemType Directory -Force "$root\Scripts" | Out-Null
    # One file at a time with a timeout: batch mode (-all) runs parallel assemblers that
    # intermittently hang, and -op hung outright on the spike. A hung file is retried once.
    $log = Join-Path ([IO.Path]::GetTempPath()) "vcast-compile.txt"
    $failed = @()
    foreach ($psc in Get-ChildItem "$root\Source\Scripts\*.psc") {
        $ok = $false
        foreach ($attempt in 1..2) {
            $p = Start-Process -FilePath "$Tools\papyrus-compiler\PapyrusCompiler.exe" -NoNewWindow -PassThru `
                -ArgumentList $psc.Name, "-f=TESV_Papyrus_Flags.flg", "-i=`"$imports`"", "-o=`"$root\Scripts`"" `
                -RedirectStandardOutput $log -RedirectStandardError "$log.err"
            if (-not $p.WaitForExit(120000)) {
                Get-Process PapyrusAssembler, PapyrusCompiler -ErrorAction SilentlyContinue | Stop-Process -Force
                Write-Host "$($psc.Name): compiler hung (attempt $attempt)"
                continue
            }
            Get-Content $log, "$log.err" | Where-Object { "$_" -match '\.psc\(\d' } | ForEach-Object { "$_" }
            $ok = (Get-Content $log -Raw) -match "1 succeeded, 0 failed"
            break
        }
        if (-not $ok) { $failed += $psc.Name }
    }
    Write-Host "Compiled $((Get-ChildItem "$root\Source\Scripts\*.psc").Count - $failed.Count) scripts, $($failed.Count) failed"
    if ($failed.Count -gt 0) { throw "Papyrus compile failed: $($failed -join ', ')" }
}

# Zips are unversioned (VoiceCasting.zip, replaced each build); MO2 gets the version from <zip>.meta
# beside it and from meta.ini inside it. Windows' own tar.exe writes real zips (Git Bash's tar doesn't).
$tarExe = "$env:SystemRoot\System32\tar.exe"
function Write-Mo2Meta([string]$zipPath, [string]$modName, [string]$version) {
    Set-Content -Path "$zipPath.meta" -Encoding ascii -Value (@(
        "[General]", "gameName=SkyrimSE", "modID=0", "fileID=0", "name=$modName", "modName=$modName",
        "version=$version", "newestVersion=", "category=0", "fileCategory=1", "repository=",
        "installed=false", "uninstalled=false", "paused=false", "removed=false") -join "`r`n")
}
function Write-Zip([string]$stage, [string]$zip, [string]$modName, [string]$version) {
    Set-Content -Path "$stage\meta.ini" -Encoding ascii -Value "[General]`r`nversion=$version`r`n"
    if (Test-Path $zip) { Remove-Item $zip }
    Push-Location $stage
    & $tarExe -a -cf $zip *
    $code = $LASTEXITCODE
    Pop-Location
    if ($code -ne 0) { throw "tar failed for $zip" }
    $head = [IO.File]::ReadAllBytes($zip)[0..3]
    if ($head[0] -ne 0x50 -or $head[1] -ne 0x4B) { throw "$zip is not a zip file" }
    Write-Mo2Meta $zip $modName $version
    Write-Host "Packaged $zip ($modName $version)"
}

# 0.18.1: CommonLibSSE NG's MIT notice, which its licence asks to go with the plugin, in every zip
function Add-License($stage, $name, $version) {
    $dir = "$stage\SKSE\Plugins\VoiceCasting\Licenses\$name"
    New-Item -ItemType Directory -Force $dir | Out-Null
    Copy-Item "$root\third-party\THIRD-PARTY-NOTICES.txt" $dir
}

if ($Package) {
    $dist = Join-Path (Split-Path $root) "Dist"
    $stage = Join-Path ([IO.Path]::GetTempPath()) "vcast-stage"
    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    New-Item -ItemType Directory -Force "$stage\Scripts\Source", $dist | Out-Null
    Copy-Item "$root\$espName" $stage
    Copy-Item "$root\Scripts\*.pex" "$stage\Scripts"
    Copy-Item "$root\Source\Scripts\*.psc" "$stage\Scripts\Source"
    Copy-Item -Recurse "$root\MCM" $stage
    # VoiceCasting.dll from native\build.ps1
    $dll = "$root\native\package\SKSE\Plugins\VoiceCasting.dll"
    if (-not (Test-Path $dll)) { throw "build native\build.ps1 first: $dll is missing" }
    New-Item -ItemType Directory -Force "$stage\SKSE\Plugins\VoiceCasting" | Out-Null
    Copy-Item $dll "$stage\SKSE\Plugins"
    # the optional settings page (0.11.0): the same files for Magelight UI and Prisma UI, with the MCM's
    # config.json as config.js so both menus offer the same settings; Page.json picks the host and a key
    $configJs = "window.VC_MCM = " + (Get-Content "$root\MCM\Config\VoiceCasting\config.json" -Raw) + ";`n"
    foreach ($dir in "$stage\Magelight\VoiceCasting", "$stage\PrismaUI\views\VoiceCasting") {
        New-Item -ItemType Directory -Force $dir | Out-Null
        Copy-Item "$root\page\index.html" $dir
        # 0.12.0: the prediction overlay and the tree it shares with index.html
        Copy-Item "$root\page\overlay.html" $dir
        Copy-Item "$root\page\predict.js" $dir
        # 0.13.0: spell runes, and the folder a custom rune font goes in
        Copy-Item "$root\page\runes.js" $dir
        New-Item -ItemType Directory -Force "$dir\fonts" | Out-Null
        Copy-Item "$root\page\fonts\README.txt" "$dir\fonts"
        [IO.File]::WriteAllText("$dir\config.js", $configJs, (New-Object Text.UTF8Encoding $false))
    }
    Copy-Item "$root\page\Page.json" "$stage\SKSE\Plugins\VoiceCasting"
    # the API for other mods' authors: the C++ headers and their documentation (VoiceCastingApi.psc
    # goes with the other sources above)
    New-Item -ItemType Directory -Force "$stage\SKSE\Plugins\VoiceCasting\API" | Out-Null
    Copy-Item "$root\native\include\VoiceCastingAPI.h", "$root\native\include\VoiceCastingAddon.h", "$root\docs\API.md" "$stage\SKSE\Plugins\VoiceCasting\API"
    # prebuilt incantations (tools\promote.ps1): SKSE\Plugins\VoiceCasting\Incantations\mode<N>\*.json
    if (Test-Path "$root\Incantations") {
        Copy-Item -Recurse "$root\Incantations" "$stage\SKSE\Plugins\VoiceCasting"
    }
    Add-License $stage "VoiceCasting" $Package
    Write-Zip $stage "$dist\VoiceCasting.zip" "VoiceCasting" $Package
}

if ($PackageAddons) {
    # each add-on (a git submodule under submods\) at the version in its VERSION file:
    # its DLL from native\build.ps1 and its Data files (submods\<Name>\SKSE)
    $dist = Join-Path (Split-Path $root) "Dist"
    $built = Join-Path $env:LOCALAPPDATA "vcast-build-e\Release"
    foreach ($name in "Metamagic", "Recitations") {
        $dir = "$root\submods\$name"
        if (-not (Test-Path "$dir\VERSION")) { Write-Host "$name is not checked out (git submodule update --init); skipped"; continue }
        $version = (Get-Content "$dir\VERSION" -TotalCount 1).Trim()
        $dll = "$built\VoiceCasting$name.dll"
        if (-not (Test-Path $dll)) { throw "build native\build.ps1 first: $dll is missing" }
        $stage = Join-Path ([IO.Path]::GetTempPath()) "vcast-stage-$name"
        if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
        New-Item -ItemType Directory -Force $stage | Out-Null
        Copy-Item -Recurse "$dir\SKSE" $stage
        Copy-Item $dll "$stage\SKSE\Plugins"
        Add-License $stage $name $version
        Write-Zip $stage "$dist\VoiceCasting-$name.zip" "VoiceCasting-$name" $version
    }
}
