# Offline check of recitations (the API, 0.9.1): Windows' voice reads a passage aloud, and
# recotest reports which of its chunks were heard. Then incantations (with and without modifier
# words) are said with the passage registered, to check casting still works beside it.
#
#   .\recitetest.ps1 [-Listed]
param(
    [switch]$Listed,
    [string]$Exe = (Join-Path $env:LOCALAPPDATA 'vcast-build-e\Release\recotest.exe'),
    [string]$Work = (Join-Path $env:TEMP 'vcast-recitetest')
)
$ErrorActionPreference = 'Continue'
Add-Type -AssemblyName System.Speech
New-Item -ItemType Directory -Force $Work | Out-Null

# the opening of The Tell-Tale Heart (Edgar Allan Poe, 1843; public domain)
$passage = @'
True! nervous, very, very dreadfully nervous I had been and am; but why will you say that I am mad?
The disease had sharpened my senses, not destroyed, not dulled them. Above all was the sense of
hearing acute. I heard all things in the heaven and in the earth. I heard many things in hell.
How, then, am I mad? Hearken! and observe how healthily, how calmly I can tell you the whole story.
It is impossible to say how first the idea entered my brain; but once conceived, it haunted me
day and night. Object there was none. Passion there was none. I loved the old man. He had never
wronged me. He had never given me insult. For his gold I had no desire.
'@
$passage | Set-Content "$Work\heart.txt" -Encoding ascii

$spells = [ordered]@{ 'sparks' = 'ka zuka'; 'sunfire' = 'la duza'; 'healing' = 'la zidu'; 'flare' = 'ka zafi' }
$lines = @($spells.GetEnumerator() | ForEach-Object { "$($_.Key)|$($_.Value)|1" }) + @('n:Healing|healing|0', 'stop|stop|0')
$lines | Set-Content "$Work\phrases.txt" -Encoding ascii
$extra = @('--recitation', "heart=$Work\heart.txt", '--modifier', 'power=magna', '--modifier', 'long=longa')
if ($Listed) { $extra += '--listed' }

$voice = New-Object System.Speech.Synthesis.SpeechSynthesizer
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo 16000, ([System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen), ([System.Speech.AudioFormat.AudioChannel]::Mono)
function Say([string]$text) {
    $voice.SetOutputToWaveFile("$Work\say.wav", $fmt); $voice.Speak($text); $voice.SetOutputToNull()
    & $Exe "$Work\phrases.txt" "$Work\say.wav" 1 @extra 2>"$Work\err.txt" | Where-Object { $_ -like 'HEARD early*' -or $_ -like 'HEARD final*' }
}

# 1. the passage read aloud
$total = (Get-Content "$Work\err.txt" -ErrorAction SilentlyContinue | Out-Null)
$heard = Say $passage
$total = (Select-String -Path "$Work\err.txt" -Pattern '^chunk ' ).Count
$got = @{}
$casts = 0
foreach ($h in $heard) {
    $f = ($h -replace '^HEARD ', '') -split '\|'
    if ($f[1]) { $casts++; "  CAST during reading: $($f[1]) (heard `"$($f[2])`")" }
    if ($f.Count -gt 7 -and $f[7]) { ($f[7] -split ' ' | Select-Object -Skip 1) | ForEach-Object { $got[$_] = $true } }
}
"passage: $($got.Count) of $total chunks heard ({0:P0}), {1} spells cast while reading" -f ($got.Count / [Math]::Max($total, 1)), $casts
"  first chunks: " + ((Select-String -Path "$Work\err.txt" -Pattern '^chunk [0-3]:' | ForEach-Object { $_.Line }) -join ' / ')

# 2. casting beside it
$tests = @(
    @{ say = 'kah zoo kah'; spell = 'sparks'; mods = '' },
    @{ say = 'magna kah zoo kah'; spell = 'sparks'; mods = 'power' },
    @{ say = 'lah doo zah longa'; spell = 'sunfire'; mods = 'long' },
    @{ say = 'lah zee doo'; spell = 'healing'; mods = '' },
    @{ say = 'healing'; spell = 'n:Healing'; mods = '' },
    @{ say = 'kah zah fee'; spell = 'flare'; mods = '' }
)
$ok = 0
foreach ($t in $tests) {
    $f = ("$(Say $t.say | Select-Object -First 1)" -replace '^HEARD ', '') -split '\|'
    $spell = if ($f.Count -gt 1) { $f[1] } else { '' }; $mods = if ($f.Count -gt 6) { $f[6] } else { '' }
    $pass = $spell -eq $t.spell -and $mods -eq $t.mods
    if ($pass) { $ok++ }
    '{0,-4} said "{1}" -> "{2}" mods "{3}"' -f $(if ($pass) { 'ok' } else { 'MISS' }), $t.say, $spell, $mods
}
"casting beside the recitation: $ok of $($tests.Count)"
