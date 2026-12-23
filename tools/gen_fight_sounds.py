"""Makes the sounds of Superhuman's blows (src/sounds): a fist on a body, a fist on a car (metal1 and 2, by their old name), a thunderclap, and the ground
   breaking under a slam. Only knocks, cracks, grit and falling stones, never a held note: a note sounds like a synthesizer.
   The desktop app uses the same files.
   python tools/gen_fight_sounds.py [folder]"""
import sys, wave
from pathlib import Path
import numpy as np

SR = 32000
OUT = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "src" / "sounds"
OUT.mkdir(parents=True, exist_ok=True)


def band(n, lo, hi, rng, slope=2):
    """Noise between two frequencies, about as loud whatever they are."""
    m = max(n, 4096)
    f = np.maximum(np.fft.rfftfreq(m, 1 / SR), 1)
    g = 1 / np.sqrt((1 + (lo / f) ** (2 * slope)) * (1 + (f / hi) ** (2 * slope)))
    s = np.fft.irfft(np.fft.rfft(rng.standard_normal(m)) * g, m)
    return (s / np.sqrt(np.mean(s ** 2)))[:n]


def burst(n, at, lo, hi, attack, fall, rng):
    """A knock: noise that is there at once and dies away."""
    x = np.arange(n) / SR - at
    return np.where(x >= 0, np.minimum(1, np.maximum(x, 0) / attack) * np.exp(-np.maximum(x, 0) / fall), 0) * band(n, lo, hi, rng)


def add(out, at, piece, k):
    i = int(at * SR)
    m = min(len(piece), len(out) - i)
    if m > 0:
        out[i:i + m] += piece[:m] * k


def crack(rng, sharp=1.0):
    """Something moving faster than sound: a pressure jump, its drop, and the air tearing."""
    n = int(.03 * SR)
    x = np.arange(n) / SR
    wide = .0009 / sharp
    jump = np.where(x < wide, 1 - 2 * x / wide, 0)
    return 1.6 * jump + .55 * band(n, 1800, 12000, rng, 1) * np.exp(-x / .0045)


def stone(rng, size):
    """One piece of concrete knocking on another. size 0 (gravel) to 1 (a slab)."""
    low = 2600 * (170 / 2600) ** size * rng.uniform(.8, 1.25)
    fall = .0035 + .024 * size
    n = int(fall * 7 * SR)
    x = np.arange(n) / SR
    s = np.zeros(n)
    for j, r in enumerate([1, 1.47, 2.09, 2.56, 3.39, 4.08]):  # a lump's own knocks: no two in tune, all gone at once
        s += np.sin(2 * np.pi * min(low * r * rng.uniform(.93, 1.07), 14000) * x + rng.uniform(0, 6.28)) * np.exp(-x / (fall / (1 + .35 * j))) / (1 + .4 * j)
    return .45 * s * np.minimum(1, x / .0003) + .9 * band(n, low * 1.2, min(low * 9, 13000), rng, 1) * np.exp(-x / (fall * .45))


def snap(rng):
    """Concrete splitting."""
    n = int(.05 * SR)
    x = np.arange(n) / SR
    f = rng.uniform(700, 2600)
    return band(n, f, f * 5, rng, 1) * np.exp(-x / rng.uniform(.0025, .009)) + .5 * band(n, f * .35, f, rng) * np.exp(-x / .012)


def give(rng):
    """Something thick giving way: like snap, but dull."""
    n = int(.07 * SR)
    x = np.arange(n) / SR
    f = rng.uniform(180, 750)
    return band(n, f, f * 2.6, rng) * np.exp(-x / rng.uniform(.005, .016)) * np.minimum(1, x / .0008)


def street(x, rng, long_, k):
    """The same sound coming back off the houses."""
    n = int(long_ * 4 * SR)
    y = np.arange(n) / SR
    room = band(n, 250, 3800, rng, 1) * np.exp(-y / long_) * np.minimum(1, y / .012)
    room /= np.sqrt(np.sum(room ** 2))
    m = len(x) + n
    return x + k * np.fft.irfft(np.fft.rfft(x, m) * np.fft.rfft(room, m), m)[:len(x)]


def save(name, x, peak, hard):
    x = np.tanh(x / np.max(np.abs(x)) * hard) / np.tanh(hard) * peak
    end = int(.04 * SR)
    x[-end:] *= np.linspace(1, 0, end) ** 2
    with wave.open(str(OUT / name), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(SR)
        w.writeframes((x * 32767).astype("<i2").tobytes())
    print(name, (OUT / name).stat().st_size)


for v in range(3):  # a fist faster than sound into a body: the crack, the slap of skin, the weight behind it, a bone or two
    rng = np.random.default_rng(100 + v)
    n = int(.62 * SR)
    x = np.zeros(n)
    add(x, 0, crack(rng, 1.1 - .15 * v), 2.0)
    x += .85 * burst(n, .0012, 900, 4200, .0004, .011, rng) + .5 * burst(n, .0065, 700, 3000, .0008, .016, rng)
    x += 1.15 * burst(n, .001, 95, 330, .0018, .036, rng) + .75 * burst(n, .002, 300, 900, .001, .022, rng)
    for _ in range(5 + v):
        add(x, .008 + .055 * rng.random() ** 1.3, snap(rng), rng.uniform(.18, .5))
    x += .1 * burst(n, .015, 1200, 6500, .02, .07, rng)  # the air it dragged along
    save(f"punch{v + 1}.wav", street(x, rng, .085, .25), .93, 2.1)

for v in range(2):  # into a car, a plane, a boat: a heavy blow that caves it in. not like metal, so nothing rings and nothing rattles
    rng = np.random.default_rng(210 + v)
    n = int(.8 * SR)
    x = np.zeros(n)
    add(x, 0, crack(rng, .8), 1.1)
    x += 1.45 * burst(n, .001, 80, 300, .002, .055, rng) + 1.0 * burst(n, .0015, 260, 850, .001, .038, rng) + .35 * burst(n, .001, 900, 2600, .0006, .012, rng)
    for _ in range(26 + 6 * v):  # it gives way: dry breaks, most of them at once
        add(x, .004 + .17 * rng.random() ** 1.9, give(rng), rng.uniform(.15, .6))
    x += .5 * burst(n, .03, 120, 520, .012, .075, rng)  # and what is behind it is pushed in
    save(f"metal{v + 1}.wav", street(x, rng, .09, .25), .93, 2.2)

rng = np.random.default_rng(300)  # a thunderclap: two hands, then the blast of air rolling off
n = int(1.8 * SR)
x = np.zeros(n)
add(x, 0, crack(rng, .8), 1.8), add(x, .003, crack(rng, 1), 1.1)
x += 1.0 * burst(n, .001, 500, 5000, .0005, .02, rng) + 1.1 * burst(n, .002, 70, 420, .003, .11, rng)
t = np.arange(n) / SR
x += .5 * burst(n, .02, 60, 700, .05, .42, rng) * (1 + .7 * np.interp(t, np.arange(0, 2, .06), rng.uniform(-1, 1, 34)))
save("clap.wav", street(x, rng, .22, .5), .93, 1.9)

rng = np.random.default_rng(401)  # the ground breaking: the blow, slabs splitting, then rubble coming down and settling
n = int(2.9 * SR)
t = np.arange(n) / SR
x = np.zeros(n)
add(x, 0, crack(rng, .7), 1.2)
x += 1.5 * burst(n, .001, 38, 130, .003, .13, rng) + 1.25 * burst(n, .001, 60, 240, .002, .085, rng) + 1.2 * burst(n, .001, 250, 1500, .001, .05, rng) + .8 * burst(n, .002, 1500, 7000, .001, .024, rng)
for _ in range(34):  # splitting, most of it at once
    add(x, .004 + .42 * rng.random() ** 2.2, snap(rng), rng.uniform(.25, 1.1))
for _ in range(9):
    add(x, .03 + .4 * rng.random(), stone(rng, rng.uniform(.75, 1)), rng.uniform(.5, .95))
grit = np.zeros(n)  # grinding: thousands of grains against each other
hits = np.flatnonzero(rng.random(n) < (3800 * np.exp(-t / .3) + 700 * np.exp(-t / .8)) / SR)
grit[hits] = rng.pareto(2.2, len(hits)).clip(0, 8) * rng.choice([-1, 1], len(hits))
f = np.maximum(np.fft.rfftfreq(n, 1 / SR), 1)
grit = np.fft.irfft(np.fft.rfft(grit) / np.sqrt((1 + (420 / f) ** 4) * (1 + (f / 4200) ** 3)), n)
x += grit / np.max(np.abs(grit)) * 1.5
x += .3 * burst(n, .03, 180, 1600, .06, .3, rng) * (1 + .8 * np.interp(t, np.arange(0, 3, .035), rng.uniform(-1, 1, 86)))
for _ in range(120):  # what flew up comes down, and bounces
    at, size = .22 + 1.75 * rng.beta(1.5, 3.2), rng.beta(1.2, 2.6)
    k, gap = rng.uniform(.14, .62) * (.45 + .75 * size), rng.uniform(.05, .13)
    for _ in range(rng.integers(1, 5)):
        add(x, at, stone(rng, size), k)
        at, gap, k = at + gap, gap * .6, k * .5
save("land.wav", street(x, rng, .16, .35), .94, 2.4)
