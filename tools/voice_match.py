"""Voice Match: make your voice take on another voice's tone (pitch, formants, EQ) with Voice Rack's own plugins.

    python voice_match.py record [--seconds 60] [--device "Headphones"]   # what's playing on the PC (e.g. a Teams call)
    python voice_match.py analyse FILE [FILE ...]                          # pitch / formants / tone curve
    python voice_match.py match --ref ref.wav [--me me.wav] --name "Alex"  # builds preset "Match - Alex"

Effects only: this copies tone, not identity (accent, rhythm, vowels stay yours). Recording a call needs the
other people's consent in many places. Run with tools/.venv (numpy, scipy, soundcard).
"""
import argparse, json, os, subprocess, sys, urllib.parse, urllib.request
import numpy as np
from scipy.io import wavfile
from scipy.linalg import solve_toeplitz
from scipy.signal import resample_poly, lfilter

APP = os.path.join(os.environ['APPDATA'], 'VoiceRack')
MATCH = os.path.join(APP, 'match')
EXE = os.path.join(os.path.dirname(__file__), '..', 'build', 'VoiceRack_artefacts', 'Release', 'Voice Rack.exe')
API = 'http://127.0.0.1:47321/'
BANDS = [100 * 2 ** (i / 3) for i in range(0, 19)]  # 1/3 octaves, 100 Hz .. 6.4 kHz (Teams audio is band-limited above)


# ---- audio -----------------------------------------------------------------------------------------------
def load(path, sr=48000):
    rate, raw = wavfile.read(path)
    x = raw.astype(np.float64)
    if x.ndim > 1: x = x.mean(axis=1)
    if np.issubdtype(raw.dtype, np.integer): x /= np.iinfo(raw.dtype).max
    if rate != sr:
        g = np.gcd(rate, sr); x = resample_poly(x, sr // g, rate // g)
    return x


def frames(x, n, hop):
    idx = np.arange(0, len(x) - n, hop)
    return np.stack([x[i:i + n] for i in idx]) if len(idx) else np.zeros((0, n))


def speech_mask(fr):
    """Speech frames: within 20 dB of the loud end. (Not "above the floor + X": a clip with no pauses has no floor,
    and that kept only the shouted bits.)"""
    db = 10 * np.log10((fr ** 2).mean(axis=1) + 1e-12)
    return db > np.percentile(db, 95) - 20


# ---- analysis --------------------------------------------------------------------------------------------
def pitch(x16):
    """Autocorrelation F0 per 40 ms frame, 60-400 Hz, voiced frames only. Returns array of Hz."""
    fr = frames(x16, 640, 160)
    fr = fr[speech_mask(fr)]
    out = []
    lo, hi = 16000 // 400, 16000 // 60
    for f in fr:
        f = f - f.mean()
        ac = np.correlate(f, f, 'full')[len(f) - 1:]
        if ac[0] <= 0: continue
        ac /= ac[0]
        lag = lo + np.argmax(ac[lo:hi])
        if ac[lag] > 0.5 and lo < lag < hi - 1:   # a peak on the edge of the range is noise, not a voice
            out.append(16000 / lag)
    return np.array(out)


def formants(x10):
    """LPC (order 12) formants F1-F3 per voiced 25 ms frame; medians."""
    fr = frames(lfilter([1, -0.63], 1, x10), 250, 100)
    fr = fr[speech_mask(fr)] * np.hamming(250)
    f123 = []
    for f in fr:
        r = np.correlate(f, f, 'full')[249:249 + 13]
        if r[0] <= 0: continue
        try: a = solve_toeplitz(r[:12], -r[1:13])
        except np.linalg.LinAlgError: continue
        roots = [z for z in np.roots(np.r_[1, a]) if z.imag > 0]
        fs = sorted(np.angle(z) * 10000 / (2 * np.pi) for z in roots
                    if -np.log(abs(z)) * 10000 / np.pi < 400)          # bandwidth < 400 Hz
        fs = [v for v in fs if v > 200]
        if len(fs) >= 3: f123.append(fs[:3])
    return np.median(np.array(f123), axis=0) if f123 else np.array([np.nan] * 3)


def tone(x48):
    """Long-term spectrum of speech frames in 1/3-octave bands, dB, 500 Hz-2 kHz average = 0."""
    fr = frames(x48, 4096, 2048)
    fr = fr[speech_mask(fr)] * np.hanning(4096)
    psd = (np.abs(np.fft.rfft(fr, axis=1)) ** 2).mean(axis=0)
    hz = np.fft.rfftfreq(4096, 1 / 48000)
    db = np.array([10 * np.log10(psd[(hz >= b / 2 ** (1 / 6)) & (hz < b * 2 ** (1 / 6))].mean() + 1e-20) for b in BANDS])
    mid = [i for i, b in enumerate(BANDS) if 500 <= b <= 2000]
    return db - db[mid].mean()


def analyse(path):
    x48 = load(path)
    f0 = pitch(resample_poly(x48, 1, 3))
    fm = formants(resample_poly(x48, 5, 24))
    return {
        'file': path,
        'f0': float(np.median(f0)) if len(f0) else float('nan'),
        'f0RangeSemis': float(12 * np.log2(np.percentile(f0, 90) / np.percentile(f0, 10))) if len(f0) > 10 else float('nan'),
        'formants': [round(float(v)) for v in fm],
        'tone': [round(float(v), 1) for v in tone(x48)],
    }


# ---- Voice Rack --------------------------------------------------------------------------------------------
def render(src, out, steps):
    args = [EXE, '--render', src, out] + [a for s in steps for a in ('--api', s)]
    subprocess.run(args, check=True, timeout=180)
    return out


def call(path):
    req = urllib.request.Request(API + path, headers={'X-VoiceRack': '1'})
    with urllib.request.urlopen(req, timeout=10) as r:
        return json.loads(r.read())


def q(slot, param, value):
    return 'set?' + urllib.parse.urlencode({'slot': slot, 'param': param, 'value': value})


def fit_eq(diff):
    """Greedy: up to 4 Nova bands (shelf at the ends, bell inside) that close the biggest gaps. Returns band dicts."""
    resid, bands = diff.copy(), []
    oct_ = np.log2(np.array(BANDS))
    for _ in range(4):
        i = int(np.argmax(np.abs(resid)))
        if abs(resid[i]) < 1.0: break
        gain = float(np.clip(resid[i], -8, 8))
        if i <= 1:   kind, shape = 'Low S', np.where(oct_ <= oct_[i], 1.0, np.exp(-((oct_ - oct_[i]) / 0.5) ** 2))
        elif i >= len(BANDS) - 2: kind, shape = 'High S', np.where(oct_ >= oct_[i], 1.0, np.exp(-((oct_ - oct_[i]) / 0.5) ** 2))
        else:        kind, shape = 'Bell', np.exp(-((oct_ - oct_[i]) / 0.6) ** 2)    # ~Q 1
        bands.append({'type': kind, 'hz': round(BANDS[i]), 'db': round(gain, 1), 'q': 1.0})
        resid -= gain * shape
    return bands, resid


def eq_steps(bands):
    norm = {'Low S': 0, 'Bell': 0.5, 'High S': 1}
    s = [q('eq', 'EQ Auto Gain', 'Off'), q('eq', 'LP Active', 'Off'),
         q('eq', 'HP Frequency', 70), 'set?slot=eq&param=HP%20Type&norm=0.333333', q('eq', 'HP Active', 'On')]
    for n in range(1, 5):
        s += [q('eq', f'Band {n} Active', 'Off'), q('eq', f'Band {n} Gain', 0), q('eq', f'Band {n} Dyn', 'Off')]
    for n, b in enumerate(bands, 1):
        s += [f'set?slot=eq&param=Band%20{n}%20Type&norm={norm[b["type"]]}', q('eq', f'Band {n} Frequency', b['hz']),
              q('eq', f'Band {n} Gain', b['db']), q('eq', f'Band {n} Q', b['q']), q('eq', f'Band {n} Active', 'On')]
    return s


def voice_steps(semis, formant):
    """Graillon 3 (free) in the Pitch slot: plain pitch shift with formants kept, then its own formant shift."""
    return ['slot?slot=pitch&on=1', q('pitch', 'Correction', 'no'), q('pitch', 'PTM Enabled', 'no'),
            q('pitch', 'Formant', 'yes'), q('pitch', 'Formant Amount', 100),
            q('pitch', 'Pitch Shift', round(semis, 2)), q('pitch', 'Formant Shift', round(formant, 2))]


def formant_semis(a, b):
    """How far b's formants sit above a's, in semitones (F2 and F3; LPC's F1 is thrown off by pitch harmonics)."""
    return float(12 * np.log2(np.exp(np.mean(np.log(np.array(b[1:]) / np.array(a[1:]))))))


# ---- commands ----------------------------------------------------------------------------------------------
def cmd_record(a):
    import soundcard as sc
    spk = sc.get_speaker(a.device) if a.device else sc.default_speaker()
    mic = sc.get_microphone(spk.name, include_loopback=True)
    os.makedirs(MATCH, exist_ok=True)
    out = a.out or os.path.join(MATCH, 'ref.wav')
    print(f'recording {a.seconds} s of "{spk.name}" ...', flush=True)
    data = mic.record(samplerate=48000, numframes=48000 * a.seconds)
    wavfile.write(out, 48000, (data.mean(axis=1) * 32767).clip(-32768, 32767).astype(np.int16))
    print('saved', out)


def cmd_analyse(a):
    for f in a.files: print(json.dumps(analyse(f)))


def cmd_match(a):
    me = a.me or os.path.join(APP, 'tune', 'last-tune.wav')
    ref, mine = analyse(a.ref), analyse(me)
    print(f'ref:  F0 {ref["f0"]:.0f} Hz (range {ref["f0RangeSemis"]:.1f} st), formants {ref["formants"]}')
    print(f'you:  F0 {mine["f0"]:.0f} Hz (range {mine["f0RangeSemis"]:.1f} st), formants {mine["formants"]}')

    # Closed loop: render your take through the chain, measure, nudge pitch / formant shift by what's left over.
    tmp = os.path.join(MATCH, 'tmp'); os.makedirs(tmp, exist_ok=True)
    semis, fsh, flat = 0.0, 0.0, mine
    for it in range(4):
        dp = 12 * np.log2(ref['f0'] / flat['f0'])
        df = formant_semis(flat['formants'], ref['formants'])
        print(f'  pass {it}: pitch {semis:+.2f}, formant shift {fsh:+.2f} -> still {dp:+.2f} st pitch, {df:+.2f} st formants')
        if it and abs(dp) < 0.3 and abs(df) < 0.3: break
        # ponytail: hard caps; past these Graillon sounds like a cartoon, and a bad reference can't run away
        semis = float(np.clip(semis + dp, -6, 6))
        fsh = float(np.clip(fsh + df * (1.0 if it == 0 else 1.5), -4, 4))   # Graillon's formant units move less than 1 st each
        base = ['preset/load?name=Radio'] + voice_steps(semis, fsh)
        flat = analyse(render(me, os.path.join(tmp, 'flat.wav'), base + eq_steps([])))
    print(f'-> Pitch Shift {semis:+.2f} st, Formant Shift {fsh:+.2f}')
    if abs(semis) > 4: print('   note: shifts beyond ~4 st start to sound processed')
    bands, _ = fit_eq(np.array(ref['tone']) - np.array(flat['tone']))
    done = analyse(render(me, os.path.join(tmp, 'matched.wav'), base + eq_steps(bands)))
    err = lambda t: float(np.abs(np.array(ref['tone']) - np.array(t)).mean())
    print('EQ:', ', '.join(f'{b["type"]} {b["hz"]} Hz {b["db"]:+.1f} dB' for b in bands))
    print(f'tone gap (mean |dB| over 100 Hz-6.4 kHz): raw you {err(mine["tone"]):.1f} -> pitch/formant only {err(flat["tone"]):.1f} -> matched {err(done["tone"]):.1f}')
    print(f'pitch after: {done["f0"]:.0f} Hz vs ref {ref["f0"]:.0f} Hz; formants after {done["formants"]} vs ref {ref["formants"]}')
    print('preview:', os.path.join(tmp, 'matched.wav'))

    if a.name:   # build it on the live app and save as a preset, then go back to what was loaded
        before = call('status')['preset']
        for s in base + eq_steps(bands): call(s)
        name = f'Match - {a.name}'
        call('preset/save?' + urllib.parse.urlencode({'name': name}))
        if before: call('preset/load?' + urllib.parse.urlencode({'name': before}))
        print('saved preset', name)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)
    r = sub.add_parser('record'); r.add_argument('--seconds', type=int, default=60); r.add_argument('--device'); r.add_argument('--out')
    an = sub.add_parser('analyse'); an.add_argument('files', nargs='+')
    m = sub.add_parser('match'); m.add_argument('--ref', required=True); m.add_argument('--me'); m.add_argument('--name')
    a = p.parse_args()
    {'record': cmd_record, 'analyse': cmd_analyse, 'match': cmd_match}[a.cmd](a)
