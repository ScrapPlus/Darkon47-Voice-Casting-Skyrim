# Makes the incantations a game assigned into ones that ship with the mod.
#
# VoiceCasting.dll writes one file per plugin to SKSE\Plugins\VoiceCasting\Incantations\mode<N>\
# (in MO2's overwrite folder), with codes it gave on that machine under "added". This copies the
# chosen plugins' files into the project's Incantations\ folder with every code moved to "fixed",
# so build.ps1 -Package ships them and no player's game ever changes them.
#
#   .\tools\promote.ps1                          # every file for the default mode (3)
#   .\tools\promote.ps1 -Plugins Skyrim.esm,Dawnguard.esm -Mode 3
param(
    [string[]]$Plugins = @(),
    [int]$Mode = 3,
    [string]$From = "C:\Games\Skyrim\overwrite\SKSE\Plugins\VoiceCasting\Incantations"
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot
$source = Join-Path $From "mode$Mode"
$target = Join-Path $root "Incantations\mode$Mode"
New-Item -ItemType Directory -Force $target | Out-Null
$files = Get-ChildItem $source -Filter *.json | Where-Object { -not $_.Name.StartsWith("_") }
if ($Plugins.Count) { $files = $files | Where-Object { $Plugins -contains $_.BaseName } }
foreach ($f in $files) {
    $doc = Get-Content $f.FullName -Raw | ConvertFrom-Json
    $fixed = [ordered]@{}
    # what already shipped first, then this machine's codes
    foreach ($part in 'fixed', 'added') {
        if ($doc.$part) { $doc.$part.PSObject.Properties | ForEach-Object { if (-not $fixed.Contains($_.Name)) { $fixed[$_.Name] = $_.Value } } }
    }
    $sorted = [ordered]@{}
    $fixed.Keys | Sort-Object | ForEach-Object { $sorted[$_] = $fixed[$_] }
    $out = [ordered]@{ plugin = $doc.plugin; alphabet = $doc.alphabet; mode = $doc.mode; fixed = $sorted; added = [ordered]@{} }
    $json = $out | ConvertTo-Json -Depth 4
    [IO.File]::WriteAllText((Join-Path $target $f.Name), $json + "`n", (New-Object Text.UTF8Encoding $false))
    "{0}: {1} incantations" -f $doc.plugin, $sorted.Count
}
$meta = Join-Path $source "_meta.json"
if (Test-Path $meta) { Copy-Item $meta $target }
