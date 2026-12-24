"""Mixes Riptide's impact, flight and laser sounds (src/sounds) from real recordings (1.22.0), all public domain (CC0):
   src/sounds/SOURCES.txt lists them. Small things recorded close and played slower are what big things sound like: a
   breaking stone at a third of its speed is a slab. 48 kHz, a few takes of each so that no two blows sound the same:
   stereo for what is round you, one channel for what comes from somewhere. Needs numpy, scipy and soundfile.
   python tools/mix_sounds.py RECORDINGS OUT"""
import sys, wave
from pathlib import Path
import numpy as np
import soundfile as sf
from scipy.signal import butter, sosfiltfilt, sosfilt, resample_poly, fftconvolve

SR = 48000
SRC, OUT = Path(sys.argv[1]), Path(sys.argv[2])
OUT.mkdir(parents=True, exist_ok=True)
USED = {}
_cache = {}


def even(x):
    """Takes out what rings: whatever stands over its neighbours in pitch is brought down to them. A knock with a note in it
    sounds like a synthesizer. Done without anything sounding before the knock (minimum phase)."""
    n = 1 << int(np.ceil(np.log2(len(x) + SR // 2)))
    P = (np.abs(np.fft.rfft(x, n, axis=0)) ** 2).mean(1) + 1e-9
    q = np.maximum(np.fft.rfftfreq(n, 1 / SR), 10)
    C = np.concatenate([[0], np.cumsum(P)])
    def smooth(w):
        a, b = np.searchsorted(q, q / w), np.minimum(np.searchsorted(q, q * w) + 1, len(P))
        return (C[b] - C[a]) / np.maximum(b - a, 1)
    over = smooth(1.012) / smooth(1.35)
    g = np.where(over > 1.4, (1.4 / over) ** .5, 1.)
    G = np.log(np.maximum(np.concatenate([g, g[-2:0:-1]]), 1e-4))
    c = np.fft.ifft(G).real; c[1:n // 2] *= 2; c[n // 2 + 1:] = 0
    return np.fft.irfft(np.fft.rfft(x, n, axis=0) * np.exp(np.fft.fft(c))[:n // 2 + 1, None], n, axis=0)[:len(x)]


def rec(name):
    if name not in _cache:
        f = next(iter(sorted(SRC.rglob(name + ".*"))), None)
        assert f, name
        x, sr = sf.read(f, always_2d=True)
        x = np.repeat(x, 2, 1) if x.shape[1] == 1 else x[:, :2]
        if sr != SR: x = resample_poly(x, SR, sr, axis=0)
        x = x - x.mean(0)
        m = np.abs(x).max(1)
        on = np.flatnonzero(m > .02 * m.max())
        x = x[max(0, on[0] - 48):on[-1] + 480]
        if "lass" not in name and "loop" not in name: x = even(even(x))
        k = min(1920, len(x) // 3); x[-k:] *= np.linspace(1, 0, k)[:, None]  # no edge where a recording was cut
        _cache[name] = x / np.sqrt(np.sort((x ** 2).mean(1))[-SR // 20:].mean())  # as loud as its loudest 50 ms
        USED[name] = f
    return _cache[name]


def speed(x, r):  # slower and lower, like a tape
    n = int(len(x) / r)
    at = np.arange(n) * r
    i = np.minimum(at.astype(int), len(x) - 2)
    f = (at - i)[:, None]
    p0, p1, p2, p3 = x[np.maximum(i - 1, 0)], x[i], x[i + 1], x[np.minimum(i + 2, len(x) - 1)]
    return p1 + .5 * f * (p2 - p0 + f * (2 * p0 - 5 * p1 + 4 * p2 - p3 + f * (3 * (p1 - p2) + p3 - p0)))


def lo(x, hz, o=2): return sosfilt(butter(o, hz, "low", fs=SR, output="sos"), x, axis=0)
def hi(x, hz, o=2): return sosfilt(butter(o, hz, "high", fs=SR, output="sos"), x, axis=0)
def fade(x, a=0., d=None):  # an attack of a, dying away with d
    t = np.arange(len(x)) / SR
    e = np.minimum(1, t / a) if a > 0 else np.ones(len(x))
    if d: e = e * np.exp(-t / d)
    return x * e[:, None]
def pan(x, p):
    m = x.mean(1)
    return np.stack([m * np.cos((p + 1) * np.pi / 4), m * np.sin((p + 1) * np.pi / 4)], 1) * 1.2
def drive(x, k): return np.tanh(x * k) / k


class Mix:
    def __init__(s, secs, seed): s.x = np.zeros((int(secs * SR), 2)); s.r = np.random.default_rng(seed)
    def add(s, at, x, k):
        i = int(at * SR); n = min(len(x), len(s.x) - i)
        if n > 0: s.x[i:i + n] += x[:n] * k
    def one(s, at, name, r, k, low=None, high=None, p=None, d=None, a=0.):
        x = speed(rec(name), r * s.r.uniform(.96, 1.04))
        if low: x = lo(x, low)
        if high: x = hi(x, high)
        if d or a: x = fade(x, a, d)
        s.add(at, pan(x, p) if p is not None else x, k)
    def top(s, at, name, r, k, **o):  # its loudest moment comes at `at`
        x = rec(name); m = np.convolve((x ** 2).mean(1), np.ones(2400) / 2400, "same")
        t = at - np.argmax(m) / SR / r
        if t >= 0: return s.one(t, name, r, k, **o)
        keep = _cache[name]; _cache[name] = fade(keep[int(-t * SR * r):], .03); s.one(0, name, r, k, **o); _cache[name] = keep
    def rain(s, names, count, t0, t1, shape, rates, ks, low=None, high=90):  # things coming down, wide, the small ones last
        for _ in range(count):
            u = s.r.beta(*shape)
            r = np.exp(s.r.uniform(np.log(rates[0]), np.log(rates[1]))) * (1 + .5 * u)
            s.one(t0 + (t1 - t0) * u, s.r.choice(names), min(r, 1.3), s.r.uniform(*ks) * (1 - .75 * u), low, high, s.r.uniform(-.95, .95))


def outside(secs, seed, bright):  # the street: a few walls, then what is left of it, darker and darker
    r = np.random.default_rng(seed); n = int(secs * SR); t = np.arange(n) / SR
    h = np.zeros((n, 2))
    for c in range(2):
        w = r.standard_normal(n)
        parts = [(lo(w[:, None], 400)[:, 0] * 2.2, secs / 3.2), (lo(hi(w[:, None], 400), 2000)[:, 0] * 1.3, secs / 5), (lo(hi(w[:, None], 2000), bright)[:, 0], secs / 9)]
        h[:, c] = sum(p * np.exp(-t / d) for p, d in parts) * np.minimum(1, t / .06) * .5
        for k in range(7):
            i = int(r.uniform(.018, .16) * SR); m = int(.004 * SR)
            h[i:i + m, c] += r.standard_normal(m) * np.hanning(m) * r.uniform(1.5, 3.5) * np.exp(-i / SR / .12)
    return h / np.sqrt((h ** 2).sum(0).mean())
def wet(x, h, k):
    y = np.stack([fftconvolve(x[:, c], h[:, c])[:len(x)] for c in range(2)], 1)
    return x + k * y


def limit(x, ceil=.92, hold=.0015, back=.07):
    need = np.maximum(1, np.abs(x).max(1) / ceil)
    n = int(hold * SR)
    from scipy.ndimage import maximum_filter1d
    env = maximum_filter1d(need, 2 * n + 1)
    g = np.empty(len(env)); v = 1.; c = np.exp(-1 / (back * SR))
    for i, e in enumerate(env):
        v = e if e > v else e + (v - e) * c
        g[i] = v
    g = np.convolve(np.pad(g, (n, n), "edge"), np.ones(2 * n + 1) / (2 * n + 1), "valid")
    return np.clip(x / g[:, None], -ceil, ceil)


def save(name, x, loud, ceil=.92, low=28, tail=.12, body=0., edge=0.):  # loud: the level of its loudest 100 ms, dB below full
    x = hi(x, low)
    if body: x = x + lo(x, 170, 1) * (10 ** (body / 20) - 1)  # less boom, more of what it is made of
    if edge: x = x + hi(x, 1100, 1) * (10 ** (edge / 20) - 1)
    m = max(1, SR // 10)
    e = np.sqrt(np.convolve((x ** 2).mean(1), np.ones(m) / m, "valid").max())
    x = x * 10 ** (loud / 20) / e
    x = limit(x, ceil)
    e = np.sqrt(np.convolve((x ** 2).mean(1), np.ones(m) / m, "valid").max())
    n = int(tail * SR); x[-n:] *= (np.linspace(1, 0, n) ** 2)[:, None]
    end = np.flatnonzero(np.abs(x).max(1) > .0015)[-1] + 1
    x = x[:end]
    k = min(256, len(x)); x[-k:] *= np.linspace(1, 0, k)[:, None]
    write(name, x)
    print(f"{name:10} {len(x) / SR:.2f} s, loudest 100 ms {20 * np.log10(e):.1f} dB")
def write(name, x):
    ch = 1 if name.rstrip("0123456789") in ("punch", "car", "glass", "crash", "wall", "step", "blast") else 2  # those come from somewhere; the rest is round you
    if ch == 1: x = np.clip(x.mean(1, keepdims=True) * 1.12, -.97, .97)
    with wave.open(str(OUT / (name + ".wav")), "wb") as w:
        w.setnchannels(ch), w.setsampwidth(2), w.setframerate(SR)
        w.writeframes((x * 32767).round().astype("<i2").tobytes())


ROCK = ["bfh1_rock_breaking_01", "bfh1_rock_breaking_02", "bfh1_rock_breaking_03", "bfh1_breaking_02", "bfh1_breaking_03"]
FALL = ["bfh1_rock_falling_01", "bfh1_rock_falling_02", "bfh1_rock_falling_03", "bfh1_rock_falling_04", "bfh1_rock_falling_05", "bfh1_rock_falling_08", "bfh1_rock_falling_09", "stones_01", "stones_02", "stones_03", "stones_04", "sfx100v2_stones_01", "sfx100v2_stones_02", "sfx100v2_stones_03"]
MINE = [f"impactMining_00{i}" for i in range(5)]
SHEET = ["metal_sheet_02", "metal_sheet_03", "metal_sheet_05", "metal_sheet_06", "bfh1_metal_falling_01", "bfh1_metal_falling_02"]
GLASS = [f"bfh1_glass_breaking_0{i}" for i in (1, 2, 3, 5)]
GFALL = [f"bfh1_glass_falling_0{i}" for i in (1, 2, 3, 4)]
street, alley, big = outside(.7, 1, 5000), outside(.35, 2, 6000), outside(1.1, 3, 3500)  # short: an echo gets in the way


def weight(m, k, secs, r=.5):  # what you feel more than hear: the low end of real blows, slowed down, short and tight
    m.one(0, "slam_02", r, 1.6 * k, low=190, d=secs), m.one(0, "impactMining_002", r + .08, 1.2 * k, low=220, d=secs)
    m.one(.003, "impactSoft_heavy_001", r, 1.0 * k, low=260, d=secs), m.one(.005, "gren_strong_explosion1", r + .15, .7 * k, low=240, d=secs * 1.3)


def ground(m, k=1.):  # the blow and the ground giving way: shared by a landing and a wall
    r = m.r
    m.one(0, "slam_02", .62, 1.5 * k, low=900), m.one(0, r.choice(MINE), .8, 1.15 * k)
    m.one(.002, r.choice(["shot_01", "shot_02"]), .5, .55 * k, low=6500, high=250, d=.09)
    m.one(.004, "bfh1_rock_breaking_01", .42, 1.25 * k, high=70), m.one(.012, "bfh1_breaking_03", .36, .95 * k, high=70)
    m.one(.03, "bfh1_rock_breaking_03", .33, .8 * k, p=-.6), m.one(.045, "bfh1_breaking_02", .4, .8 * k, p=.6)


for v in range(3):  # ---- landing: both feet or both fists into the street
    m = Mix(4.2, 10 + v)
    ground(m)
    m.one(0, "rocket_strong_explosion", 1.0 + .07 * v, 1.35, low=2600, d=.28)
    m.one(.01, "explosionCrunch_002", .72, .75, d=.3)
    m.one(.05, "gren_strong_explosion1", .7, .5, low=1800, d=.3)
    for i in range(7): m.one(.02 + .32 * m.r.random() ** 1.6, m.r.choice(ROCK), m.r.uniform(.28, .5), m.r.uniform(.35, .8), high=70, p=m.r.uniform(-.8, .8))
    m.rain(FALL, 30, .2, 1.8, (1.2, 3.4), (.3, .75), (.10, .30))
    m.one(.004, "gibs_explosion", .8, .5, high=900, d=.22), m.one(.01, "bfh1_breaking_01", .75, .5, high=500, p=.5), m.one(.03, "bfh1_breaking_01", .62, .45, high=500, p=-.5)
    m.rain(["stones_03", "sfx100v2_stones_01", "sfx100v2_stones_02", "bfh1_rock_falling_09", "bfh1_rock_falling_05"], 18, .15, 1.8, (1.2, 3.4), (.8, 1.25), (.06, .18), high=700)  # gravel
    m.one(.06, "sfx100v2_air_01", .34, .42, low=2600, high=120, a=.06, d=.35)  # dust pushed away
    weight(m, 2.2, .30, .46)
    save(f"land{v + 1}", wet(drive(m.x, .22), street, .10), -6, body=8)

for v in range(2):  # ---- a wall
    m = Mix(2.2, 30 + v)
    ground(m, .9)
    m.one(.004, "gibs_explosion", .9, .4, high=900, d=.15), m.one(.01, "bfh1_breaking_01", .8, .45, high=500)
    weight(m, 1.1, .2, .55)
    m.rain(FALL, 16, .12, 1.1, (1.4, 3.0), (.4, .85), (.14, .42))
    save(f"wall{v + 1}", wet(drive(m.x, .22), alley, .08), -7.5, body=5)

for v in range(4):  # ---- a fist into a body: the weight, the slap, something cracking
    m = Mix(.95, 50 + v)
    m.one(0, f"impactPunch_heavy_00{v}", 1.15, .7, high=60), m.one(.001, ["impactPunch_medium_000", "impactPunch_medium_001", "impactPunch_medium_003", "impactPunch_medium_004"][v], 1.25, .75)
    m.one(.002, ["bfh1_hit_08", "bfh1_hit_06", "sfx100v2_hit_01", "bfh1_hit_08"][v], [.8, .72, .8, .68][v], 1.25)
    m.one(.001, ["sfx100v2_hit_01", "hit_04", "bfh1_hit_06", "hit_03"][v], [1.0, 1.1, .95, .85][v], .75)
    m.one(0, ["shot_02", "bfh1_hit_01", "shot_02", "bfh1_hit_01"][v], [.8, .75, .7, .85][v], .52, low=7500, d=.05)
    weight(m, .75, .09, .72)
    m.top(.03, ["bfh1_wood_breaking_04", "bfh1_breaking_02", "bfh1_wood_breaking_03", "bfh1_breaking_03"][v], .7, .32, d=.12, low=4200, high=250)
    m.one(0, "gibs_explosion", 1.1, .2, high=1500, d=.05), m.one(.0, "whoosh-fast-hard", 1.25, .25, d=.1)
    save(f"punch{v + 1}", wet(drive(m.x, .3), alley, .04), -7.5, body=4, edge=7)

for v in range(3):  # ---- a fist into a car: a panel caving in, dull, nothing rings
    m = Mix(1.3, 70 + v)
    m.one(0, "metal_slam_01", [.62, .56, .68][v], 1.25, low=2600), m.one(0, "slam_02", .95, .8, low=900)
    m.one(.002, ["slam_06", "slam_07", "slam_03"][v], .72, 1.0, low=4200), m.one(.003, f"Bang on Shelf {[2, 3, 4][v]}", .8, .75, low=2600)
    weight(m, .7, .13, .62)
    m.one(.006, SHEET[v], .45, .62, low=2400, high=90, d=.16), m.one(.03, SHEET[(v + 3) % 6], .4, .5, low=2000, high=90, d=.2)
    m.one(.001, "bfh1_metal_hit_05", .7, .7, low=3000), m.one(0, "shot_02", .7, .35, high=300, low=7000, d=.05), m.one(.05, ["bfh1_misc_03", "bfh1_misc_01", "bfh1_misc_07"][v], .5, .3, low=3500)
    save(f"car{v + 1}", wet(drive(m.x, .3), alley, .05), -7, body=1, edge=5)

for v in range(3):  # ---- its windows
    m = Mix(1.5, 90 + v)
    m.one(0, GLASS[v], .82, 1.0, high=200), m.one(.012, GLASS[(v + 1) % 4], .66, .8, high=200, p=.4), m.one(.02, "bfh1_breaking_01", .7, .45, p=-.4)
    m.rain(GFALL, 9, .08, .85, (1.5, 2.5), (.7, 1.1), (.2, .5), high=400)
    save(f"glass{v + 1}", wet(drive(m.x, .5), alley, .04), -13)

for v in range(2):  # ---- something runs into something, or comes down on the road
    m = Mix(2.0, 110 + v)
    m.one(0, "metal_slam_01", .45, 1.4, low=3000), m.one(0, "slam_02", .6, 1.2, low=900), m.one(.004, "Bang on Shelf 1", .62, .9)
    for i in range(8): m.one(.01 + .3 * m.r.random() ** 1.5, m.r.choice(SHEET), m.r.uniform(.34, .6), m.r.uniform(.35, .75), low=3800, high=80, p=m.r.uniform(-.7, .7), d=.25)
    m.one(.03, GLASS[v], .7, .35, high=300), m.rain(GFALL + ["metal_falling_01", "bfh1_metal_falling_02"], 11, .2, 1.3, (1.5, 2.6), (.6, .95), (.08, .25), high=300)
    save(f"crash{v + 1}", wet(drive(m.x, .25), street, .08), -7, body=0, edge=3)

for v in range(2):  # ---- a plane or a car blowing up: the crack, the fireball, its roll through the city, pieces coming down
    m = Mix(5.4, 130 + v)
    m.one(0, "shot_01", .42, .8, low=7000, high=100, d=.12), m.one(0, "slam_03", .55, 1.0, low=1500), m.one(.002, "gibs_explosion", .6, .55, high=600, d=.3)
    m.one(0, "rocket_strong_explosion", .84 + .08 * v, 1.5, low=7000), m.one(.004, "gren_strong_explosion1", .72 + .07 * v, 1.7)
    m.one(.015, "explosionCrunch_002", .55, 1.0), m.one(.03, "explosionCrunch_001", .7 + .1 * v, .7, d=.9), m.one(.02, "explosion", .5, .6)
    weight(m, 1.6, .5, .42), m.one(.05, "thunder", 1.0, .7, low=600, a=.04, d=.7)
    m.one(.08, "sfx100v2_air_01", .3, .5, low=1800, high=90, a=.1, d=.9)
    m.rain(SHEET + ["metal_falling_01"] + FALL[:6], 26, .5, 3.6, (1.6, 2.8), (.35, .8), (.08, .28), low=5000)
    save(f"blast{v + 1}", wet(drive(m.x, .2), big, .09), -6, body=4, edge=6)

for v in range(2):  # ---- a thunderclap from two hands
    m = Mix(3.2, 150 + v)
    m.one(0, "shot_01", .62 + .08 * v, 1.3, high=120, d=.14), m.one(.001, "shot_02", .5, 1.1, d=.12), m.one(0, "slam_03", .9, .8), m.one(.001, "sfx100v2_hit_01", .7, .9), m.one(0, "gibs_explosion", .9, .4, high=1200, d=.08)
    m.one(.008, "gren_strong_explosion1", 1.1, 1.0, low=5000, d=.3), m.one(.008, "rocket_strong_explosion", 1.4, .6, low=3000, d=.25), m.one(.02, "thunder", 1.5 - .15 * v, 1.0, low=900, a=.015, d=.3), weight(m, 1.2, .22, .55)
    m.one(.01, "whoosh-slow-hard", .7, .5, low=4500, d=.6), m.one(.03, "sfx100v2_air_01", .5, .4, low=5000, a=.02, d=.4)
    save(f"clap{v + 1}", wet(drive(m.x, .25), big, .10), -6.5, body=6, edge=7)

for v in range(3):  # ---- a burst of speed, going past
    m = Mix(1.7, 170 + v)
    m.top(.34, ["whoosh-slow-hard", "whoosh-medium-hard", "whoosh-slow-medium"][v], [.95, .7, 1.0][v], 1.0), m.top(.40, "whoosh-slow-hard", [.6, .65, .55][v], .7, low=1800)
    m.top(.38, "sfx100v2_air_01", .7, .3, low=8000, d=.5), m.one(.18, "thunder", 1.5, .7, low=320, a=.16, d=.25)
    save(f"whoosh{v + 1}", wet(m.x, alley, .04), -9, body=6)

for v in range(2):  # ---- the sound barrier: two blows of air close together, nearly all bass, and it rolls away
    m = Mix(2.9, 240 + v)
    for at, k in ((0, 1.), (.085 + .02 * v, .85)):
        m.one(at, "slam_02", .42, 1.8 * k, low=300, d=.28), m.one(at, "gren_strong_explosion1", .5, 1.4 * k, low=700, d=.35)
        m.one(at, "rocket_strong_explosion", .62 + .05 * v, 1.2 * k, low=1500, d=.24), m.one(at, "impactSoft_heavy_001", .42, 1.2 * k, low=220, d=.3)
        m.one(at, ["shot_01", "shot_02"][v], .45, .5 * k, low=4200, high=200, d=.07)
    m.one(.05, "thunder", .8, 1.5, low=260, a=.05, d=.75), m.one(.12, "sfx100v2_air_01", .34, .5, low=1900, high=90, a=.08, d=.6)
    save(f"boom{v + 1}", wet(drive(m.x, .2), big, .05), -6, body=9)

m = Mix(2.2, 190)  # ---- take-off: air, no bang
m.top(.3, "whoosh-slow-hard", .8, 1.0), m.top(.42, "whoosh-slow-hard", .5, .9, low=1500), m.top(.32, "sfx100v2_air_01", .6, .4, low=7000, d=.6), m.one(.1, "thunder", 1.4, 1.0, low=320, a=.18, d=.3)
save("takeoff", wet(m.x, street, .05), -9.5, body=6)

for v in range(2):  # ---- coming down on your toes
    m = Mix(.7, 200 + v)
    m.one(0, f"footstep_concrete_00{v}", .82, 1.0), m.one(.028, f"footstep_concrete_00{v + 2}", .9, .7), m.one(0, "impactPunch_medium_002", 1.1, .35), m.one(0, "paper_02", .8, .1)
    save(f"step{v + 1}", wet(drive(m.x, .5), alley, .03), -12, body=2)


# ---- what goes on: loops, without a seam
def loop(x, over=1.5):
    n = int(over * SR); a = np.sqrt(np.linspace(0, 1, n))[:, None]
    y = x[n:].copy(); y[-n:] = y[-n:] * a[::-1] + x[:n] * a
    return y
def air(secs, bands, seed):  # moving air: every band swells and drops by itself, left and right nearly apart
    r = np.random.default_rng(seed); n = int((secs + 1.5) * SR); out = np.zeros((n, 2)); t = np.arange(n) / SR
    both = r.standard_normal((n, 1))
    for f0, f1, k, hz, deep in bands:
        w = .45 * both + r.standard_normal((n, 2))
        w = lo(hi(w, f0, 1), f1, 1); w /= w.std()
        for c in range(2):
            m = int((secs + 1.5) * hz) + 4
            g = np.interp(t * hz, np.arange(m), r.standard_normal(m)); g = np.convolve(g, np.hanning(int(SR / hz * .6)) / np.hanning(int(SR / hz * .6)).sum(), "same")
            out[:, c] += w[:, c] * k * np.exp(deep * g)
    return loop(out)
def save_loop(name, x, loud):
    x = x * 10 ** (loud / 20) / np.sqrt((x ** 2).mean()); x = np.tanh(x * 1.05) / 1.05
    write(name, np.clip(x, -.95, .95)); print(f"{name:10} {len(x) / SR:.2f} s loop, seam {np.abs(x[0] - x[-1]).max():.3f}, peak {np.abs(x).max():.2f}")
save_loop("wind", air(9, [(60, 260, .8, 1.6, .35), (260, 900, 1.0, 2.3, .45), (900, 2600, .38, 3.5, .55), (2600, 7000, .10, 5, .6)], 300), -14)
save_loop("rush", air(9, [(35, 120, 1.1, 2.5, .3), (120, 420, 1.2, 4, .35), (420, 1400, .62, 7, .4), (1400, 5000, .22, 11, .45), (5000, 11000, .05, 13, .5)], 301), -14.5)
b = air(4, [(70, 240, .7, 9, .3), (240, 900, .45, 14, .4), (1500, 4200, .55, 23, .6), (4200, 9500, .5, 31, .8)], 302)  # the beams: a torch's roar with burning in it
fire = speed(rec("fire_loop"), 1.7); fire = np.tile(fire, (int(np.ceil((len(b)) / len(fire))) + 1, 1))[:len(b)]
save_loop("laser", b / b.std() + .5 * hi(fire, 200) / fire.std(), -18)
with open(OUT / "used.txt", "w") as f: f.writelines(f"{p.relative_to(SRC).as_posix()}\n" for p in sorted(USED.values()))
