# Offline check of what the two add-ons ship: Windows' voice says each Metamagic word with an
# incantation, the Recitations commands, and reads both passages; recotest reports what it heard.
param(
    [string]$Exe = (Join-Path $env:LOCALAPPDATA 'vcast-build-e\Release\recotest.exe'),
    [string]$Work = (Join-Path $env:TEMP 'vcast-submodtest'),
    [float]$CommandCertainty = 0.8
)
$ErrorActionPreference = 'Continue'
Add-Type -AssemblyName System.Speech
New-Item -ItemType Directory -Force $Work | Out-Null
$root = Split-Path (Split-Path $PSScriptRoot)
function ReadJson([string]$path) { ((Get-Content $path | Where-Object { $_ -notmatch '^\s*//' }) -join "`n") | ConvertFrom-Json }
$meta = ReadJson "$root\submods\Metamagic\SKSE\Plugins\VoiceCastingMetamagic.json"
$rec = ReadJson "$root\submods\Recitations\SKSE\Plugins\VoiceCastingRecitations.json"
$texts = "$root\submods\Recitations\SKSE\Plugins\VoiceCastingRecitations"

$lines = @('sparks|ka zuka|1', 'sunfire|la duza|1', 'healing|la zidu|1', 'n:Healing|healing|0', 'stop|stop|0')
$commands = @()
foreach ($r in $rec.recitations) {
    if ($r.resumeWords) { $lines += "cmd:recite.resume.$($r.id)|$($r.resumeWords)|0"; $commands += @{ say = $r.resumeWords; want = "cmd:recite.resume.$($r.id)" } }
    if ($r.restartWords) { $lines += "cmd:recite.restart.$($r.id)|$($r.restartWords)|0"; $commands += @{ say = $r.restartWords; want = "cmd:recite.restart.$($r.id)" } }
}
$lines | Set-Content "$Work\phrases.txt" -Encoding ascii
$extra = @()
foreach ($m in $meta.modifiers) { $extra += '--modifier', "$($m.id)=$($m.words)" }
foreach ($r in $rec.recitations) { $extra += '--recitation', "$($r.id)=$texts\$($r.file)" }

$voice = New-Object System.Speech.Synthesis.SpeechSynthesizer
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo 16000, ([System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen), ([System.Speech.AudioFormat.AudioChannel]::Mono)
function Say([string]$text) {
    $voice.SetOutputToWaveFile("$Work\say.wav", $fmt); $voice.Speak($text); $voice.SetOutputToNull()
    & $Exe "$Work\phrases.txt" "$Work\say.wav" 1 @extra 2>"$Work\err.txt" | Where-Object { $_ -like 'HEARD early*' -or $_ -like 'HEARD final*' }
}
function Fields($line) { ("$line" -replace '^HEARD ', '') -split '\|' }

"=== Metamagic: each word before an incantation"
$ok = 0
foreach ($m in $meta.modifiers) {
    $f = Fields (Say "$($m.words) kah zoo kah" | Select-Object -First 1)
    $pass = $f[1] -eq 'sparks' -and $f[6] -eq $m.id
    if ($pass) { $ok++ }
    '{0,-4} "{1} ka zuka" -> spell "{2}" modifiers "{3}"' -f $(if ($pass) { 'ok' } else { 'MISS' }), $m.words, $f[1], $f[6]
}
"$ok of $($meta.modifiers.Count) words heard with the right spell"
$f = Fields (Say 'vasta longa lah doo zah' | Select-Object -First 1)
'two words: "vasta longa la duza" -> spell "{0}" modifiers "{1}"' -f $f[1], $f[6]

"=== Recitations: command words (need $CommandCertainty)"
foreach ($c in $commands + @{ say = 'the heart is fine'; want = '' } + @{ say = 'where is the blacksmith'; want = '' }) {
    $f = Fields (Say $c.say | Where-Object { $_ -like 'HEARD final*' } | Select-Object -Last 1)
    $got = if ($f[1] -like 'cmd:*' -and [float]$f[3] -ge $CommandCertainty) { $f[1] } elseif ($f[1] -like 'cmd:*') { '' } else { "$($f[1])" }
    '{0,-4} "{1}" -> "{2}" (heard as "{3}", {4})' -f $(if ($got -eq $c.want) { 'ok' } else { 'MISS' }), $c.say, $got, $f[1], $f[3]
}

"=== Recitations: each passage read aloud"
foreach ($r in $rec.recitations) {
    $heard = Say (Get-Content "$texts\$($r.file)" -Raw)
    $total = (Select-String -Path "$Work\err.txt" -Pattern '^chunk ').Count
    $got = @{}; $casts = 0; $other = 0
    foreach ($h in $heard) {
        $f = Fields $h
        if ($f[1]) { $casts++; "  heard as something else while reading: $($f[1])" }
        if ($f.Count -gt 7 -and $f[7]) { $p = $f[7] -split ' '; if ($p[0] -eq $r.id) { $p | Select-Object -Skip 1 | ForEach-Object { $got[$_] = $true } } else { $other++ } }
    }
    $mine = (& $Exe "$Work\phrases.txt" "$Work\say.wav" 1 '--recitation' "$($r.id)=$texts\$($r.file)" 2>&1 | Where-Object { "$_" -like 'chunk *' }).Count
    '{0}: {1} of {2} chunks heard, {3} spells or commands set off while reading' -f $r.id, $got.Count, $mine, $casts
}
