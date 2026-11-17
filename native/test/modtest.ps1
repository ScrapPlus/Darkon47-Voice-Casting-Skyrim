# Offline check of modifier words (the API, 0.9.0): Windows' voice says incantations with and
# without modifier words around them, and recotest reports the spell and the modifiers it heard.
#
#   .\modtest.ps1 [-Listed]     -Listed: incantations listed in the grammar ("Only my spells")
param(
    [switch]$Listed,
    [switch]$Wait,
    [string]$Exe = (Join-Path $env:LOCALAPPDATA 'vcast-build-e\Release\recotest.exe'),
    [string]$Work = (Join-Path $env:TEMP 'vcast-modtest')
)
$ErrorActionPreference = 'Continue'
Add-Type -AssemblyName System.Speech
New-Item -ItemType Directory -Force $Work | Out-Null

# a few real incantations from the user's table, as the recogniser lists them
$spells = [ordered]@{ 'sparks' = 'ka zuka'; 'sunfire' = 'la duza'; 'healing' = 'la zidu'; 'flare' = 'ka zafi'; 'frostskull' = 'ka ludi' }
$lines = @($spells.GetEnumerator() | ForEach-Object { "$($_.Key)|$($_.Value)|1" }) + @('stop|stop|0')
$lines | Set-Content "$Work\phrases.txt" -Encoding ascii
$mods = @('power=magna', 'long=longa', 'triple=tria')

$spoken = @{ a = 'ah'; i = 'ee'; u = 'oo' }
function Respell([string]$code) {
    ($code -replace ' ', '' -split '(?<=[aiu])' | Where-Object { $_ } | ForEach-Object { $_.Substring(0, $_.Length - 1) + $spoken["$($_[-1])"] }) -join ' '
}
$tests = @(
    @{ say = 'ka zuka'; spell = 'sparks'; mods = '' },
    @{ say = 'magna ka zuka'; spell = 'sparks'; mods = 'power' },
    @{ say = 'ka zuka longa'; spell = 'sparks'; mods = 'long' },
    @{ say = 'tria la duza'; spell = 'sunfire'; mods = 'triple' },
    @{ say = 'magna la zidu longa'; spell = 'healing'; mods = 'power,long' },
    @{ say = 'la duza magna longa'; spell = 'sunfire'; mods = 'power,long' },
    @{ say = 'tria magna ka zafi'; spell = 'flare'; mods = 'triple,power' },
    @{ say = 'ka ludi'; spell = 'frostskull'; mods = '' },
    @{ say = 'magna'; spell = ''; mods = '' },
    @{ say = 'that was a long day'; spell = ''; mods = '' }
)
$voice = New-Object System.Speech.Synthesis.SpeechSynthesizer
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo 16000, ([System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen), ([System.Speech.AudioFormat.AudioChannel]::Mono)
$extra = @('--modifier') + $mods[0] + @('--modifier') + $mods[1] + @('--modifier') + $mods[2]
if ($Listed) { $extra += '--listed' }
if ($Wait) { $extra += '--wait' }
$ok = 0
foreach ($t in $tests) {
    $words = ($t.say -split ' ' | ForEach-Object { if ($_ -in 'magna', 'longa', 'tria') { $_ } elseif ($_ -cmatch '^[a-z]+$' -and $t.spell) { Respell $_ } else { $_ } }) -join ' '
    $voice.SetOutputToWaveFile("$Work\say.wav", $fmt); $voice.Speak($words); $voice.SetOutputToNull()
    $out = & $Exe "$Work\phrases.txt" "$Work\say.wav" 1 @extra 2>$null | Where-Object { $_ -like 'HEARD early*' -or $_ -like 'HEARD final*' } | Select-Object -First 1
    $f = ("$out" -replace '^HEARD ', '') -split '\|'
    $gotSpell = if ($f.Count -gt 1) { $f[1] } else { '' }
    $gotMods = if ($f.Count -gt 6) { $f[6] } else { '' }
    $pass = ($gotSpell -eq $t.spell) -and ($gotMods -eq $t.mods)
    if ($pass) { $ok++ }
    '{0,-4} said "{1}" -> spell "{2}" mods "{3}" (want "{4}" / "{5}")  heard "{6}"' -f $(if ($pass) { 'ok' } else { 'MISS' }), $t.say, $gotSpell, $gotMods, $t.spell, $t.mods, $(if ($f.Count -gt 2) { $f[2] } else { '' })
}
"$ok of $($tests.Count) as wanted"
