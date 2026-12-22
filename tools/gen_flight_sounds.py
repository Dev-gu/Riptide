"""Makes Riptide Flight's sounds (src/sounds/*.wav) from noise and sine waves; the desktop app uses the same files.
   python tools/gen_flight_sounds.py [folder]"""
import sys, wave
from pathlib import Path
import numpy as np

SR = 32000
rng = np.random.default_rng(20)


def shaped(n, gain):
    """Noise that runs round without a seam, its loudness at each frequency given by gain(Hz)."""
    f = np.fft.rfftfreq(n, 1 / SR)
    s = np.fft.irfft(gain(np.maximum(f, 1)) * np.exp(2j * np.pi * rng.random(len(f))), n)
    return s / np.sqrt(np.mean(s ** 2))


def bell(lo, hi, slope=2.0):
    return lambda f: 1 / np.sqrt((1 + (lo / f) ** (2 * slope)) * (1 + (f / hi) ** (2 * slope))) / np.sqrt(f)


def slow(n, hz, depth):
    """A slow, seamless up and down round 1."""
    f = np.fft.rfftfreq(n, 1 / SR)
    s = np.fft.irfft(np.where((f > 0) & (f < hz), 1.0, 0) * np.exp(2j * np.pi * rng.random(len(f))), n)
    return 1 + depth * s / np.max(np.abs(s))


def sweep(n, start, end, width, bend=1.0):
    """Noise through a band that moves from one frequency to another."""
    out, win, hop = np.zeros(n + 2048), np.hanning(1024), 256
    src = rng.standard_normal(n + 2048)
    f = np.fft.rfftfreq(1024, 1 / SR)
    for i in range(0, n, hop):
        c = start * (end / start) ** ((i / n) ** bend)
        g = np.exp(-0.5 * (np.log(np.maximum(f, 1) / c) / width) ** 2)
        out[i:i + 1024] += np.fft.irfft(np.fft.rfft(src[i:i + 1024] * win) * g, 1024) * win
    out = out[:n]
    return out / np.max(np.abs(out))


def save(name, x, peak):
    x = np.tanh(x / np.max(np.abs(x)) * 1.15) / np.tanh(1.15) * peak
    with wave.open(str(OUT / name), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(SR)
        w.writeframes((x * 32767).astype("<i2").tobytes())


OUT = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "src" / "sounds"
OUT.mkdir(parents=True, exist_ok=True)
t = lambda s: np.arange(int(SR * s)) / SR

n = SR * 5  # wind: the air going past, breathing
save("wind.wav", shaped(n, bell(140, 700)) * slow(n, 1.2, .45) + .35 * shaped(n, bell(900, 2600)) * slow(n, 2.5, .6), .6)
n = SR * 5  # rush: the roar at boost speed, clothes flapping in it
flap = .88 + .12 * np.sin(2 * np.pi * 17 * np.arange(n) / SR + 2 * np.cumsum(slow(n, 3, .6) - 1) / SR * 40) * slow(n, 2, .5)
flap[-1600:] = flap[-1600:] * np.linspace(1, 0, 1600) + flap[0] * np.linspace(0, 1, 1600)
save("rush.wav", 1.2 * shaped(n, bell(45, 240)) * slow(n, 1.5, .25) + .7 * shaped(n, bell(350, 1500)) * flap + .22 * shaped(n, bell(2500, 6500)) * slow(n, 4, .4), .7)
x = t(.95)  # whoosh: into a boost, up a gear, round a hard turn
save("whoosh.wav", sweep(len(x), 260, 1500, .55, .7) * np.sin(np.pi * np.minimum(1, x / .95) ** .6) ** 2 + .5 * sweep(len(x), 90, 300, .5) * np.exp(-((x - .3) / .2) ** 2), .85)
x = t(1.5)  # take-off: only the air (no thump off the ground: it sounded like an explosion)
save("takeoff.wav", sweep(len(x), 180, 1100, .6, .6) * np.sin(np.pi / 2 * np.minimum(1, x / .28)) ** 2 * np.exp(-np.maximum(0, x - .28) / .34) * np.minimum(1, (1.5 - x) / .2), .7)
x = t(2.4)  # hero landing: a deep blow, the ground breaking, bits coming down
blow = np.sin(2 * np.pi * np.cumsum(47 + 110 * np.exp(-x / .045)) / SR) * np.exp(-x / .42)
crack = sweep(len(x), 3200, 180, 1.0, .5) * np.exp(-x / .11) + .5 * sweep(len(x), 700, 120, .8) * np.exp(-x / .38)
bits = np.zeros(len(x))
for k in range(46):
    at, long_ = .09 + 1.7 * rng.random() ** 1.7, .006 + .022 * rng.random()
    i, m = int(at * SR), int(long_ * 6 * SR)
    y = np.arange(m) / SR
    tick = (np.sin(2 * np.pi * (700 + 2600 * rng.random()) * y) * .4 + rng.standard_normal(m) * .6) * np.exp(-y / long_)
    m = min(m, len(x) - i)
    bits[i:i + m] += tick[:m] * (.05 + .2 * rng.random()) * np.exp(-at / .8)
save("land.wav", np.minimum(1, x / .003) * (.95 * blow + 1.35 * crack + .4 * np.convolve(bits, np.hanning(24) / np.hanning(24).sum(), "same")), .92)
x = t(.45)  # soft landing: two feet
step = lambda at, k: k * np.where(x >= at, (np.sin(2 * np.pi * np.cumsum(55 + 70 * np.exp(-np.maximum(0, x - at) / .015)) / SR) + .5 * sweep(len(x), 900, 250, .8)) * np.exp(-np.maximum(0, x - at) / .05) * np.clip((x - at) / .004, 0, 1), 0)
save("step.wav", step(.002, 1) + step(.077, .7), .8)
for f in sorted(OUT.glob("*.wav")):
    print(f.name, f.stat().st_size)
n = SR * 3  # laser: the laser eyes, a low electric hum with a hiss on it (whole cycles only, so it runs round)
p = 2 * np.pi * np.arange(n) / SR
hum = sum(np.sin(p * f + 1.4 * np.sin(p * 7)) * a for f, a in ((110, 1), (220, .7), (331, .45), (553, .3), (880, .16)))
save("laser.wav", hum * (.8 + .2 * np.sin(p * 38)) + .8 * shaped(n, bell(1800, 5200)) * slow(n, 9, .5), .55)
