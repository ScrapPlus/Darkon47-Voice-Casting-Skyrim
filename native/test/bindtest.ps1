# Bind mode end to end: captures each phrase the way bind mode does (words or chant), binds what was
# heard next to a player's worth of incantations, then says the phrase again a little faster and
# slower and checks it comes back as the bound spell. Everyday sentences must cast nothing.
#
#   .\bindtest.ps1 [-Known 50]
param(
    [int]$Known = 50,
    [string]$Exe = (Join-Path $env:LOCALAPPDATA 'vcast-build-e\Release\recotest.exe'),
    [string]$Work = (Join-Path $env:TEMP 'vcast-bind')
)
$ErrorActionPreference = 'Continue'
Add-Type -AssemblyName System.Speech
New-Item -ItemType Directory -Force $Work | Out-Null
$syn = New-Object System.Speech.Synthesis.SpeechSynthesizer
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo 16000, 'Sixteen', 'Mono'
function Record([string]$text, [int]$rate) {
    $syn.Rate = $rate
    $pb = New-Object System.Speech.Synthesis.PromptBuilder
    $pb.AppendText($text); $pb.AppendBreak([TimeSpan]::FromMilliseconds(1000))
    $syn.SetOutputToWaveFile("$Work\say.wav", $fmt); $syn.Speak($pb); $syn.SetOutputToNull()
}

# a player's incantations in the 0.7.0 alphabet
$rng = New-Object Random 3
function Syl([string]$from) { "$($from[$rng.Next($from.Length)])$('aiu'[$rng.Next(3)])" }
$codes = 1..$Known | ForEach-Object { (@(Syl 'klzdr') + @(1..2 | ForEach-Object { Syl 'bdfklrsz' })) -join '' } | Sort-Object -Unique

$binds = @(
    @{ say = "by winter's teeth"; mode = 'words' }, @{ say = 'burn them all'; mode = 'words' },
    @{ say = 'storm of the north'; mode = 'words' }, @{ say = 'mend my wounds'; mode = 'words' },
    @{ say = 'zoo rah kee bah'; mode = 'chant' }, @{ say = 'vah loh neh'; mode = 'chant' },
    @{ say = 'oh mah nee pah dah'; mode = 'chant' }, @{ say = 'gah roo toh'; mode = 'chant' }
)
"stop|stop|0" | Set-Content "$Work\empty.txt" -Encoding ascii
$lines = @($codes | ForEach-Object { "c:$_|$_|1" }) + @('stop|stop|0')
$n = 0
foreach ($b in $binds) {
    Record $b.say 0
    $got = & $Exe "$Work\empty.txt" "$Work\say.wav" 1 --capture $b.mode 2>$null | Where-Object { $_ -like 'HEARD *' } | Select-Object -First 1
    $b.heard = if ($got) { $got.Split('|')[2] } else { '' }
    $b.key = "b:$n"; $n++
    if ($b.heard) { $lines += "$($b.key)|$($b.heard)|$(if ($b.mode -eq 'chant') { 2 } else { 0 })" }
}
$lines | Set-Content "$Work\phrases.txt" -Encoding ascii

$right = 0; $tries = 0; $wrong = 0
foreach ($b in $binds) {
    foreach ($rate in -2, 2) {
        Record $b.say $rate; $tries++
        $out = & $Exe "$Work\phrases.txt" "$Work\say.wav" 1 2>$null | Where-Object { $_ -like 'HEARD *' -and $_ -notlike 'HEARD after*' }
        $hit = $out | Where-Object { $_.Split('|')[1] } | Select-Object -First 1
        $got = if ($hit) { $hit.Split('|')[1] } else { '' }
        $heard = if ($out) { ($out | Select-Object -Last 1).Split('|')[2] } else { '' }
        $v = if ($got -eq $b.key) { $right++; 'ok' } elseif ($got) { $wrong++; "WRONG ($got)" } else { 'none' }
        '{0,-20} {1,-6} bound as {2,-22} rate {3,2}: heard {4,-22} {5}' -f $b.say, $b.mode, "`"$($b.heard)`"", $rate, $heard, $v
    }
}
$falseCasts = 0
foreach ($s in 'let me heal you', 'where is the blacksmith', 'burn the letter', 'the north road', 'what a storm', 'wait here') {
    Record $s 0
    $hit = & $Exe "$Work\phrases.txt" "$Work\say.wav" 1 2>$null | Where-Object { $_ -like 'HEARD *' -and $_.Split('|')[1] -and $_.Split('|')[1] -ne 'stop' } | Select-Object -First 1
    if ($hit) { $falseCasts++; "FALSE: '$s' -> $($hit.Split('|')[1]) ($($hit.Split('|')[2]))" }
}
"bound phrases said again: $right/$tries right, $wrong wrong; everyday sentences that cast: $([int]$falseCasts) of 6"
