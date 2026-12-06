# Writes starter soundboard clips (synthesised with ffmpeg) to %APPDATA%\VoiceRack\sounds.
# Drop your own .wav/.mp3/.flac there too; they show up under the note icon. Existing files are left alone.
#   pwsh -File .\presets\make-sounds.ps1
$ErrorActionPreference = 'Stop'
$dir = Join-Path $env:APPDATA 'VoiceRack\sounds'
New-Item -ItemType Directory -Force $dir | Out-Null

# saw(f) = 2*mod(f*t,1)-1; env(a,d) = attack/decay shaping
$sounds = [ordered]@{
  'Ding'         = @{ D = 2.0; E = '0.6*(sin(2*PI*1318.5*t)+0.5*sin(2*PI*2637*t)+0.25*sin(2*PI*3955*t))*exp(-3*t)' }
  'Airhorn'      = @{ D = 1.6; E = '0.3*((2*mod(415*t,1)-1)+(2*mod(523*t,1)-1)+(2*mod(622*t,1)-1))*(1+0.15*sin(2*PI*28*t))*min(1,t*40)*min(1,(1.6-t)*8)' }
  'Sad Trombone' = @{ D = 3.2; E = '0.45*(2*mod((if(lt(t,0.5),293.7,if(lt(t,1),277.2,if(lt(t,1.5),261.6,246.9*(1+0.012*sin(2*PI*6*t))))))*t,1)-1)*min(1,mod(t,0.5)*30)*if(lt(t,1.5),exp(-1.5*mod(t,0.5)),exp(-0.6*(t-1.5)))' }
  'Ba-Dum-Tss'   = @{ D = 1.6; E = '0.9*sin(2*PI*(150-60*min(1,mod(t,0.22)*6))*t)*exp(-14*mod(t,0.22))*lt(t,0.44)+0.25*(random(0)*2-1)*exp(-4*(t-0.55))*gte(t,0.55)' }
  'Tada'         = @{ D = 1.8; E = '0.35*(2*mod((if(lt(t,0.12),523.3,if(lt(t,0.24),659.3,if(lt(t,0.36),784,1046.5))))*t,1)-1)*min(1,mod(t,0.12)*60)*if(lt(t,0.36),1,exp(-1.8*(t-0.36)))' }
}
foreach ($name in $sounds.Keys) {
    $f = Join-Path $dir "$name.wav"
    if (Test-Path $f) { "keep  $name"; continue }
    $s = $sounds[$name]
    ffmpeg -hide_banner -loglevel error -f lavfi -i "aevalsrc='$($s.E)':s=48000:d=$($s.D)" -af 'lowpass=f=6000,alimiter=limit=0.9' -ac 1 $f
    "made  $name"
}
