# Builds the Voice Rack preset library through the local control API (Voice Rack must be running).
#   pwsh -File .\presets\make-presets.ps1
# Each preset overwrites the file of the same name in %APPDATA%\VoiceRack\presets.
#
# Calibration (measured 2026-10-12 on a 30 s recording of Nic's voice through the Duet; speech ~-42 dB RMS, peaks -20):
#   InputTrim   = compressor input gain. If you turn the Duet's input gain up by X dB, lower this by X.
#   ThrShift    = added to every compressor threshold below; MakeupShift = added to every compressor output gain.
#   GateThr     = gate threshold for pro presets, just above the room's low rumble (noise peaks -38..-44 dB at the gate).
#   DeEssThr    = threshold of the de-esser's dynamic 7 kHz band (pro presets); -6 trims ~1.5 dB of sibilance on average, peaks more.
#   LevelTarget = Leveler target: your typical speech level as the Leveler measures it (mean dB of 10 ms blocks above Freeze).
#                 The app's Tune button measures it (and the gate threshold) and re-applies both after every preset load.
# 2026-10-13: Radio softened by ear (gate -37 / range 18, compressor 3:1 with 6 dB less trim); Denoise (RNNoise) and the
#   built-in Leveler added in front of the chain in every preset.
# Voice (same recording): heavy 80-500 Hz, dull 2-5 kHz presence, tame sibilance, room rumble below 80 Hz.
# Recalibrated 2026-10-12 (second take): SM7B bass roll-off + presence switches ON, mic ~12 in away. The roll-off removes
#   the rumble (pauses now ~-58 dB peak, soft speech from ~-49), so HPs drop to a gentle 70 Hz / 12 dB/oct and the
#   presence bells are 1.5 dB lower. "Quiet Talk" covers soft speech (e.g. holding a sleeping baby): +6 dB more trim.
param([string]$Load = 'Radio',
      [double]$InputTrim = 12, [double]$ThrShift = -6, [double]$MakeupShift = 9, [double]$GateThr = -51,
      [double]$DeEssThr = -6, [double]$LevelTarget = -46)
$ErrorActionPreference = 'Stop'
$api = 'http://127.0.0.1:47321'
$hdr = @{ 'X-VoiceRack' = '1' }

function Call([string]$path) {
    try { Invoke-RestMethod -Headers $hdr -Uri "$api/$path" }
    catch { throw "API $path failed: $($_.ErrorDetails.Message ?? $_.Exception.Message)" }
}
function Set-Param($slot, $param, [string]$value) {
    $q = "set?slot=$([uri]::EscapeDataString($slot))&param=$([uri]::EscapeDataString($param))&$value"
    (Call $q).text
}

# TDR Nova: 4 bands (type Low S / Bell / High S), HP + LP filters. Typed values work except the type names.
$bandType = @{ 'Low S' = 'norm=0'; 'Bell' = 'norm=0.5'; 'High S' = 'norm=1' }
$slope    = @{ 6 = 'norm=0'; 12 = 'norm=0.333333'; 24 = 'norm=0.666667'; 72 = 'norm=1' }
function Reset-Nova($slot) {
    Set-Param $slot 'EQ Auto Gain' 'value=Off' | Out-Null   # would undo our level changes
    foreach ($n in 1..4) {
        Set-Param $slot "Band $n Active" 'value=Off' | Out-Null
        Set-Param $slot "Band $n Gain" 'value=0' | Out-Null
        Set-Param $slot "Band $n Dyn" 'value=Off' | Out-Null
    }
    foreach ($f in 'HP', 'LP') { Set-Param $slot "$f Active" 'value=Off' | Out-Null }
}
function Set-Band($slot, $n, $b) {
    Set-Param $slot "Band $n Type" $bandType[$b.Type] | Out-Null
    Set-Param $slot "Band $n Frequency" "value=$($b.Hz)" | Out-Null
    Set-Param $slot "Band $n Gain" "value=$($b.dB ?? 0)" | Out-Null
    Set-Param $slot "Band $n Q" "value=$($b.Q ?? 0.7)" | Out-Null
    Set-Param $slot "Band $n Active" 'value=On' | Out-Null
}
function Set-Eq($eq) {
    Reset-Nova eq
    foreach ($f in 'HP', 'LP') {
        if ($eq[$f]) {
            Set-Param eq "$f Frequency" "value=$($eq[$f])" | Out-Null
            Set-Param eq "$f Type" $slope[[int]($eq["${f}Slope"] ?? 24)] | Out-Null
            Set-Param eq "$f Active" 'value=On' | Out-Null
        }
    }
    $n = 0
    foreach ($b in $eq.Bands) { Set-Band eq (++$n) $b }
}
function Set-DeEsser {
    # One dynamic bell at 7 kHz (covers 6-8 kHz): only cuts when sibilance crosses the threshold.
    Reset-Nova 'de-esser'
    Set-Band 'de-esser' 4 @{ Type = 'Bell'; Hz = 7000; dB = 0; Q = 2 }   # narrow: leaves 3-5 kHz presence alone
    Set-Param 'de-esser' 'Band 4 Threshold' "value=$DeEssThr" | Out-Null
    Set-Param 'de-esser' 'Band 4 Ratio' 'value=4' | Out-Null
    Set-Param 'de-esser' 'Band 4 Attack' 'value=1' | Out-Null
    Set-Param 'de-esser' 'Band 4 Release' 'value=60' | Out-Null
    Set-Param 'de-esser' 'Band 4 Dyn' 'value=On' | Out-Null
}

# --- Presets --------------------------------------------------------------------
# Comp.Thr / Comp.Out are design values; the calibration params at the top shift them for your voice.
# Bus: Solid Bus Comp; its Threshold/Makeup don't read back, so only ratio/attack/release/dry are set (normalized).
# Fx = creative slots (kHs Essentials): @{ <slot> = @{ <param> = <value text> } }. Listed slots switch on, the rest off.
# Set every param that matters: unlisted ones keep whatever the previous preset left. Times are in ms (reverb Decay too).
$radio = @{
  Gate = @{ Thr = -37; Rel = 250; Range = 'value=18'; Hold = 120 }   # softened by ear 2026-10-13; Tune overrides Thr
  Eq   = @{ HP = 70; HPSlope = 12; Bands = @( @{Type='Low S'; Hz=120; dB=2}, @{Type='Bell'; Hz=320; dB=-3; Q=1},
                                @{Type='Bell'; Hz=3200; dB=1.5; Q=0.7}, @{Type='High S'; Hz=8000; dB=2.5} ) }
  Comp = @{ Ratio = 3; Thr = -24; Att = 10; Rel = 80; Knee = 'Soft'; Out = 3; Trim = -6 }   # was 5:1, +12 trim: too squashed
  Lim  = @{ Thr = -1; In = 2; Rel = 50 }
}
function FxPreset($fx, $limIn = 2) { $p = $radio.Clone(); $p.Fx = $fx; $p.Lim = @{ Thr = -1; In = $limIn; Rel = 50 }; $p }   # limIn makes up wet-mix level loss
$presets = [ordered]@{
  # ---- Pro ----
  'Radio' = $radio   # your spec, tuned to your voice: a little less low shelf, presence added
  'Broadcast' = @{   # FM voice: denser, brighter, louder
    Gate = @{ Thr = $GateThr; Rel = 120; Range = 'value=25' }
    Eq   = @{ HP = 70; HPSlope = 12; Bands = @( @{Type='Low S'; Hz=100; dB=3}, @{Type='Bell'; Hz=300; dB=-4; Q=1.2},
                                  @{Type='Bell'; Hz=3500; dB=2.5; Q=0.8}, @{Type='High S'; Hz=10000; dB=3} ) }
    Comp = @{ Ratio = 6; Thr = -28; Att = 5; Rel = 60; Knee = 'Soft'; Out = 7 }
    Lim  = @{ Thr = -1; In = 4; Rel = 40 }
  }
  'Natural' = @{   # light touch: sounds like you, just cleaner
    Gate = @{ Thr = $GateThr; Rel = 200; Range = 'value=12' }
    Eq   = @{ HP = 70; HPSlope = 12; Bands = @( @{Type='Bell'; Hz=300; dB=-2; Q=1}, @{Type='Bell'; Hz=3000; dB=0.5; Q=0.7},
                                  @{Type='High S'; Hz=10000; dB=1.5} ) }
    Comp = @{ Ratio = 2.5; Thr = -20; Att = 15; Rel = 120; Knee = 'Soft'; Out = 2; Rms = 10 }
    Lim  = @{ Thr = -1; In = 0; Rel = 80 }
  }
  'Podcast Warm' = @{   # rounded lows, smooth top
    Gate = @{ Thr = $GateThr; Rel = 180; Range = 'value=18' }
    Eq   = @{ HP = 70; HPSlope = 12; Bands = @( @{Type='Low S'; Hz=150; dB=2.5}, @{Type='Bell'; Hz=400; dB=-2.5; Q=1.2},
                                  @{Type='Bell'; Hz=2500; dB=1; Q=0.7}, @{Type='High S'; Hz=12000; dB=1.5} ) }
    Comp = @{ Ratio = 4; Thr = -24; Att = 15; Rel = 100; Knee = 'Soft'; Out = 5 }
    Lim  = @{ Thr = -1; In = 2; Rel = 60 }
  }
  'Clarity' = @{   # cuts through laptop speakers and noisy rooms
    Gate = @{ Thr = $GateThr; Rel = 120; Range = 'value=25' }
    Eq   = @{ HP = 70; HPSlope = 12; Bands = @( @{Type='Bell'; Hz=250; dB=-4; Q=1}, @{Type='Bell'; Hz=3000; dB=3.5; Q=0.8},
                                   @{Type='High S'; Hz=7000; dB=3} ) }
    Comp = @{ Ratio = 4; Thr = -26; Att = 8; Rel = 70; Knee = 'Soft'; Out = 6 }
    Lim  = @{ Thr = -1; In = 3; Rel = 40 }
  }
  'Quiet Talk' = @{   # soft speech from ~12 in (baby on your lap): more trim, firmer levelling, more presence
    Gate = @{ Thr = -50; Rel = 200; Range = 'value=30' }   # the extra trim lifts the room too, so close firmly
    Eq   = @{ HP = 70; HPSlope = 12; Bands = @( @{Type='Low S'; Hz=120; dB=2}, @{Type='Bell'; Hz=300; dB=-1.5; Q=1},
                                                @{Type='Bell'; Hz=3500; dB=4; Q=0.7}, @{Type='High S'; Hz=9000; dB=4} ) }
    Comp = @{ Ratio = 4; Thr = -24; Att = 10; Rel = 100; Knee = 'Soft'; Out = 5; Trim = 6 }
    Lim  = @{ Thr = -1; In = 2; Rel = 60 }
  }
  'Late Night' = @{   # close, deep, intimate
    Gate = @{ Thr = $GateThr; Rel = 250; Range = 'value=15' }
    Eq   = @{ HP = 70; HPSlope = 12; Bands = @( @{Type='Low S'; Hz=100; dB=4}, @{Type='Bell'; Hz=500; dB=-2; Q=1},
                                  @{Type='Bell'; Hz=3000; dB=1; Q=0.7}, @{Type='High S'; Hz=9000; dB=-1} ) }
    Comp = @{ Ratio = 3; Thr = -24; Att = 20; Rel = 150; Knee = 'Soft'; Out = 4 }
    Lim  = @{ Thr = -1; In = 1; Rel = 80 }
  }
  # ---- Fun ----
  'FX - Telephone' = @{
    Fun = $true
    Gate = @{ Thr = -45; Rel = 100; Range = 'norm=1' }
    Eq   = @{ HP = 350; HPSlope = 72; LP = 3400; LPSlope = 72; Bands = @( @{Type='Bell'; Hz=1500; dB=6; Q=1} ) }
    Comp = @{ Ratio = 8; Thr = -30; Att = 2; Rel = 50; Knee = 'Hard'; Out = 8 }
    Lim  = @{ Thr = -1; In = 4; Rel = 30 }
  }
  'FX - Walkie-Talkie' = @{
    Fun = $true
    Gate = @{ Thr = -40; Rel = 60; Range = 'norm=1' }
    Eq   = @{ HP = 600; HPSlope = 72; LP = 2800; LPSlope = 72; Bands = @( @{Type='Bell'; Hz=1800; dB=10; Q=2} ) }
    Comp = @{ Ratio = 20; Thr = -35; Att = 0.1; Rel = 30; Knee = 'Hard'; Out = 10 }
    Bus  = @{ Ratio = 'norm=1'; Attack = 'norm=0'; Release = 'norm=0'; Dry = 'norm=0' }
    Lim  = @{ Thr = -1; In = 10; Rel = 20 }
  }
  'FX - Megaphone' = @{
    Fun = $true
    Gate = @{ Thr = -40; Rel = 80; Range = 'norm=1' }
    Eq   = @{ HP = 700; HPSlope = 72; LP = 4000; LPSlope = 72; Bands = @( @{Type='Bell'; Hz=2200; dB=12; Q=1.5} ) }
    Comp = @{ Ratio = 20; Thr = -35; Att = 1; Rel = 40; Knee = 'Hard'; Out = 10 }
    Lim  = @{ Thr = -1; In = 12; Rel = 20 }
  }
  'FX - AM Radio 1940' = @{
    Fun = $true
    Gate = @{ Thr = -45; Rel = 120; Range = 'norm=1' }
    Eq   = @{ HP = 250; HPSlope = 24; LP = 4500; LPSlope = 24; Bands = @( @{Type='Bell'; Hz=1200; dB=5; Q=0.8} ) }
    Comp = @{ Ratio = 10; Thr = -30; Att = 3; Rel = 80; Knee = 'Hard'; Out = 8 }
    Bus  = @{ Ratio = 'norm=0.8'; Attack = 'norm=0.4'; Release = 'norm=0.2'; Dry = 'norm=0' }
    Lim  = @{ Thr = -1; In = 6; Rel = 30 }
  }
  'FX - Movie Trailer' = @{   # "In a world..."
    Fun = $true
    Gate = @{ Thr = -45; Rel = 200; Range = 'norm=1' }
    Eq   = @{ HP = 40; Bands = @( @{Type='Low S'; Hz=90; dB=8}, @{Type='Bell'; Hz=250; dB=2; Q=1},
                                  @{Type='Bell'; Hz=3000; dB=-2; Q=1}, @{Type='High S'; Hz=9000; dB=-3} ) }
    Comp = @{ Ratio = 8; Thr = -30; Att = 10; Rel = 120; Knee = 'Soft'; Out = 8 }
    Bus  = @{ Ratio = 'norm=0.6'; Attack = 'norm=0.8'; Release = 'norm=0.4'; Dry = 'norm=0.5' }
    Lim  = @{ Thr = -1; In = 5; Rel = 60 }
  }
  'FX - Next Room' = @{   # muffled through a wall
    Fun = $true
    Gate = @{ Thr = -45; Rel = 200; Range = 'norm=1' }
    Eq   = @{ LP = 600; LPSlope = 72; Bands = @( @{Type='Low S'; Hz=150; dB=4} ) }
    Comp = @{ Ratio = 3; Thr = -24; Att = 20; Rel = 150; Knee = 'Soft'; Out = 3 }
    Lim  = @{ Thr = -1; In = 0; Rel = 80 }
  }
  # ---- Fun: time and modulation FX on top of the Radio chain ----
  'FX - Stadium Announcer' = FxPreset @{
    delay  = @{ 'Delay Time (seconds)' = 120; Feedback = 20; Mix = 18; Tone = 20; Duck = 0 }
    reverb = @{ Size = 150; Decay = 2500; Dampen = 30; Mix = 22; Early = 40 } }
  'FX - Cathedral' = FxPreset @{
    reverb = @{ Size = 200; Decay = 7000; Dampen = 12; Mix = 40; Early = 20 } }
  'FX - Echo Canyon' = FxPreset @{
    delay  = @{ 'Delay Time (seconds)' = 450; Feedback = 45; Mix = 35; Tone = -20; Duck = 30 }
    reverb = @{ Size = 150; Decay = 2000; Dampen = 24; Mix = 15; Early = 25 } } 4
  'FX - Space Station' = FxPreset @{
    phaser = @{ Order = 6; Cutoff = 800; Depth = 80; Rate = 0.25; Spread = 60; Mix = 60 }
    delay  = @{ 'Delay Time (seconds)' = 300; Feedback = 35; Mix = 25; Tone = 30; Duck = 40 }
    reverb = @{ Size = 150; Decay = 3000; Dampen = 10; Mix = 20; Early = 25 } } 6
  'FX - Robot' = FxPreset @{   # short comb with heavy feedback, no sweep
    flanger = @{ Delay = 6; Depth = 0; Rate = 0.1; Feedback = 85; Spread = 0; Mix = 100 } }
  'FX - Jet Flanger' = FxPreset @{
    flanger = @{ Delay = 2; Depth = 2; Rate = 0.2; Feedback = 60; Spread = 25; Mix = 60 } }
  'FX - 70s Dream' = FxPreset @{
    chorus = @{ Delay = 8; Rate = 0.8; Depth = 4; Spread = 100; Mix = 50 }
    phaser = @{ Order = 4; Cutoff = 600; Depth = 60; Rate = 0.15; Spread = 50; Mix = 40 }
    reverb = @{ Size = 120; Decay = 2500; Dampen = 24; Mix = 20; Early = 25 } } 6
  'FX - Chipmunk' = FxPreset @{   # Graillon 3: formants follow the pitch (that's the chipmunk part)
    pitch = @{ Correction = 'no'; 'PTM Enabled' = 'no'; Formant = 'no'; 'Pitch Shift' = 7 } }
  'FX - Villain' = FxPreset @{
    pitch  = @{ Correction = 'no'; 'PTM Enabled' = 'no'; Formant = 'no'; 'Pitch Shift' = -5 }
    reverb = @{ Size = 150; Decay = 2500; Dampen = 24; Mix = 20; Early = 30 } }
}

$status = Call 'status'
foreach ($need in 'EQ', 'De-esser') {
    if (-not ($status.slots | Where-Object { $_.label -eq $need -and $_.plugin -eq 'TDR Nova' })) { throw "$need slot is not TDR Nova" }
}
Set-DeEsser   # same de-esser in every preset; its slot is switched on for the pro presets only

foreach ($name in $presets.Keys) {
    $p = $presets[$name]
    $got = @()
    Call "slot?slot=denoise&on=1" | Out-Null
    Call "slot?slot=gate&on=1" | Out-Null
    Call "slot?slot=leveler&on=1" | Out-Null
    Call "slot?slot=eq&on=1" | Out-Null
    Call "slot?slot=compressor&on=1" | Out-Null
    Call "slot?slot=de-esser&on=$([int](-not $p.Fun))" | Out-Null
    Call "slot?slot=bus%20comp&on=$([int]($null -ne $p.Bus))" | Out-Null
    Call "slot?slot=limiter&on=1" | Out-Null
    foreach ($fx in 'pitch', 'chorus', 'phaser', 'flanger', 'delay', 'reverb') {
        $on = $p.Fx -and $p.Fx.Contains($fx)
        if ($on) { foreach ($k in $p.Fx[$fx].Keys) { $got += "$fx $k " + (Set-Param $fx $k "value=$($p.Fx[$fx][$k])") } }
        Call "slot?slot=$fx&on=$([int]$on)" | Out-Null
    }

    $g = $p.Gate
    $got += @(
        'Gate ' + (Set-Param gate Threshold "value=$($g.Thr)")
        Set-Param gate Release "value=$($g.Rel)"
        Set-Param gate Range $g.Range
        Set-Param gate Hold "value=$($g.Hold ?? 50)"
    )
    # Denoise: RNNoise with its voice detector muting non-speech (VAD 0.6, 200 ms grace)
    Set-Param denoise 'VAD Threshold' 'value=0.6' | Out-Null
    Set-Param denoise 'VAD Grace Period' 'value=20' | Out-Null
    $got += 'Lev ' + (Set-Param leveler Target "value=$LevelTarget")
    Set-Param leveler 'Max boost' 'value=9' | Out-Null
    Set-Param leveler 'Max cut' 'value=6' | Out-Null
    Set-Param leveler Speed 'value=2' | Out-Null
    Set-Param leveler 'Freeze below' 'value=-60' | Out-Null
    Set-Eq $p.Eq

    # TDR Kotelnikov (was MCompressor). It has no input gain, so the old input trim G moves into the threshold
    # (-G) and the output (+G, on Out Gain): same curve. Release RMS = slow program-dependent release, ~3x the peak one.
    $c = $p.Comp
    $trim = $InputTrim + ($c.Trim ?? 0)   # Comp.Trim = extra trim on top of the calibration
    $got += 'Comp ' + (Set-Param compressor Ratio "value=$($c.Ratio)")
    $got += Set-Param compressor Threshold "value=$($c.Thr + $ThrShift - $trim)"
    $got += Set-Param compressor Attack "value=$($c.Att)"
    $got += Set-Param compressor 'Release Peak' "value=$($c.Rel)"
    Set-Param compressor 'Release RMS' "value=$([math]::Max(150, 3 * $c.Rel))" | Out-Null
    $got += Set-Param compressor 'Soft Knee' "value=$(if ($c.Knee -eq 'Soft') { 6 } else { 0 })"
    $gain = $c.Out + $MakeupShift + $trim   # Makeup and Out Gain each stop at +18; Threshold stops at -50
    $got += Set-Param compressor Makeup "value=$([math]::Min(18, $gain))"
    $got += Set-Param compressor 'Out Gain' "value=$($gain - [math]::Min(18, $gain))"
    Set-Param compressor 'SC HP Freq' 'value=100' | Out-Null   # plosives and desk thumps don't pump it
    Set-Param compressor Mode 'value=Mono' | Out-Null

    if ($p.Bus) { foreach ($k in $p.Bus.Keys) { Set-Param 'bus comp' $k $p.Bus[$k] | Out-Null } }

    $l = $p.Lim
    $got += 'Lim ' + (Set-Param limiter Threshold "value=$($l.Thr)")
    $got += 'in ' + (Set-Param limiter 'Input gain' "value=$($l.In)")
    Set-Param limiter Release "value=$($l.Rel)" | Out-Null

    Start-Sleep -Milliseconds 200   # let the audio thread deliver the queued changes before the state is saved
    Call "preset/save?name=$([uri]::EscapeDataString($name))" | Out-Null
    '{0,-20} {1}' -f $name, ($got -join ', ')
}

if ($Load) { Call "preset/load?name=$([uri]::EscapeDataString($Load))" | Out-Null; "Loaded: $Load" }
