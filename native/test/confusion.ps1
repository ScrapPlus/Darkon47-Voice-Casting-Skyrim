# Which incantation syllables the built-in recogniser confuses: Windows' voice says random syllable
# triples from a wide inventory, the recogniser hears them as free syllables (no phrase list), and
# each syllable is tallied against what came back. Picks the alphabet (VC_Incant) and the fuzzy
# matcher's costs (recog.cpp, Index::closest). The voice is synthetic: a real player differs.
#
#   .\confusion.ps1 [-Count 240] [-Consonants bdfghklmnprstvwyz] [-Vowels aeiou]
param(
    [int]$Count = 240,
    [string]$Consonants = 'bdfghklmnprstvwyz',
    [string]$Vowels = 'aeiou',
    [int]$Seed = 11,
    [string]$Exe = (Join-Path $env:LOCALAPPDATA 'vcast-build-e\Release\recotest.exe'),
    [string]$Work = (Join-Path $env:TEMP 'vcast-confusion')
)
$ErrorActionPreference = 'Continue'
Add-Type -AssemblyName System.Speech
New-Item -ItemType Directory -Force $Work | Out-Null
"stop|stop|0", "stop|cease|0" | Set-Content "$Work\phrases.txt" -Encoding ascii

# how Windows' voice should say each syllable (vowels as in father, bed, machine, go, rule)
$spokenVowel = @{ a = 'ah'; e = 'eh'; i = 'ee'; o = 'oh'; u = 'oo' }
function Say([string]$syl) {
    $c = $syl[0]; $v = "$($syl[1])"
    if ($c -eq 'g') { return 'gh' + $spokenVowel[$v] }  # "gee" would be a j
    "$c" + $spokenVowel[$v]
}

$rng = New-Object Random $Seed
$syn = New-Object System.Speech.Synthesis.SpeechSynthesizer
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo 16000, 'Sixteen', 'Mono'
$cons = @{}; $vows = @{}; $syls = @{}; $whole = 0; $split = 0
foreach ($n in 1..$Count) {
    $said = 1..3 | ForEach-Object { "$($Consonants[$rng.Next($Consonants.Length)])$($Vowels[$rng.Next($Vowels.Length)])" }
    $pb = New-Object System.Speech.Synthesis.PromptBuilder
    $pb.AppendText(($said | ForEach-Object { Say $_ }) -join ' '); $pb.AppendBreak([TimeSpan]::FromMilliseconds(900))
    $syn.SetOutputToWaveFile("$Work\say.wav", $fmt); $syn.Speak($pb); $syn.SetOutputToNull()
    $final = & $Exe "$Work\phrases.txt" "$Work\say.wav" 0 --roots $Consonants --consonants $Consonants --vowels $Vowels 2>$null |
        Where-Object { $_ -like 'HEARD final*' } | Select-Object -First 1
    $heard = if ($final) { @($final.Split('|')[2].Split(' ') | Where-Object { $_ }) } else { @() }
    if ($heard.Count -ne 3) { $split++; continue }
    if (($heard -join '') -eq ($said -join '')) { $whole++ }
    for ($i = 0; $i -lt 3; $i++) {
        $s = $said[$i]; $h = $heard[$i]
        if ($h.Length -ne 2) { continue }
        $cons["$($s[0])>$($h[0])"]++; $vows["$($s[1])>$($h[1])"]++; $syls["$s>$h"]++
    }
}

function Report($table, [string]$what) {
    "`n$what (said: right %, then what it became)"
    $table.Keys | ForEach-Object { $_.Split('>')[0] } | Sort-Object -Unique | ForEach-Object {
        $x = $_
        $rows = $table.Keys | Where-Object { $_.Split('>')[0] -eq $x }
        $total = ($rows | ForEach-Object { $table[$_] } | Measure-Object -Sum).Sum
        $right = [int]$table["$x>$x"]
        $wrong = $rows | Where-Object { $_ -ne "$x>$x" } | Sort-Object { -$table[$_] } | Select-Object -First 3 |
            ForEach-Object { "$($_.Split('>')[1]) $($table[$_])" }
        '{0,-3} {1,4:P0} of {2,3}   {3}' -f $x, ($right / [Math]::Max(1, $total)), $total, ($wrong -join ', ')
    }
}
"$Count phrases: $whole heard exactly, $split heard as a different number of syllables"
Report $cons 'Consonants'
Report $vows 'Vowels'
