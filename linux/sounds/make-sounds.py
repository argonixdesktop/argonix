#!/usr/bin/python3 -I
# make-sounds.py - the sounds of Argonix, every one computed here, nothing is recorded or taken from elsewhere
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# make-sounds.py DIRECTORY writes the alert sounds a person can choose from there, and what the system itself plays to Effects
import array, math, multiprocessing, os, random, sys, wave

RATE = 48000
TAU = 2 * math.pi

def silence(seconds): return [0.0] * int(seconds * RATE)

def mix(into, sound, at=0.0, gain=1.0):
    start = int(at * RATE)
    if len(into) < start + len(sound): into.extend([0.0] * (start + len(sound) - len(into)))
    for i, v in enumerate(sound): into[start + i] += v * gain
    return into

def tone(freq, seconds, partials=((1, 1, 1),), decay=.2, attack=.003, bend=0.0, bend_time=.03, wobble=0.0, wobble_rate=5.0):
    """Partials are (ratio, loudness, how long it rings beside the first). bend is how far off, in octaves, it starts."""
    out, n = silence(seconds), int(seconds * RATE)
    for ratio, loud, ring in partials:
        phase, step, fall, level = 0.0, TAU * freq * ratio / RATE, math.exp(-1 / (decay * ring * RATE)), loud
        if freq * ratio > RATE * .42: continue
        for i in range(n):
            t = i / RATE
            off = bend * math.exp(-t / bend_time) if bend else 0
            if wobble: off += wobble * math.sin(TAU * wobble_rate * t)
            phase += step * (2 ** off if off else 1)
            out[i] += level * math.sin(phase) * (t / attack if t < attack else 1)
            level *= fall
    return out

def noise(seconds, seed):
    r = random.Random(seed)
    return [r.uniform(-1, 1) for _ in range(int(seconds * RATE))]

def band(sound, centre, q):
    """A resonant filter, centre may be a function of the time."""
    low = mid = 0.0
    out = []
    for i, v in enumerate(sound):
        f = centre(i / RATE) if callable(centre) else centre
        k = 2 * math.sin(math.pi * min(f, RATE / 7) / RATE)
        low += k * mid
        mid += k * (v - low - mid / q)
        out.append(mid / q)
    return out

def shape(sound, curve): return [v * curve(i / RATE) for i, v in enumerate(sound)]
def swell(up, hold, down): return lambda t: math.sin(min(1, t / up) * math.pi / 2) ** 2 * (1 if t < up + hold else math.exp(-(t - up - hold) / down))

def room(sound, wet=.18, size=1.0, tail=.5):
    """A small, soft room: four combs and two all-passes, darker with every reflection."""
    dry = sound + silence(tail)
    total = [0.0] * len(dry)
    for d, g in ((.0297, .77), (.0371, .74), (.0411, .72), (.0437, .70)):
        n = int(d * size * RATE); line, dull, p = [0.0] * n, 0.0, 0
        for i, v in enumerate(dry):
            o = line[p]; dull += .45 * (o - dull); line[p] = v + dull * g; p = (p + 1) % n; total[i] += o
    for d in (.005, .0017):
        n = int(d * RATE); line, p = [0.0] * n, 0
        for i, v in enumerate(total):
            o = line[p]; line[p] = v + o * .6; total[i] = o - v * .6; p = (p + 1) % n
    return [a + b * wet * .35 for a, b in zip(dry, total)]

def pluck(freq, seconds, seed, dull=.5, ring=.996):
    n = int(RATE / freq); line = band(band(noise(n / RATE + .001, seed), 900, .7), 900, .7)[:n]; middle = sum(line) / n; line = [v - middle for v in line]; out, p = [], 0
    for _ in range(int(seconds * RATE)):
        v = line[p]; q = (p + 1) % n; line[p] = ring * (v * (1 - dull) + line[q] * dull); p = q; out.append(v)
    return out

def grains(seconds, count, seed, low, high, thin=.0035):
    """Paper: many short crackles, thinning out towards the end."""
    r, out = random.Random(seed), silence(seconds)
    for k in range(count):
        at = seconds * .92 * r.random() ** 1.25; long = thin * r.uniform(.5, 3)
        mix(out, shape(band(noise(long * 5, seed * 1000 + k), r.uniform(low, high), 1.6), lambda t: math.exp(-t / long)), at, r.uniform(.15, 1) * (1 - .6 * at / seconds))
    return out

BELL = ((1, 1, 1), (2.0, .42, .62), (3.01, .2, .4), (4.17, .13, .25), (5.43, .06, .18))
GLASS = ((1, 1, 1), (2.32, .3, .55), (4.25, .16, .3), (6.63, .06, .18))
WOOD = ((1, 1, 1), (3.93, .22, .22), (9.2, .05, .1))
SOFT = ((1, 1, 1), (2, .16, .6), (3, .05, .4))

# ---- alerts, the first is the usual one

def nudge(): return room(mix(tone(392, .5, SOFT, .11, .002, .22, .018), tone(784, .2, decay=.03), 0, .12), .14, .8, .25)
def droplet():
    s = tone(760, .35, SOFT, .055, .002, -.75, .028)
    return room(mix(s, tone(1180, .3, decay=.04, bend=-.6, bend_time=.02), .085, .45), .3, .9, .45)
def bubble():
    s = []
    for k, (f, at) in enumerate(((430, 0), (610, .075), (880, .14))): mix(s, tone(f, .16, SOFT, .032, .002, -.6, .022), at, .75 + .12 * k)
    return room(s, .16, .7, .25)
def chime(): return room(mix(tone(1046.5, 1.3, BELL, .34), tone(1568, 1.1, BELL, .28), .09, .55), .22)
def crystal(): return room(mix(tone(1864.7, 1.3, GLASS, .42), tone(1868.5, 1.3, GLASS, .4), 0, .5), .24)
def marimba(): return room(mix(tone(392, .6, WOOD, .13, .001), tone(523.25, .7, WOOD, .15, .001), .1), .2, .9, .35)
def strum():
    s = []
    for k, f in enumerate((293.66, 440, 587.33)): mix(s, pluck(f, 1.0, 40 + k), .045 * k, .8)
    return room(shape(s, lambda t: math.exp(-t / .4)), .2)
def pebble():
    s = shape(band(noise(.12, 3), 1500, 4), lambda t: math.exp(-t / .012))
    return room(mix(mix(s, tone(840, .12, decay=.018), 0, .7), tone(1120, .1, decay=.014), .07, .4), .22, .7, .25)
def breeze():
    s = shape(band(noise(.9, 5), lambda t: 700 + 1500 * math.sin(min(1, t / .9) * math.pi), 2.2), swell(.28, .05, .16))
    for f in (587.33, 880): mix(s, shape(tone(f, .9, SOFT, 3, .2), swell(.25, .05, .17)), 0, .22)
    return room(s, .25)
def sonar():
    s, note = [], tone(987.77, .8, ((1, 1, 1), (2, .05, .3)), .16, .004)
    for k in range(3): mix(s, note, k * .24, .34 ** k)
    return room(s, .4, 1.4, .8)
def beacon():
    s, dot = [], shape(tone(880, .075, SOFT, 5, .006), lambda t: min(1, max(0, (.075 - t) / .008)))
    for at in (0, .115): mix(s, dot, at)
    return room(s, .1, .7, .2)
def hollow():
    s = shape(band(noise(.55, 9), 277, 30), swell(.05, .12, .1))
    return room(mix([v * 3 for v in s], shape(tone(277, .55, ((1, 1, 1), (3, .06, 1)), 3, .05), swell(.05, .12, .1)), 0, .7), .2, 1.1, .3)
def purr():
    s = tone(110, .7, tuple((k, 1 / k ** 1.15, 1) for k in range(1, 12)), 4, .02)
    return room(shape(s, lambda t: (.5 + .5 * math.sin(TAU * 26 * t - 1.5)) ** 1.6 * swell(.08, .3, .09)(t)), .08, .8, .2)
def herald():
    s, horn = [], tuple((k, 1 / k ** 1.5, 1 / k ** .3) for k in range(1, 8))
    for f, at, long in ((392, 0, .1), (523.25, .11, .1), (659.25, .22, .34)): mix(s, shape(tone(f, long + .3, horn, 3, .012, wobble=.004), swell(.012, long, .07)), at, .7)
    return room(s, .24, 1.1, .5)
def deep(): return room(mix(tone(98, .5, ((1, 1, 1), (2, .8, .8), (3, .5, .6), (4, .25, .5)), .13, .002, .35, .02), tone(196, .3, SOFT, .06), .0, .2), .1, .8, .25)

ALERTS = {'Nudge': (nudge, .5), 'Beacon': (beacon, .3), 'Breeze': (breeze, .42), 'Bubble': (bubble, .42), 'Chime': (chime, .36), 'Crystal': (crystal, .3),
          'Deep': (deep, .62), 'Droplet': (droplet, .45), 'Herald': (herald, .36), 'Hollow': (hollow, .5), 'Marimba': (marimba, .5), 'Pebble': (pebble, .5),
          'Purr': (purr, .5), 'Sonar': (sonar, .4), 'Strum': (strum, .45)}

# ---- what the system plays by itself

def notification(): return room(mix(tone(1318.5, .9, GLASS, .17), tone(1760, .9, GLASS, .24), .1, .8), .24, 1, .5)
def received():
    s = []
    for f, at in ((783.99, 0), (1174.66, .085), (1567.98, .17)): mix(s, tone(f, .9, BELL, .2), at, .7)
    return room(s, .25, 1.1, .5)
def sent():
    s = band(noise(.62, 21), lambda t: 420 * 9 ** min(1, t / .5), 1.8)
    return room(shape(s, lambda t: math.sin(min(1, t / .3) * math.pi / 2) ** 2 * math.exp(-max(0, t - .3) / .07)), .22, 1.2, .35)
def reminder():
    s = []
    for f, at in ((880, 0), (1108.73, .13), (1318.5, .26), (880, .9), (1108.73, 1.03), (1318.5, 1.16)): mix(s, tone(f, .8, BELL, .2), at, .6 if at < .9 else .45)
    return room(s, .22, 1, .5)
def trash(): return room(mix(grains(.24, 34, 31, 900, 4200), shape(band(noise(.1, 32), 260, 1.5), lambda t: math.exp(-t / .02)), .17, 1.3), .1, .7, .15)
def empty(): return room(mix(grains(.75, 130, 33, 700, 5200, .005), grains(.35, 40, 34, 400, 2000, .008), .05, .8), .12, .8, .2)
def shutter():
    click = lambda seed, f: shape(band(noise(.05, seed), f, 2.4), lambda t: math.exp(-t / .0065))
    s = mix([], click(41, 3100)); mix(s, click(42, 1500), .012, .8); mix(s, click(43, 2500), .085, .9); mix(s, click(44, 1100), .097, .8)
    return room(mix(s, shape(band(noise(.07, 45), 4800, 1.2), lambda t: math.sin(math.pi * min(1, t / .07))), .02, .2), .12, .6, .12)
def tick(): return tone(660, .12, ((1, 1, 1), (2.7, .25, .4)), .016, .001, .25, .006)
def power(): return room(mix(tone(523.25, .5, SOFT, .12), tone(783.99, .7, SOFT, .19), .11), .22, 1, .4)
def startup():
    """One wide chord that opens up and rings out."""
    s = []
    for k, (f, loud) in enumerate(((73.42, .75), (146.83, .8), (220, .55), (293.66, .5), (369.99, .42), (440, .3), (659.25, .17), (880, .08))):
        for side in (-.0016, .0016):
            mix(s, shape(tone(f * (1 + side), 3.2, ((1, 1, 1), (2, .3, .7), (3, .13, .5), (4, .05, .4)), .95 - .05 * k, .02 + .012 * k), lambda t: min(1, (3.2 - t) / .4)), 0, loud * .5)
    return room(s, .3, 1.5, 1.0)

EFFECTS = {'Notification': (notification, .34), 'Mail Received': (received, .34), 'Mail Sent': (sent, .4), 'Reminder': (reminder, .4), 'Move to Trash': (trash, .4),
           'Empty Trash': (empty, .45), 'Screenshot': (shutter, .5), 'Volume': (tick, .4), 'Power': (power, .4), 'Startup': (startup, .5)}

def write(job):
    path, make, loud = job
    s = make()
    peak = max(map(abs, s))
    while s and abs(s[-1]) < peak / 1500: s.pop()
    fade = min(len(s), int(.012 * RATE))
    for i in range(fade): s[len(s) - 1 - i] *= i / fade
    data = array.array('h', (round(v / peak * loud * 32767) for v in s))
    if sys.byteorder == 'big': data.byteswap()
    with wave.open(path, 'wb') as f: f.setnchannels(1); f.setsampwidth(2); f.setframerate(RATE); f.writeframes(data.tobytes())

if __name__ == '__main__':
    top = sys.argv[1]
    os.makedirs(top + '/Effects', exist_ok=True)
    jobs = [(f'{top}/{n}.wav', *v) for n, v in ALERTS.items()] + [(f'{top}/Effects/{n}.wav', *v) for n, v in EFFECTS.items()]
    with multiprocessing.get_context('fork').Pool(min(8, os.cpu_count() or 1)) as p: p.map(write, jobs, 1)
