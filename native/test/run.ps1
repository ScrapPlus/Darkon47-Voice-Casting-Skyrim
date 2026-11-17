# Offline check of the built-in recogniser: takes a known-spell-sized sample of the real incantation
# table, has Windows' voice say some of them (and some everyday sentences that must not cast), and
# runs recotest.exe over each recording.
#
# Latency is measured in the audio itself: from the last loud sample of the speech to where the
# engine was in the audio when it reported the spell. That is the recogniser's share of the delay;
# in game add up to one frame for the cast (it runs on the main thread).
#
#   .\run.ps1 [-Fire 0|1|2] [-Table <incantations json>] [-Vocabulary 250] [-Said 40]
param(
    [int]$Fire = 1,
    [string]$Table = '',
    [int]$Vocabulary = 250,
    [int]$Said = 40,
    [switch]$Listed,
    [string]$Exe = (Join-Path $env:LOCALAPPDATA 'vcast-build-e\Release\recotest.exe'),
    [string]$Work = (Join-Path $env:TEMP 'vcast-recotest')
)
$ErrorActionPreference = 'Continue'  # recotest logs to stderr
Add-Type -AssemblyName System.Speech
if (-not $Table) {
    $Table = Get-ChildItem 'C:\Games\Skyrim\overwrite\SKSE\Plugins\StorageUtilData\VoiceCasting\incantations_*t*.json' |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1 -ExpandProperty FullName
}
New-Item -ItemType Directory -Force $Work | Out-Null
# the spells' incantations ("k|plugin|0xid": "ZI sufi"), as one word each ("zisufi"); the "c|" index
# holds only their naming syllables, without the school root
$codes = (Get-Content $Table -Raw | ConvertFrom-Json).string.PSObject.Properties |
    Where-Object Name -like 'k|*' | ForEach-Object { ($_.Value -replace ' ', '').ToLower() } | Sort-Object -Unique
$rng = New-Object Random 7
$vocab = $codes | Sort-Object { $rng.Next() } | Select-Object -First $Vocabulary
$names = 'Flames', 'Fire Bolt', 'Healing', 'Sun Fire', 'Fast Healing', 'Lightning Bolt', 'Ice Spike', 'Oakflesh'
$lines = @($vocab | ForEach-Object { "c:$_|$_|1" }) + @($names | ForEach-Object { "n:$_|$_|0" }) + @("stop|stop|0", "stop|cease|0")
$lines | Set-Content "$Work\phrases.txt" -Encoding ascii

$spoken = @{ a = 'ah'; e = 'eh'; i = 'ee'; o = 'oh'; u = 'oo' }
function Respell([string]$code) {
    ($code -split '(?<=[aeiou])' | Where-Object { $_ } | ForEach-Object { $_.Substring(0, $_.Length - 1) + $spoken["$($_[-1])"] }) -join ' '
}
# ms of the last sample louder than about -30 dB in a 16 kHz 16-bit mono WAV
function SpeechEnd([string]$wav) {
    $b = [IO.File]::ReadAllBytes($wav)
    $i = 12
    while ($i -lt $b.Length - 8) {
        $id = [Text.Encoding]::ASCII.GetString($b, $i, 4); $len = [BitConverter]::ToInt32($b, $i + 4)
        if ($id -eq 'data') { break }
        $i += 8 + $len
    }
    $start = $i + 8; $last = 0
    for ($p = $start; $p -lt $b.Length - 1; $p += 2) {
        if ([Math]::Abs([BitConverter]::ToInt16($b, $p)) -gt 1000) { $last = $p }
    }
    ($last - $start) / 32.0
}
$tests = @($vocab | Select-Object -First $Said | ForEach-Object { [pscustomobject]@{ want = "c:$_"; say = (Respell $_) } })
$tests += $names | Select-Object -First 4 | ForEach-Object { [pscustomobject]@{ want = "n:$_"; say = $_ } }
$tests += 'let me heal you', 'where is the blacksmith', 'I need to rest', 'stop', 'follow me', 'can you heal me please',
    'look at those flames', 'we should go back to the inn', 'Lydia wait here', 'kill the dragon',
    'I am sworn to carry your burdens', 'what is that sound', 'ha ha very funny', 'cease' |
    ForEach-Object { [pscustomobject]@{ want = $(if ($_ -in 'stop', 'cease') { 'stop' } else { '' }); say = $_ } }

$syn = New-Object System.Speech.Synthesis.SpeechSynthesizer
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo 16000, 'Sixteen', 'Mono'
$right = 0; $wrong = 0; $missed = 0; $lat = @()
foreach ($t in $tests) {
    $pb = New-Object System.Speech.Synthesis.PromptBuilder
    $pb.AppendText($t.say); $pb.AppendBreak([TimeSpan]::FromMilliseconds(1200))
    $syn.SetOutputToWaveFile("$Work\say.wav", $fmt); $syn.Speak($pb); $syn.SetOutputToNull()
    $end = SpeechEnd "$Work\say.wav"
    $extra = @(); if ($Listed) { $extra += '--listed' }
    $out = & $Exe "$Work\phrases.txt" "$Work\say.wav" $Fire @extra 2>$null | Where-Object { $_ -like 'HEARD *' }
    # what would have cast: the first early report, else the final one (if it had a key)
    $first = $out | Where-Object { $_ -notlike 'HEARD after*' } | Select-Object -First 1
    $got = ''; $conf = 0.0; $kind = ''; $ms = $null
    if ($first) {
        $f = $first.Substring(6).Split('|')
        $kind = $f[0]; $got = $f[1]; $conf = [double]$f[3]; $ms = [double]$f[4] - $end
    }
    $after = $out | Where-Object { $_ -like 'HEARD after*' } | Select-Object -First 1
    $note = if ($after -and $after.Split('|')[1] -ne $got) { " (final said $($after.Split('|')[1]))" } else { '' }
    $verdict = if ($got -eq $t.want) { 'ok' } elseif (-not $got) { 'none' } else { 'WRONG' }
    if (-not $t.want -and $got) { $verdict = 'FALSE' }
    switch -Wildcard ($verdict) { 'ok' { $right++ } 'none' { $missed++ } default { $wrong++ } }
    if ($got -and $verdict -eq 'ok') { $lat += $ms }
    $msText = if ($null -ne $ms -and $got) { '{0,6:N0} ms' -f $ms } else { '' }
    '{0,-28} -> {1,-22} {2,-5} {3,5:N2} {4,9}  {5}{6}' -f $t.say, $got, $kind, $conf, $msText, $verdict, $note
}
"fire mode $Fire$(if ($Listed) { " (listed)" } else { " (syllables)" }); vocabulary $($lines.Count) phrases; $right right, $wrong wrong, $missed unheard of $($tests.Count)"
if ($lat.Count) {
    $s = $lat | Sort-Object
    "after end of speech: median $([Math]::Round($s[[int]($s.Count / 2)])) ms, best $([Math]::Round($s[0])) ms, worst $([Math]::Round($s[-1])) ms"
}
