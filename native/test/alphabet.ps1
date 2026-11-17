# Compares incantation alphabets end to end: makes a player's worth of random incantations in the
# alphabet (the real table's length mix: 87% three syllables, the rest four to six), has Windows'
# voice say some of them and some everyday sentences, and runs the built-in recogniser (syllable
# grammar + nearest known incantation) over each. Right = cast the spell said; wrong = another spell;
# false = a sentence cast something.
#
#   .\alphabet.ps1 -Roots kltzm -Consonants bdfklmrs -Vowels aeiou [-Known 50] [-Said 40] [-Margin 1]
param(
    [string]$Roots = 'kltzm',
    [string]$Consonants = 'bdfklmrs',
    [string]$Vowels = 'aeiou',
    [int]$Known = 50,
    [int]$Said = 40,
    [double]$Margin = 1.0,
    [int]$Seed = 5,
    [switch]$Listed,
    [switch]$Detail,
    [string]$Exe = (Join-Path $env:LOCALAPPDATA 'vcast-build-e\Release\recotest.exe'),
    [string]$Work = (Join-Path $env:TEMP 'vcast-alphabet')
)
$ErrorActionPreference = 'Continue'
Add-Type -AssemblyName System.Speech
New-Item -ItemType Directory -Force $Work | Out-Null

$rng = New-Object Random $Seed
function Syl([string]$from) { "$($from[$rng.Next($from.Length)])$($Vowels[$rng.Next($Vowels.Length)])" }
$codes = [System.Collections.Generic.List[string]]::new()
while ($codes.Count -lt $Known) {
    $r = $rng.NextDouble()
    $len = if ($r -lt 0.87) { 3 } elseif ($r -lt 0.90) { 4 } elseif ($r -lt 0.94) { 5 } else { 6 }
    $code = (@(Syl $Roots) + @(2..$len | ForEach-Object { Syl $Consonants })) -join ' '
    if (-not $codes.Contains($code)) { $codes.Add($code) }
}
$lines = @($codes | ForEach-Object { "c:$($_ -replace ' ', '')|$($_ -replace ' ', '')|1" }) + @('stop|stop|0', 'stop|cease|0')
$lines | Set-Content "$Work\phrases.txt" -Encoding ascii

$spokenVowel = @{ a = 'ah'; e = 'eh'; i = 'ee'; o = 'oh'; u = 'oo' }
function Say([string]$code) {
    ($code.Split(' ') | ForEach-Object { $(if ($_[0] -eq 'g') { 'gh' } else { "$($_[0])" }) + $spokenVowel["$($_[1])"] }) -join ' '
}
$tests = @($codes | Select-Object -First $Said | ForEach-Object { [pscustomobject]@{ want = "c:$($_ -replace ' ', '')"; say = (Say $_) } })
$tests += 'let me heal you', 'where is the blacksmith', 'I need to rest', 'follow me', 'can you heal me please',
    'look at those flames', 'we should go back to the inn', 'Lydia wait here', 'kill the dragon', 'what is that sound' |
    ForEach-Object { [pscustomobject]@{ want = ''; say = $_ } }

$syn = New-Object System.Speech.Synthesis.SpeechSynthesizer
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo 16000, 'Sixteen', 'Mono'
$args2 = @('--roots', $Roots, '--consonants', $Consonants, '--vowels', $Vowels, '--margin', "$Margin")
if ($Listed) { $args2 += '--listed' }
$right = 0; $wrong = 0; $missed = 0; $falseCasts = 0; $fuzzy = 0
foreach ($t in $tests) {
    $pb = New-Object System.Speech.Synthesis.PromptBuilder
    $pb.AppendText($t.say); $pb.AppendBreak([TimeSpan]::FromMilliseconds(900))
    $syn.SetOutputToWaveFile("$Work\say.wav", $fmt); $syn.Speak($pb); $syn.SetOutputToNull()
    $out = & $Exe "$Work\phrases.txt" "$Work\say.wav" 1 @args2 2>$null | Where-Object { $_ -like 'HEARD *' -and $_ -notlike 'HEARD after*' }
    $hit = $out | Where-Object { $_.Split('|')[1] } | Select-Object -First 1
    $got = if ($hit) { $hit.Split('|')[1] } else { '' }
    $heard = ($out | Select-Object -Last 1); $heard = if ($heard) { $heard.Split('|')[2] } else { '' }
    if (-not $t.want) { if ($got -and $got -ne 'stop') { $falseCasts++; $v = 'FALSE' } else { $v = 'ok' } }
    elseif ($got -eq $t.want) { $right++; $v = 'ok'; if ($heard -replace ' ', '' -ne ($t.want.Substring(2))) { $fuzzy++; $v = 'ok (nearest)' } }
    elseif ($got) { $wrong++; $v = 'WRONG' }
    else { $missed++; $v = 'none' }
    if ($Detail) { '{0,-30} heard {1,-24} -> {2,-14} {3}' -f $t.say, $heard, $got, $v }
}
$name = if ($Listed) { 'listed' } else { "margin $Margin" }
'roots {0} x {1}, others {2} x {1}, {3}: {4}/{5} right ({6} by nearest), {7} wrong, {8} unheard, {9} false of {10} sentences' -f `
    $Roots, $Vowels, $Consonants, $name, $right, $Said, $fuzzy, $wrong, $missed, $falseCasts, ($tests.Count - $Said)
