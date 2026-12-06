# Voice Rack

Live voice chain for a Shure SM7B on Teams calls.

```
Apogee Duet input 1 ─► mono (L→L+R) ─► RNNoise (denoise) ─► kHs Gate ─► Leveler (built in) ─► TDR Nova (EQ)
                    ─► TDR Kotelnikov ─► TDR Nova (de-ess)
                    ─► Solid Bus Comp (off by default) ─► FX: Graillon 3 (pitch) / kHs Chorus / Phaser / Flanger / Delay / Reverb (off by default)
                    ─► kHs Limiter ─► CABLE Input ══► Teams mic "CABLE Output"
```

JUCE 9 (CMake FetchContent), C++20, WASAPI shared mode, VST3 hosting.

The EQ and de-esser slots use [TDR Nova](https://www.tokyodawn.net/tdr-nova/) (free) instead of Ozone 11 EQ and a second MCompressor (the compressor slot was MCompressor until 2026-10-16; now [TDR Kotelnikov](https://www.tokyodawn.net/tdr-kotelnikov/), free, installed per-user to `%LOCALAPPDATA%\Programs\Common\VST3`). Ozone's bell and shelf gains ignored values set by the host, which were measured to have no effect on the audio, and MCompressor's side-chain filter can't be set remotely. Nova exposes everything, and its dynamic band works as a de-esser. Install it by copying the VST3 from the "no installer" zip into `C:\Program Files\Common Files\VST3`.

Denoise is [RNNoise](https://github.com/werman/noise-suppression-for-voice) (free, open source): copy `rnnoise.vst3` from its `win-rnnoise.zip` into `%LOCALAPPDATA%\Programs\Common\VST3` (the app looks there and in `C:\Program Files\Common Files\VST3`). Its voice detector (VAD 0.6, 200 ms grace) mutes typing, fans and breaths between words. The Leveler is part of the app.

The Pitch slot is [Graillon 3 Free](https://www.auburnsounds.com/products/Graillon.html) (Auburn Sounds): pitch shift with formants kept, plus its own formant shift. Install it with its free installer.

## Install

```powershell
pwsh -ExecutionPolicy Bypass -File .\setup.ps1
```

`setup.ps1` installs Git, CMake and the VS 2022 Build Tools C++ workload with winget if they are missing. If VB-Cable is not installed, it downloads it and opens the installer: click **Install Driver**, approve it, then **reboot**. After that it builds Release and creates a Start Menu shortcut and a Startup shortcut (`--minimized`, starts in the tray).

Built app: `build\VoiceRack_artefacts\Release\Voice Rack.exe`

## Teams setup

1. Start Voice Rack. Input should be **Line (Apogee Duet)** and output **CABLE Input (VB-Audio Virtual Cable)**.
2. Teams → Settings → **Devices** (or **Audio**):
   - **Microphone**: `CABLE Output (VB-Audio Virtual Cable)`
   - **Speaker**: your headphones (not CABLE)
   - **Noise suppression**: **Off** (or Low). Teams' suppression fights the gate and EQ.
   - Turn **off** "Automatically adjust mic sensitivity".
3. Make a test call (Settings → Devices → *Make a test call*) and click **A/B Bypass** to hear the difference.
4. Windows Sound settings: set both the Duet and CABLE to 48 kHz so WASAPI does not resample.

## Using it

- **Signal chain cards**: the switch on each card enables/bypasses that slot; click the card to open the plugin's own editor.
- **A/B Bypass** sends the dry mono mic for comparison (also in the tray menu).
- **Pause** sends silence to Teams and idles the chain; the IN meter stays live (also in the tray menu and `/pause?on=1|0`).
- **Tune** (sliders icon): stay quiet 4 s, then talk for 14 s. It measures the room and your voice and sets the gate threshold and the Leveler target. Apply keeps them for every preset (re-applied after each preset load). The take is saved to `%APPDATA%\VoiceRack\tune\last-tune.wav` so Claude can fine-tune offline from it.
- **Loudness**: the AFTER scope shows short-term loudness of what Teams gets (3 s, BS.1770 LUFS, held through pauses): GOOD is -24 to -14 LUFS.
- **Soundboard** (note icon): plays a clip into Teams on top of your voice (also while paused). Files live in `%APPDATA%\VoiceRack\sounds` (wav/mp3/flac/ogg, up to 30 s, normalised to -6 dBFS peaks); `presets\make-sounds.ps1` makes five starter clips. **Open sounds folder** is in the menu.
- **Listen** plays what Teams hears on your headphones (pick the device under the gear icon, default = Windows default output). Use headphones, not speakers, or the mic will feed back. Adds ~20-30 ms delay; for zero-delay dry monitoring use the Duet's own direct monitor.
- **Preset chips**: click one to load it. FX presets (and any chip that doesn't fit) are in the **FX + More** chip, which shows the active one. The **+** icon saves the current state as a preset.
- **Gear icon**: audio settings (input/output device, Start with Windows). **?** opens the guide.
- **MISSING** on a card: plugin not found under `C:\Program Files\Common Files\VST3` (subfolders are searched). That slot is skipped and audio keeps running.
- **Meters**: IN (Duet input 1), OUT (to CABLE), GR (the main compressor's gain reduction, its own Makeup and Out Gain subtracted).
- **Waveforms**: BEFORE (dry Duet input 1) and AFTER (what Teams gets), about 2.7 s scrolling, on a dB scale (-60 to 0 dBFS) so quiet speech is visible. Click **A/B Bypass** to watch them match.
- **Saving** writes every plugin state and toggle to `%APPDATA%\VoiceRack\presets\<name>.xml`. Slots are matched by name, so presets saved before a slot existed load with that slot off. The last preset loads on launch.
- Minimize or close hides to the tray. Tray menu: Bypass, Open, Quit.
- **Start with Windows** (gear icon) adds or removes the Startup shortcut.
- UI font: [Inter](https://rsms.me/inter/) (SIL Open Font License, `Resources/fonts`), built into the exe.

## Preset library

`presets\make-presets.ps1` builds these through the control API (Voice Rack must be running). Pick them from the preset chips:

| Preset | Sound |
|---|---|
| Radio | your spec (5:1, low shelf, mud cut, high shelf) plus a presence lift for your voice |
| Broadcast | FM voice: denser, brighter, louder |
| Natural | light touch, sounds like you |
| Podcast Warm | rounded lows, smooth upper mids |
| Clarity | cuts through laptop speakers and noisy rooms |
| Late Night | close, deep, intimate |
| Quiet Talk | soft speech, e.g. holding a sleeping baby: +6 dB more trim, firmer levelling, more presence |
| FX - Telephone / Walkie-Talkie / Megaphone / AM Radio 1940 / Movie Trailer / Next Room | for fun, EQ and compression only |
| FX - Stadium Announcer / Cathedral / Echo Canyon / Space Station / Robot / Jet Flanger / 70s Dream / Chipmunk / Villain | for fun: Radio chain plus pitch, chorus, phaser, flanger, delay and reverb |

The FX slots use Kilohearts Essentials (free, already in `VST3\Kilohearts`). They sit before the limiter, so echoes and feedback can't clip. Turn any FX slot on over a pro preset and click Edit to dial it in by ear.

Calibrated on 2026-10-12 against recordings of your voice: mic about 12 in away, SM7B bass roll-off and presence switches on. If you change the switches or distance, record again and recalibrate. The script's parameters at the top hold the calibration: compressor input trim +12 dB (your Duet gain is low), threshold shift, makeup, gate threshold -37 dB (just above the room rumble) and de-esser threshold. If you turn the Duet's input gain up by X dB, rerun with `-InputTrim (12 - X)`:

```powershell
pwsh -File .\presets\make-presets.ps1 -InputTrim 2
```

The script overwrites presets with the same names, so save your own tweaks under a new name.

## Voice Match (sound like someone else's tone)

**In the app:** the two-heads icon. Name it, press Start, play 45 s of them talking (a clip, or a call with their OK); it records what the PC plays, runs the steps below and saves `Match - <name>`. Needs a Tune take and the venv below.

`tools/voice_match.py` copies another voice's **tone** onto yours with the chain's own plugins: pitch and formant shift (Graillon) plus a 4-band match EQ (Nova). It does not copy identity (accent, rhythm, vowels). Setup once:

```powershell
py -3.13 -m venv tools\.venv; tools\.venv\Scripts\python -m pip install -r tools\requirements.txt
```

```powershell
# 1. reference: 30-60 s of them talking, recorded from what plays on the PC (e.g. a call or a video); or use any wav
tools\.venv\Scripts\python tools\voice_match.py record --seconds 60
# 2. your take: press Tune in the app (saves tune\last-tune.wav), or pass --me file.wav
# 3. match: renders your take offline, closes the pitch / formant gap in a loop, fits the EQ, saves "Match - Alex"
tools\.venv\Scripts\python tools\voice_match.py match --ref "$env:APPDATA\VoiceRack\match\ref.wav" --name Alex
```

It prints the measured gap before and after (pitch, formants, tone curve in dB) and leaves a preview at `%APPDATA%\VoiceRack\match\tmp\matched.wav`. Shifts beyond ~4 semitones start to sound processed. Recording other people on a call needs their consent in many places; use it for impressions and fun, not to pass as someone.

## Self-test

```powershell
& '.\build\VoiceRack_artefacts\Release\Voice Rack.exe' --selftest; Start-Sleep 6; Get-Content "$env:APPDATA\VoiceRack\selftest.txt"
```

It runs 4 s with the chain bypassed and records the Duet input peak, the peak sent to CABLE Input, and what arrives on CABLE Output (what Teams hears). Talk into the mic while it runs.

## Offline render (tune presets against a real recording)

```powershell
& '.\build\VoiceRack_artefacts\Release\Voice Rack.exe' --render voice.wav out.wav --api "preset/load?name=Radio" --api "set?slot=compressor&param=Threshold&value=-34"
```

This runs a recording (Duet input 1 = left channel) through the chain with no audio devices, applying the `--api` steps in order. It writes `out.wav` and `out.txt`, which holds each step's result plus the compressor gain reduction on speech. It can run while the live app is running and doesn't touch its settings.

## AI / script control

Voice Rack serves a JSON API on `http://127.0.0.1:47321` (loopback only). Every request needs the header `X-VoiceRack: 1`, and requests with a non-localhost `Host` are refused. That way a web page you visit can't change your mic.

```powershell
curl.exe -s -H "X-VoiceRack: 1" "http://127.0.0.1:47321/status"
curl.exe -s -H "X-VoiceRack: 1" "http://127.0.0.1:47321/params?slot=gate"
curl.exe -s -H "X-VoiceRack: 1" "http://127.0.0.1:47321/set?slot=gate&param=Threshold&value=-45"
```

| Endpoint | Does |
|---|---|
| `status` | devices, bypass, preset, slots, peaks since last call |
| `bypass?on=1\|0` | bypass all |
| `pause?on=1\|0` | silence the output (chain idle) |
| `listen?on=1\|0[&device=name]` | hear yourself on headphones |
| `sounds` / `sound?name=<n>` / `sound?stop=1` | list / play / stop soundboard clips |
| `match[?name=]` | start Voice Match (same as the button, 45 s loopback recording + fit); without `name`, reports progress |
| `tune[?gate=&target=&freeze=][&clear=1]` | read or set the Tune calibration (re-applied after every preset load) |
| `slot?slot=<s>&on=1\|0` | toggle one slot |
| `params?slot=<s>[&q=][&all=1]` | list plugin parameters (MIDI placeholders hidden unless `all=1`) |
| `set?slot=<s>&param=<name\|index>&value=<text>` or `&norm=<0..1>` | set a parameter; returns the read-back value |
| `editor?slot=<s>` | open the plugin window |
| `presets`, `preset/load?name=`, `preset/save?name=` | presets |

`<s>` is `0`-`13` or `denoise`, `gate`, `leveler`, `eq`, `compressor`, `de-esser`, `bus comp`, `pitch`, `chorus`, `phaser`, `flanger`, `delay`, `reverb`, `limiter`.

`setup.ps1` installs a Claude Code skill (`~/.claude/skills/voice-rack`, source in `.claude/skills/voice-rack`), so you can ask Claude things like "set my gate to -45 dB" or "apply the Radio settings".

## Notes

- Duet and VB-Cable run on separate clocks. JUCE's WASAPI bridge absorbs the drift, but a rare click over a long call is possible.
- Latency is the WASAPI shared buffer (~10 ms each way) plus any plugin lookahead (Nova's "Precise" quality adds none).
