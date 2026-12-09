# Publish a packaged build as a GitHub release. .github/workflows/nexus.yml then uploads the zip to
# the Nexus Mods page (Skyrim SE mod 198482) as a new version of its file.
#
# usage: .\build.ps1 -Package 0.18.0 ; commit and push ; .\release.ps1 -Version 0.18.0
#        .\build.ps1 -PackageAddons  ; commit and push ; .\release.ps1 -Addon Metamagic
#        -Since 0.10.2   notes cover every changelog section newer than 0.10.2 (default: this version's only)
#        -Note "text"    a line put before the notes
#
# tags: v<version> (Voice Casting), metamagic-v<version>, recitations-v<version>
param(
    [string]$Version,
    [ValidateSet("Metamagic", "Recitations")][string]$Addon,
    [string]$Since,
    [string]$Note
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$dist = Join-Path (Split-Path $root) "Dist"

if ($Addon) {
    $dir = "$root\submods\$Addon"
    $ver = (Get-Content "$dir\VERSION" -TotalCount 1).Trim()
    $tag = "$($Addon.ToLower())-v$ver"
    $zip = "$dist\VoiceCasting-$Addon.zip"
    $log = "$dir\CHANGELOG.md"
    $title = "VoiceCasting $Addon $ver"
} elseif ($Version) {
    $ver = $Version
    $tag = "v$ver"
    $zip = "$dist\VoiceCasting.zip"
    $log = "$root\CHANGELOG.md"
    $title = "VoiceCasting $ver"
} else {
    throw "give -Version X.Y.Z (Voice Casting) or -Addon Metamagic|Recitations"
}

# the zip must be this build
if (-not (Test-Path $zip)) { throw "$zip is missing; package it first" }
$meta = Get-Content "$zip.meta" -Raw
if ($meta -notmatch "(?m)^version=$([regex]::Escape($ver))\s*$") { throw "$zip.meta is not version $ver; package it first" }

# the release points at what is on GitHub
Push-Location $root
try {
    if (git status --porcelain) { throw "commit first: the working tree has changes" }
    git fetch -q
    $head = git rev-parse HEAD
    if ($head -ne (git rev-parse "@{u}")) { throw "push first: HEAD is not on GitHub" }

    # notes: this version's changelog section, or every section newer than -Since
    $sections = [regex]::Split((Get-Content $log -Raw), "(?m)^(?=## )") | Where-Object { $_ -match "^## " }
    $notes = @()
    $found = $false
    foreach ($s in $sections) {
        $heading = ($s -split "`n", 2)[0].Trim().Substring(3).Trim()
        if ($heading -eq $ver) { $found = $true }
        if (-not $found) { continue }
        if ($Since -and $heading -eq $Since) { break }
        $notes += $s.TrimEnd()
        if (-not $Since) { break }
    }
    if (-not $found) { throw "$log has no '## $ver' section" }
    $file = Join-Path ([IO.Path]::GetTempPath()) "vcast-release-notes.md"
    if ($Note) { $notes = @($Note) + $notes }
    [IO.File]::WriteAllText($file, ($notes -join "`n`n") + "`n", (New-Object Text.UTF8Encoding $false))

    gh release create $tag $zip --title $title --notes-file $file --target $head
    if ($LASTEXITCODE) { throw "gh release create failed" }
    Write-Host "Released $tag; the Nexus upload runs in GitHub Actions (gh run list -w nexus.yml)"
} finally {
    Pop-Location
}
