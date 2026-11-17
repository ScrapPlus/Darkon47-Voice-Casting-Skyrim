# Offline check of shouts (0.10.0) and modifier words said alone: Windows' voice says dragon words,
# their English meanings and a few incantations, and recotest reports what it matched.
#
#   .\shouttest.ps1
param(
    [string]$Exe = (Join-Path $env:LOCALAPPDATA 'vcast-build-e\Release\recotest.exe'),
    [string]$Work = (Join-Path $env:TEMP 'vcast-shouttest')
)
$ErrorActionPreference = 'Continue'
Add-Type -AssemblyName System.Speech
New-Item -ItemType Directory -Force $Work | Out-Null

# the phrase list as listen.cpp builds it: every strength of each shout (kind 3: dragon words),
# English meanings and a power's name (kind 4: wait for the phrase's end), incantations (kind 1)
$lines = @(
    'force1|fus|3', 'force2|fus ro|3', 'force3|fus ro dah|3',
    'sprint1|wuld|3', 'sprint2|wuld nah|3', 'sprint3|wuld nah kest|3',
    'fire1|yol|3', 'fire2|yol toor|3', 'fire3|yol toor shul|3',
    'ethereal1|feim|3', 'ethereal2|feim zii|3', 'ethereal3|feim zii gron|3',
    'forceEn|force balance push|4', 'fireEn|fire inferno sun|4',
    'highborn|highborn|4', 'sparks|ka zuka|1', 'sunfire|la duza|1', 'stop|stop|0'
)
$lines | Set-Content "$Work\phrases.txt" -Encoding ascii
$tests = @(
    @{ say = 'fus ro dah'; key = 'force3' },
    @{ say = 'fus'; key = 'force1' },
    @{ say = 'fus ro'; key = 'force2' },
    @{ say = 'wuld nah kest'; key = 'sprint3' },
    @{ say = 'yol toor shul'; key = 'fire3' },
    @{ say = 'yole'; key = 'fire1' },
    @{ say = 'fame zee gron'; key = 'ethereal3' },
    @{ say = 'force balance push'; key = 'forceEn' },
    @{ say = 'fire inferno sun'; key = 'fireEn' },
    @{ say = 'highborn'; key = 'highborn' },
    @{ say = 'kah zoo kah'; key = 'sparks' },
    @{ say = 'magna'; key = ''; alone = $true },
    @{ say = 'I could use some rest'; key = '' },
    @{ say = 'the road north is long'; key = '' }
)
$voice = New-Object System.Speech.Synthesis.SpeechSynthesizer
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo 16000, ([System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen), ([System.Speech.AudioFormat.AudioChannel]::Mono)
# Windows' voice can't say every romanised word ("yol" alone comes out silent), so a few are
# respelled the way a player says them.
$ok = 0
foreach ($t in $tests) {
    $voice.SetOutputToWaveFile("$Work\say.wav", $fmt); $voice.Speak($t.say); $voice.SetOutputToNull()
    $out = & $Exe "$Work\phrases.txt" "$Work\say.wav" 1 --modifier power=magna --alone 2>$null | Where-Object { $_ -like 'HEARD early*' -or $_ -like 'HEARD final*' } | Select-Object -First 1
    $f = ("$out" -replace '^HEARD ', '') -split '\|'
    $got = if ($f.Count -gt 1) { $f[1] } else { '' }
    $alone = "$out" -like '*|alone'
    $pass = ($got -eq $t.key) -and (-not $t.alone -or $alone)
    if ($pass) { $ok++ }
    '{0,-4} said "{1}" -> "{2}"{3} (want "{4}")  heard "{5}" {6}' -f $(if ($pass) { 'ok' } else { 'MISS' }), $t.say, $got, $(if ($alone) { ' alone' } else { '' }), $t.key, $(if ($f.Count -gt 2) { $f[2] } else { '' }), $(if ($f.Count -gt 3) { $f[3] } else { '' })
}
"$ok of $($tests.Count) as wanted"
