#!/usr/bin/env python3
"""Synthesises every sound effect the game plays (game/assets/sounds).

Everything is made here from noise, sines and filters: no samples, no
downloads, so the sounds are license-clean. The output is deterministic (each
file's random numbers are seeded from its name), 16-bit mono 44.1 kHz WAV.

Art direction: soft, warm and rounded (storybook overworld). Gentle attacks,
short tails, low-passed noise, every file normalised to about -3 dBFS peak;
loudness in game comes from the cue gains in sounds.cfg.

    python3 tools/sfx/make_sounds.py              # writes game/assets/sounds
    python3 tools/sfx/make_sounds.py --out DIR    # somewhere else
    python3 tools/sfx/make_sounds.py --table      # also print name/duration/peak

Needs numpy only.
"""

import argparse
import math
import os
import wave
import zlib

import numpy as np

SR = 44100
PEAK_DB = -3.0
TAU = 2.0 * math.pi

# ---------------------------------------------------------------------------
# Building blocks


def rng_for(name):
    return np.random.default_rng(zlib.crc32(name.encode("utf-8")))


def samples(dur):
    return max(1, int(round(dur * SR)))


def times(dur):
    return np.arange(samples(dur)) / SR


def place(dst, src, at):
    """Adds src into dst starting at `at` seconds (clipped to dst)."""
    i = int(at * SR)
    if i >= len(dst):
        return dst
    n = min(len(src), len(dst) - i)
    dst[i:i + n] += src[:n]
    return dst


def fft_filter(x, lo=None, hi=None, order=2, peaks=()):
    """Zero-phase filter in the frequency domain: Butterworth-like high-pass at
    `lo`, low-pass at `hi`, and optional resonant peaks [(freq, q, gain)]."""
    n = len(x)
    m = 1 << int(math.ceil(math.log2(2 * n + 1)))  # padded: no wrap-around
    spec = np.fft.rfft(x, m)
    f = np.fft.rfftfreq(m, 1.0 / SR)
    f[0] = 1e-3
    h = np.ones_like(f)
    if lo:
        h *= 1.0 / np.sqrt(1.0 + (lo / f) ** (2 * order))
    if hi:
        h *= 1.0 / np.sqrt(1.0 + (f / hi) ** (2 * order))
    if peaks:
        p = np.zeros_like(f)
        for fc, q, g in peaks:
            bw = fc / q
            p += g / (1.0 + ((f - fc) / bw) ** 2)
        h *= p
    return np.fft.irfft(spec * h, m)[:n]


def tv_bandpass(x, center, width, frame=1024):
    """Time-varying band-pass by overlap-add: center(t) and width(t) in Hz,
    given as arrays sampled per sample."""
    hop = frame // 2
    win = np.hanning(frame)
    pad = np.concatenate([x, np.zeros(frame)])
    out = np.zeros_like(pad)
    f = np.fft.rfftfreq(frame, 1.0 / SR)
    for s in range(0, len(x), hop):
        c = center[min(s + hop // 2, len(x) - 1)]
        w = width[min(s + hop // 2, len(x) - 1)]
        h = 1.0 / (1.0 + ((f - c) / (0.5 * w)) ** 2)
        seg = pad[s:s + frame] * win
        out[s:s + frame] += np.fft.irfft(np.fft.rfft(seg) * h, frame)
    return out[:len(x)]


def env(dur, attack, tau, hold=0.0):
    """Raised-cosine attack, optional hold, exponential decay with time constant tau."""
    t = times(dur)
    e = np.exp(-np.maximum(t - attack - hold, 0.0) / max(tau, 1e-4))
    if attack > 0:
        a = t < attack
        e[a] = 0.5 - 0.5 * np.cos(math.pi * t[a] / attack)
    return e


def bell_env(dur, peak=0.5, sharp=2.0):
    """Smooth rise and fall, peaking at peak*dur."""
    t = times(dur) / dur
    up = np.clip(t / peak, 0, 1)
    down = np.clip((1 - t) / (1 - peak), 0, 1)
    return (np.sin(0.5 * math.pi * np.minimum(up, down))) ** sharp


def noise(rng, dur):
    return rng.standard_normal(samples(dur))


def modes(dur, partials, rng=None, jitter=0.0, attack=0.0015):
    """Decaying sines [(freq, tau, amp)]: a struck resonant body."""
    t = times(dur)
    out = np.zeros_like(t)
    for f, tau, a in partials:
        if rng is not None and jitter:
            f *= 1.0 + rng.uniform(-jitter, jitter)
        ph = rng.uniform(0, TAU) if rng is not None else 0.0
        out += a * np.sin(TAU * f * t + ph) * np.exp(-t / tau)
    a = t < attack
    out[a] *= 0.5 - 0.5 * np.cos(math.pi * t[a] / attack)
    return out


def thump(dur, f0, tau, drop=0.5):
    """Soft low sine thump with a pitch drop."""
    t = times(dur)
    f = f0 * (1.0 - drop * (1.0 - np.exp(-t / 0.03)))
    ph = TAU * np.cumsum(f) / SR
    return np.sin(ph) * env(dur, 0.004, tau)


def grains(rng, dur, count, glen, lo, hi, spread=1.0, decay=0.5, ping=None):
    """Granular crunch: `count` tiny filtered noise ticks (or pitched pings
    [(fmin, fmax, tau)]) scattered over dur, denser and louder at the start."""
    out = np.zeros(samples(dur))
    for _ in range(count):
        at = (rng.random() ** 1.6) * dur * spread
        amp = math.exp(-at / max(dur * decay, 1e-3)) * rng.uniform(0.4, 1.0)
        if ping:
            f = rng.uniform(ping[0], ping[1])
            g = modes(glen, [(f, ping[2], 1.0), (f * 1.53, ping[2] * 0.6, 0.4)], rng, attack=0.0008)
        else:
            g = noise(rng, glen) * np.hanning(samples(glen))
        place(out, amp * g, at)
    return fft_filter(out, lo, hi)


def harmonic_voice(dur, f0, formants, nharm=24, tilt=1.0, floor=0.05, breath=0.0, rng=None, vib=(0.0, 0.0)):
    """Additive voice: harmonics of the f0 curve (array, Hz) shaped by formants
    [(freq, bandwidth, gain)], plus optional breath noise through the same formants."""
    t = times(dur)
    f0 = np.asarray(f0, dtype=float)
    if vib[1]:
        f0 = f0 * (1.0 + vib[1] * np.sin(TAU * vib[0] * t))
    phase = TAU * np.cumsum(f0) / SR
    out = np.zeros_like(t)

    def gain(f):
        g = np.full_like(f, floor)
        for fc, bw, a in formants:
            g += a / (1.0 + ((f - fc) / (0.5 * bw)) ** 2)
        return g

    for k in range(1, nharm + 1):
        fk = k * f0
        a = gain(fk) * k ** (-tilt) * (fk < 9000.0)
        out += a * np.sin(k * phase)
    if breath and rng is not None:
        b = fft_filter(noise(rng, dur), 200, 8000, peaks=[(fc, fc / bw * 0.7, a) for fc, bw, a in formants])
        out += breath * b / (np.max(np.abs(b)) + 1e-9) * np.max(np.abs(out))
    return out


def tone(dur, f, partials, tau, attack=0.003):
    """Pitched mallet / bell: partials [(ratio, amp, tau_scale)]."""
    t = times(dur)
    out = np.zeros_like(t)
    for r, a, ts in partials:
        out += a * np.sin(TAU * f * r * t) * np.exp(-t / (tau * ts))
    return out * env(dur, attack, 1e9)


def curve(dur, points):
    """Piecewise linear curve through [(time_fraction, value)]."""
    t = times(dur) / dur
    xs, ys = zip(*points)
    return np.interp(t, xs, ys)


def finish(x, lp=9000.0, hp=35.0, fade_in=0.002, tail_db=-34.0, peak_db=PEAK_DB):
    """Warm it (low-pass), remove rumble, fade in and out, trim the silent
    tail, normalise to peak_db."""
    x = fft_filter(np.asarray(x, dtype=float), hp, lp, order=2)
    peak = np.max(np.abs(x)) + 1e-12
    # Trim the tail once it stays below tail_db of the peak.
    above = np.nonzero(np.abs(x) > peak * 10 ** (tail_db / 20.0))[0]
    end = min(len(x), (above[-1] + samples(0.01)) if len(above) else len(x))
    x = x[:end]
    n_in = min(samples(fade_in), len(x) // 4)
    if n_in > 1:
        x[:n_in] *= 0.5 - 0.5 * np.cos(np.linspace(0, math.pi, n_in))
    n_out = min(samples(0.012), len(x) // 3)
    if n_out > 1:
        x[-n_out:] *= 0.5 + 0.5 * np.cos(np.linspace(0, math.pi, n_out))
    x *= 10 ** (peak_db / 20.0) / (np.max(np.abs(x)) + 1e-12)
    return x


# ---------------------------------------------------------------------------
# Materials

# noise: (low cut, high cut, attack s, decay tau s, amp)
# grains: (count, grain length s, low, high, amp) or None; ping: (fmin, fmax, tau) for pebbly clicks
# modes: [(freq, tau, amp)] resonant body
# thump: (freq, tau, amp) low body
MATERIALS = {
    "grass": dict(noise=(600, 3200, 0.008, 0.035, 0.7), grains=(18, 0.004, 1200, 4500, 0.45), modes=[],
                  thump=(85, 0.03, 0.25), lp=6500),
    "leaves": dict(noise=(900, 4500, 0.006, 0.04, 0.6), grains=(32, 0.003, 1800, 6000, 0.6), modes=[],
                   thump=(110, 0.02, 0.08), lp=7500),
    "plant": dict(noise=(800, 3800, 0.005, 0.025, 0.6), grains=(10, 0.003, 1500, 5000, 0.4),
                  modes=[(1150, 0.018, 0.25)], thump=(120, 0.015, 0.05), lp=7000),
    "dirt": dict(noise=(90, 1300, 0.004, 0.04, 0.8), grains=(9, 0.004, 400, 1800, 0.35), modes=[],
                 thump=(78, 0.04, 0.6), lp=4500),
    "sand": dict(noise=(900, 4500, 0.006, 0.03, 0.35), grains=(60, 0.0025, 1400, 5500, 0.75), modes=[],
                 thump=(90, 0.025, 0.25), lp=6500),
    "snow": dict(noise=(300, 2400, 0.006, 0.04, 0.4), grains=(46, 0.003, 700, 3200, 0.8), modes=[],
                 thump=(85, 0.03, 0.3), lp=5000),
    "gravel": dict(noise=(500, 3500, 0.004, 0.03, 0.35), grains=(24, 0.03, 400, 6000, 0.9), ping=(1400, 3800, 0.008),
                   modes=[], thump=(90, 0.03, 0.4), lp=7000),
    "stone": dict(noise=(1100, 6500, 0.002, 0.012, 0.55), grains=(6, 0.003, 1800, 6000, 0.3),
                  modes=[(950, 0.03, 0.55), (1730, 0.02, 0.4), (2650, 0.014, 0.3)], thump=(100, 0.025, 0.35), lp=8000),
    "wood": dict(noise=(300, 2500, 0.002, 0.01, 0.35), grains=None,
                 modes=[(205, 0.07, 1.0), (470, 0.05, 0.7), (880, 0.035, 0.45), (1460, 0.02, 0.25)],
                 thump=(95, 0.03, 0.3), lp=6000),
    "glass": dict(noise=(2500, 8000, 0.0015, 0.008, 0.3), grains=None,
                  modes=[(2400, 0.11, 0.5), (3900, 0.08, 0.4), (5600, 0.06, 0.3)], thump=(140, 0.015, 0.15), lp=9500),
    "metal": dict(noise=(1800, 7000, 0.0015, 0.006, 0.25), grains=None,
                  modes=[(640, 0.18, 0.35), (1180, 0.16, 0.6), (2890, 0.11, 0.4), (4730, 0.07, 0.25)],
                  thump=(110, 0.02, 0.2), lp=8500),
    "cloth": dict(noise=(60, 650, 0.012, 0.05, 1.0), grains=None, modes=[], thump=(70, 0.05, 0.6), lp=2500),
}

# Number of variants per event (some materials get an extra break variant).
STEP_VARIANTS = 3
EXTRA = {"glass": {"break": 3}, "stone": {"break": 3}, "wood": {"break": 3}}


def material_layer(mat, rng, dur, energy=1.0, density=1.0, bright=1.0):
    m = MATERIALS[mat]
    lo, hi, att, tau, amp = m["noise"]
    out = amp * energy * fft_filter(noise(rng, dur), lo * bright, hi * bright) * env(dur, att, tau * rng.uniform(0.85, 1.15))
    if m.get("grains"):
        count, glen, glo, ghi, gamp = m["grains"]
        g = grains(rng, dur, int(count * density * rng.uniform(0.8, 1.2)), glen if not m.get("ping") else 0.03,
                   glo * bright, ghi * bright, spread=0.8, decay=0.4, ping=m.get("ping"))
        out += gamp * energy * g / (np.max(np.abs(g)) + 1e-9) * np.max(np.abs(out) + 1e-9) * 1.2
    if m["modes"]:
        mo = modes(dur, [(f * bright, t, a) for f, t, a in m["modes"]], rng, jitter=0.07)
        out += energy * mo / (np.max(np.abs(mo)) + 1e-9) * (np.max(np.abs(out)) + 1e-9) * 1.3
    return out


def mat_thump(mat, rng, dur, scale=1.0, pitch=1.0):
    f, tau, a = MATERIALS[mat]["thump"]
    return a * scale * thump(dur, f * pitch * rng.uniform(0.9, 1.1), tau * scale)


def mat_event(mat, event, rng):
    m = MATERIALS[mat]
    if event == "step":
        d = 0.11
        x = material_layer(mat, rng, d) + mat_thump(mat, rng, d)
    elif event == "hit":
        d = 0.07
        x = material_layer(mat, rng, d, energy=0.8, density=0.4, bright=1.15)
    elif event == "place":
        d = 0.13
        x = material_layer(mat, rng, d, density=0.7, bright=0.85) + 1.6 * mat_thump(mat, rng, d, 1.3)
    elif event == "land":
        d = 0.18
        x = material_layer(mat, rng, d, density=1.5, bright=0.8) + 2.2 * mat_thump(mat, rng, d, 1.6, 0.85)
    elif event == "break":
        d = 0.22
        x = material_layer(mat, rng, d, density=2.0, bright=0.9) + 1.4 * mat_thump(mat, rng, d, 1.4)
        if mat == "glass":
            # Tinkly shatter: a shower of small glassy pings.
            sh = grains(rng, 0.42, 30, 0.08, 1500, 9500, spread=0.9, decay=0.5, ping=(2600, 7200, 0.03))
            y = np.zeros(len(sh))
            place(y, x, 0)
            x = y + 1.2 * sh / np.max(np.abs(sh)) * np.max(np.abs(x))
        elif mat in ("stone", "wood", "metal", "gravel"):
            # Debris: a few smaller knocks of the same body after the crack.
            deb = np.zeros(len(x))
            for _ in range(5):
                at = rng.uniform(0.03, 0.2)
                k = modes(0.08, [(f * rng.uniform(1.1, 1.6), t * 0.6, a) for f, t, a in (m["modes"] or [(2000, 0.01, 1)])], rng)
                place(deb, k * rng.uniform(0.2, 0.5), at)
            x += deb / (np.max(np.abs(deb)) + 1e-9) * np.max(np.abs(x)) * 0.5
    else:
        raise ValueError(event)
    return finish(x, lp=m["lp"], tail_db=-30.0)


# ---------------------------------------------------------------------------
# Non-material sounds


def s_splash_water(rng):
    d = 0.55
    x = fft_filter(noise(rng, d), 250, 3500) * env(d, 0.01, 0.12)
    x += 0.5 * fft_filter(noise(rng, d), 1200, 6000) * env(d, 0.005, 0.05)
    bub = np.zeros(samples(d))
    for _ in range(14):
        bd = rng.uniform(0.02, 0.05)
        f0 = rng.uniform(450, 1300)
        t = times(bd)
        b = np.sin(TAU * np.cumsum(f0 * (1 + 1.5 * t / bd)) / SR) * np.exp(-t / (bd * 0.4))
        place(bub, b * rng.uniform(0.3, 0.8), rng.uniform(0.05, 0.45) ** 1.3)
    x = x / np.max(np.abs(x)) + 0.35 * bub
    x += 0.6 * thump(d, 80, 0.06)
    return finish(x, lp=5500, tail_db=-42)


def s_splash_lava(rng):
    d = 0.6
    x = np.zeros(samples(d))
    for _ in range(9):  # thick low blorps
        bd = rng.uniform(0.06, 0.12)
        f0 = rng.uniform(90, 200)
        t = times(bd)
        b = np.sin(TAU * np.cumsum(f0 * (1 + 1.2 * t / bd)) / SR) * np.sin(math.pi * t / bd) ** 2
        place(x, b * rng.uniform(0.5, 1.0), rng.uniform(0.0, 0.45))
    hiss = fft_filter(noise(rng, d), 2500, 7000) * bell_env(d, 0.15, 1.0)
    crackle = grains(rng, d, 40, 0.002, 2000, 7000, spread=1.0, decay=0.6)
    x = x / np.max(np.abs(x)) + 0.18 * hiss / np.max(np.abs(hiss)) + 0.2 * crackle / np.max(np.abs(crackle))
    return finish(x, lp=6000, tail_db=-42)


def s_swim(rng):
    d = 0.32
    t = times(d)
    c = 350 + 700 * np.sin(math.pi * t / d) * rng.uniform(0.8, 1.2)
    x = tv_bandpass(noise(rng, d), c, np.full_like(c, 500)) * bell_env(d, 0.35, 1.5)
    bub = np.zeros(samples(d))
    for _ in range(4):
        bd = 0.03
        tt = times(bd)
        f0 = rng.uniform(600, 1100)
        place(bub, np.sin(TAU * np.cumsum(f0 * (1 + tt / bd)) / SR) * np.exp(-tt / 0.01) * 0.3, rng.uniform(0.1, 0.3))
    x = x / np.max(np.abs(x)) + bub
    return finish(x, lp=4000)


def s_swing(rng):
    d = 0.24
    t = times(d)
    c = 300 + 1300 * np.sin(math.pi * np.clip(t / d * rng.uniform(0.9, 1.1), 0, 1)) ** 2
    x = tv_bandpass(noise(rng, d), c, c * 0.6) * bell_env(d, 0.45, 2.0)
    return finish(x, lp=5000)


def s_combat_hit(rng):
    d = 0.18
    x = thump(d, rng.uniform(85, 110), 0.05, drop=0.4)
    x += 0.5 * fft_filter(noise(rng, d), 80, 900) * env(d, 0.002, 0.025)
    x += 0.15 * fft_filter(noise(rng, d), 900, 3000) * env(d, 0.001, 0.008)
    return finish(x, lp=3500)


def s_bow_draw(rng):
    d = 0.34
    x = np.zeros(samples(d))
    t = 0.02
    while t < d - 0.03:  # stick-slip creak, speeding up as it bends
        place(x, modes(0.03, [(330, 0.01, 1.0), (760, 0.006, 0.5), (1500, 0.004, 0.25)], rng, jitter=0.05) * rng.uniform(0.5, 1.0), t)
        t += 1.0 / (25 + 60 * t / d) * rng.uniform(0.8, 1.2)
    x *= bell_env(d, 0.7, 0.6)
    return finish(x, lp=4000)


def s_bow_shoot(rng):
    d = 0.32
    t = times(d)
    f = 190 * (1 - 0.06 * (1 - np.exp(-t / 0.05)))
    ph = TAU * np.cumsum(f) / SR
    s = sum((1.0 / k ** 1.3) * np.sin(k * ph) * np.exp(-t * (6 + 5 * k)) for k in range(1, 7))
    w = fft_filter(noise(rng, d), 600, 3000) * env(d, 0.003, 0.03)
    return finish(s + 0.25 * w, lp=5000)


def s_arrow_hit(rng):
    d = 0.16
    x = modes(d, [(180, 0.05, 1.0), (420, 0.03, 0.6), (950, 0.015, 0.3)], rng, jitter=0.05)
    x += 0.3 * fft_filter(noise(rng, d), 400, 2500) * env(d, 0.001, 0.006)
    return finish(x, lp=4000)


def s_player_hurt(rng, v):
    d = 0.2
    f0 = curve(d, [(0, 230 + 20 * v), (0.25, 250 + 20 * v), (1, 170 + 10 * v)])
    x = harmonic_voice(d, f0, [(600, 220, 1.0), (1000, 300, 0.6), (2400, 400, 0.12)], tilt=1.2, breath=0.15, rng=rng)
    x *= env(d, 0.012, 0.07, hold=0.02)
    return finish(x, lp=4000)


def s_player_death(rng):
    d = 0.65
    f0 = curve(d, [(0, 240), (0.15, 250), (1, 120)])
    form = [(550, 240, 1.0), (850, 300, 0.6), (2300, 400, 0.08)]
    x = harmonic_voice(d, f0, form, tilt=1.3, breath=0.2, rng=rng, vib=(5.0, 0.015))
    x *= env(d, 0.02, 0.22, hold=0.1)
    return finish(x, lp=3500)


def s_pickup(rng):
    d = 0.1
    t = times(d)
    f = 650 + 900 * (1 - np.exp(-t / 0.015))
    ph = TAU * np.cumsum(f) / SR
    x = (np.sin(ph) + 0.25 * np.sin(2 * ph)) * env(d, 0.002, 0.03)
    return finish(x, lp=7000)


def s_drop(rng):
    d = 0.12
    x = thump(d, 170, 0.025, drop=0.3) + 0.3 * fft_filter(noise(rng, d), 300, 2000) * env(d, 0.002, 0.012)
    return finish(x, lp=4000)


def s_eat(rng):
    d = 0.22
    x = np.zeros(samples(d))
    for i in range(2):  # two crunchy bites in one chew
        at = 0.01 + i * rng.uniform(0.07, 0.1)
        b = grains(rng, 0.08, 28, 0.003, 700, 4000, spread=1.0, decay=0.4)
        b += 0.5 * fft_filter(noise(rng, 0.08), 150, 900) * env(0.08, 0.004, 0.02)
        place(x, b * (1.0 - 0.35 * i), at)
    return finish(x, lp=4500)


def s_tool_break(rng):
    d = 0.4
    x = modes(d, [(820, 0.06, 0.6), (1900, 0.05, 0.5), (3100, 0.04, 0.3)], rng, jitter=0.05)
    x += 0.5 * fft_filter(noise(rng, d), 1200, 5000) * env(d, 0.001, 0.01)
    x += 0.6 * grains(rng, d, 12, 0.06, 1000, 8000, spread=0.8, decay=0.5, ping=(1800, 4200, 0.02))
    return finish(x, lp=6500)


def creak(rng, d, f=280):
    x = np.zeros(samples(d))
    t = 0.01
    while t < d - 0.03:
        place(x, modes(0.03, [(f, 0.012, 1.0), (f * 2.3, 0.007, 0.5), (f * 4.1, 0.004, 0.2)], rng, jitter=0.04) * rng.uniform(0.4, 1.0), t)
        t += 1.0 / (40 + 30 * math.sin(math.pi * t / d)) * rng.uniform(0.8, 1.2)
    return x * bell_env(d, 0.4, 0.8)


def s_container_open(rng):
    d = 0.32
    x = creak(rng, d) + 0.4 * modes(d, [(190, 0.04, 1.0), (430, 0.02, 0.4)], rng)
    return finish(x, lp=4000)


def s_container_close(rng):
    d = 0.22
    x = 0.4 * creak(rng, 0.12, 320)
    y = np.zeros(samples(d))
    place(y, x, 0)
    k = modes(0.15, [(160, 0.05, 1.0), (380, 0.03, 0.6), (800, 0.015, 0.25)], rng) + 0.5 * thump(0.15, 90, 0.04)
    place(y, 1.6 * k, 0.07)
    return finish(y, lp=3500)


def s_ui_click(rng):
    d = 0.04
    x = tone(d, 1500, [(1, 1.0, 1.0), (2.7, 0.2, 0.5)], 0.008, attack=0.001)
    return finish(x, lp=6000)


def s_ui_hover(rng):
    d = 0.025
    x = tone(d, 1900, [(1, 1.0, 1.0)], 0.005, attack=0.001)
    return finish(x, lp=6000)


MARIMBA = [(1, 1.0, 1.0), (3.9, 0.25, 0.35), (9.2, 0.05, 0.2)]
BELL = [(1, 1.0, 1.0), (2.0, 0.35, 0.6), (3.01, 0.12, 0.4), (4.2, 0.05, 0.3)]


def notes(seq, d, partials, tau):
    x = np.zeros(samples(d))
    for at, f, a in seq:
        place(x, a * tone(d - at, f, partials, tau), at)
    return x


def s_ui_open(rng):
    return finish(notes([(0, 523.25, 0.8), (0.06, 783.99, 1.0)], 0.24, MARIMBA, 0.06), lp=6000)


def s_ui_close(rng):
    return finish(notes([(0, 783.99, 0.9), (0.06, 523.25, 0.8)], 0.24, MARIMBA, 0.06), lp=6000)


def s_ui_craft(rng):
    seq = [(0, 659.25, 0.8), (0.07, 783.99, 0.85), (0.14, 1046.5, 1.0)]
    return finish(notes(seq, 0.48, BELL, 0.11), lp=7000)


def s_ui_error(rng):
    d = 0.22
    t = times(d)
    f = 190 - 40 * (1 - np.exp(-t / 0.05))
    ph = TAU * np.cumsum(f) / SR
    x = (np.sin(ph) + 0.3 * np.sin(2 * ph) + 0.1 * np.sin(3 * ph)) * env(d, 0.004, 0.06)
    return finish(x, lp=2500)


# ---------------------------------------------------------------------------
# Creature voices. Each family: idle (2), hurt (1-2), death (1).


def v_peep(rng, kind, v):
    if kind == "idle":
        d = 0.16
        x = np.zeros(samples(d))
        for i in range(1 + v):  # one or two cheeps
            dd = 0.07
            f0 = curve(dd, [(0, 2300 + 150 * i), (0.4, 2900 + 100 * v), (1, 2400)])
            x = place(x, harmonic_voice(dd, f0, [(3000, 2000, 1.0)], nharm=3, tilt=2.0) * bell_env(dd, 0.3, 1.0), i * 0.08)
        return finish(x, lp=7000)
    if kind == "hurt":
        d = 0.13
        f0 = curve(d, [(0, 2600), (0.3, 3300), (1, 2200)])
        x = harmonic_voice(d, f0, [(3000, 2000, 1.0)], nharm=4, tilt=1.6) * bell_env(d, 0.2, 1.0)
        return finish(x, lp=7000)
    d = 0.4
    f0 = curve(d, [(0, 2800), (0.2, 3000), (1, 1500)])
    x = harmonic_voice(d, f0, [(2500, 2000, 1.0)], nharm=3, tilt=1.8, vib=(14, 0.03)) * env(d, 0.01, 0.12, 0.08)
    return finish(x, lp=6500)


def v_quack(rng, kind, v):
    form = [(900, 300, 1.0), (2100, 500, 0.6)]
    if kind == "idle":
        d = 0.16
        f0 = curve(d, [(0, 300 + 30 * v), (0.3, 320 + 30 * v), (1, 230)])
        x = harmonic_voice(d, f0, form, tilt=0.7, breath=0.1, rng=rng) * bell_env(d, 0.25, 1.2)
        return finish(x, lp=4500)
    if kind == "hurt":
        d = 0.12
        f0 = curve(d, [(0, 380), (0.3, 420), (1, 300)])
        x = harmonic_voice(d, f0, form, tilt=0.7) * bell_env(d, 0.2, 1.2)
        return finish(x, lp=4500)
    d = 0.42
    f0 = curve(d, [(0, 340), (0.2, 360), (1, 170)])
    x = harmonic_voice(d, f0, form, tilt=0.8, breath=0.15, rng=rng) * env(d, 0.01, 0.12, 0.1)
    return finish(x, lp=4000)


def v_squeak(rng, kind, v):
    if kind == "idle":
        d = 0.09 + 0.03 * v
        f0 = curve(d, [(0, 2000 + 200 * v), (0.5, 2600 + 200 * v), (1, 2100)])
        x = harmonic_voice(d, f0, [(2500, 2000, 1.0)], nharm=3, tilt=2.0) * bell_env(d, 0.4, 1.2)
        return finish(x, lp=6500)
    if kind == "hurt":
        d = 0.12
        f0 = curve(d, [(0, 2400), (0.25, 3200), (1, 2500)])
        x = harmonic_voice(d, f0, [(2800, 2000, 1.0)], nharm=3, tilt=1.7) * bell_env(d, 0.2, 1.0)
        return finish(x, lp=7000)
    d = 0.35
    f0 = curve(d, [(0, 2800), (0.15, 3000), (1, 1400)])
    x = harmonic_voice(d, f0, [(2400, 2000, 1.0)], nharm=3, tilt=1.8) * env(d, 0.01, 0.1, 0.06)
    return finish(x, lp=6500)


def v_bleat(rng, kind, v):
    form = [(550, 200, 1.0), (1800, 350, 0.5), (2600, 400, 0.2)]
    if kind == "idle":
        if v == 1:  # a soft breathy huff
            d = 0.22
            x = fft_filter(noise(rng, d), 200, 1800, peaks=[(700, 2, 1.0)]) * bell_env(d, 0.2, 1.5)
            return finish(x, lp=3000)
        d = 0.32
        f0 = curve(d, [(0, 380), (0.3, 420), (1, 360)])
        x = harmonic_voice(d, f0, form, tilt=1.1, breath=0.25, rng=rng, vib=(9, 0.035)) * bell_env(d, 0.25, 1.2)
        return finish(x, lp=4500)
    if kind == "hurt":
        d = 0.2
        f0 = curve(d, [(0, 480), (0.3, 540), (1, 420)])
        x = harmonic_voice(d, f0, form, tilt=1.0, breath=0.2, rng=rng, vib=(11, 0.04)) * bell_env(d, 0.2, 1.0)
        return finish(x, lp=4500)
    d = 0.45
    f0 = curve(d, [(0, 440), (0.2, 460), (1, 260)])
    x = harmonic_voice(d, f0, form, tilt=1.2, breath=0.3, rng=rng, vib=(8, 0.04)) * env(d, 0.015, 0.15, 0.12)
    return finish(x, lp=4000)


def v_croak(rng, kind, v):
    form = [(420, 200, 1.0), (1200, 400, 0.4)]

    def croak(d, f, rate):
        t = times(d)
        pulse = (0.5 + 0.5 * np.sin(TAU * rate * t)) ** 3
        return harmonic_voice(d, np.full(samples(d), f), form, tilt=0.9) * pulse * bell_env(d, 0.3, 1.0)

    if kind == "idle":
        d = 0.3
        x = np.zeros(samples(d))
        place(x, croak(0.11, 110 + 10 * v, 34), 0.0)
        place(x, 0.8 * croak(0.13, 125 + 10 * v, 30), 0.14)  # rib-bit
        return finish(x, lp=3000)
    if kind == "hurt":
        x = croak(0.14, 160, 40)
        return finish(x, lp=3200)
    d = 0.45
    t = times(d)
    f0 = curve(d, [(0, 140), (1, 80)])
    pulse = (0.5 + 0.5 * np.sin(TAU * np.cumsum(curve(d, [(0, 30), (1, 14)])) / SR)) ** 3
    x = harmonic_voice(d, f0, form, tilt=0.9) * pulse * env(d, 0.01, 0.15, 0.08)
    return finish(x, lp=3000)


def bubble(rng, d, f0, rise=1.5):
    t = times(d)
    return np.sin(TAU * np.cumsum(f0 * (1 + rise * t / d)) / SR) * np.exp(-t / (d * 0.35)) * env(d, 0.002, 1e9)


def v_blub(rng, kind, v):
    if kind == "idle":
        d = 0.18
        x = np.zeros(samples(d))
        for i in range(2 + v):
            place(x, bubble(rng, 0.05, rng.uniform(350, 650)) * rng.uniform(0.6, 1.0), i * 0.05 + rng.uniform(0, 0.015))
        return finish(x, lp=3000)
    if kind == "hurt":
        d = 0.14
        x = np.zeros(samples(d))
        for i in range(4):
            place(x, bubble(rng, 0.035, rng.uniform(600, 900), 2.0), i * 0.025)
        return finish(x, lp=3500)
    d = 0.45
    x = np.zeros(samples(d))
    for i in range(7):
        place(x, bubble(rng, 0.05, 700 - 60 * i, 1.0) * (1 - i * 0.1), i * 0.055)
    return finish(x, lp=3000)


def v_ember(rng, kind, v):
    d = {"idle": 0.26, "hurt": 0.2, "death": 0.45}[kind]
    x = np.zeros(samples(d))
    n = {"idle": 2 + v, "hurt": 3, "death": 6}[kind]
    for i in range(n):
        place(x, bubble(rng, 0.07, rng.uniform(140, 260) * (1.4 if kind == "hurt" else 1.0), 1.0), i * d / (n + 1))
    hiss = fft_filter(noise(rng, d), 2500, 6500) * bell_env(d, 0.3, 1.0)
    x = x / np.max(np.abs(x)) + (0.25 if kind != "idle" else 0.12) * hiss / np.max(np.abs(hiss))
    return finish(x, lp=5000)


def v_click(rng, kind, v):
    d, n, gap = {"idle": (0.18, 3 + v, 0.04), "hurt": (0.14, 5, 0.022), "death": (0.4, 6, 0.06)}[kind]
    x = np.zeros(samples(d))
    for i in range(n):
        k = modes(0.03, [(rng.uniform(2200, 3000), 0.006, 1.0), (rng.uniform(4200, 5000), 0.004, 0.4)], rng, attack=0.0008)
        place(x, k * (1 - 0.1 * i if kind == "death" else rng.uniform(0.6, 1.0)), 0.005 + i * gap * rng.uniform(0.8, 1.2))
    return finish(x, lp=6500)


def v_screech(rng, kind, v):
    def chirp(d, a, b, c):
        f0 = curve(d, [(0, a), (0.4, b), (1, c)])
        y = harmonic_voice(d, f0, [(4000, 3000, 1.0)], nharm=2, tilt=2.0, breath=0.4, rng=rng)
        return y * bell_env(d, 0.3, 1.2)

    if kind == "idle":
        d = 0.16
        x = np.zeros(samples(d))
        for i in range(1 + v):
            place(x, chirp(0.05, 3600, 4600, 3400), i * 0.07)
        return finish(x, lp=7000)
    if kind == "hurt":
        return finish(chirp(0.12, 3800, 5000, 3200), lp=7000)
    return finish(chirp(0.35, 4200, 4400, 2000), lp=6500)


def rough(rng, d, rate=35.0, depth=0.6):
    """Slow random amplitude roughness for growls."""
    n = samples(d)
    k = max(4, int(d * rate))
    r = np.interp(np.linspace(0, k - 1, n), np.arange(k), rng.uniform(1 - depth, 1, k))
    return r


def v_growl(rng, kind, v):
    form = [(450, 250, 1.0), (950, 300, 0.5), (2200, 500, 0.06)]
    d = {"idle": 0.36, "hurt": 0.22, "death": 0.6}[kind]
    if kind == "idle":
        f0 = curve(d, [(0, 75 + 8 * v), (0.5, 85 + 8 * v), (1, 70)])
    elif kind == "hurt":
        f0 = curve(d, [(0, 110), (0.25, 130), (1, 90)])
    else:
        f0 = curve(d, [(0, 100), (0.2, 110), (1, 50)])
    jitter = 1 + 0.03 * fft_filter(noise(rng, d), None, 20)
    x = harmonic_voice(d, f0 * jitter, form, nharm=36, tilt=0.9, breath=0.35, rng=rng)
    x *= rough(rng, d) * (bell_env(d, 0.3, 1.0) if kind != "death" else env(d, 0.03, 0.2, 0.15))
    return finish(x, lp=2400)


def v_roar(rng, kind, v):
    # The Hollow King: a huge, slow, chest-deep roar with a rasp of fire in it.
    form = [(300, 200, 1.0), (700, 280, 0.55), (1800, 450, 0.08)]
    d = {"idle": 0.9, "hurt": 0.4, "death": 1.8}[kind]
    if kind == "idle":
        f0 = curve(d, [(0, 48 + 4 * v), (0.4, 58 + 4 * v), (1, 44)])
    elif kind == "hurt":
        f0 = curve(d, [(0, 70), (0.2, 82), (1, 52)])
    else:
        f0 = curve(d, [(0, 66), (0.15, 74), (0.6, 46), (1, 28)])
    jitter = 1 + 0.04 * fft_filter(noise(rng, d), None, 14)
    x = harmonic_voice(d, f0 * jitter, form, nharm=48, tilt=0.85, breath=0.45, rng=rng)
    x *= rough(rng, d, 22, 0.55) * (bell_env(d, 0.25, 1.0) if kind != "death" else env(d, 0.05, 0.5, 0.5))
    return finish(x, lp=2000)


def v_imp(rng, kind, v):
    # Raspy little hell imp: higher, hissy chitter.
    form = [(800, 300, 1.0), (1700, 400, 0.6), (2900, 500, 0.15)]
    d = {"idle": 0.28, "hurt": 0.17, "death": 0.5}[kind]
    if kind == "idle":
        f0 = curve(d, [(0, 220 + 30 * v), (0.3, 300), (0.6, 210), (1, 260)])
    elif kind == "hurt":
        f0 = curve(d, [(0, 300), (0.3, 380), (1, 240)])
    else:
        f0 = curve(d, [(0, 320), (0.15, 340), (1, 110)])
    x = harmonic_voice(d, f0, form, nharm=30, tilt=0.9, breath=0.55, rng=rng)
    x *= rough(rng, d, 45, 0.7) * (bell_env(d, 0.25, 1.0) if kind != "death" else env(d, 0.01, 0.16, 0.1))
    return finish(x, lp=4500)


def v_bones(rng, kind, v):
    d, n = {"idle": (0.3, 6 + 2 * v), "hurt": (0.2, 7), "death": (0.6, 14)}[kind]
    x = np.zeros(samples(d))
    for i in range(n):
        at = (i / n) * d * 0.8 * rng.uniform(0.85, 1.1) if kind != "death" else (rng.random() ** 1.5) * d * 0.85
        k = modes(0.04, [(rng.uniform(900, 1500), 0.012, 1.0), (rng.uniform(2200, 3000), 0.006, 0.4)], rng)
        place(x, k * rng.uniform(0.4, 1.0), at)
    f0 = curve(d, [(0, 70), (1, 55 if kind != "hurt" else 80)])
    groan = harmonic_voice(d, f0, [(400, 250, 1.0), (800, 300, 0.4)], nharm=24, tilt=1.0, breath=0.3, rng=rng)
    groan *= bell_env(d, 0.4, 1.0)
    x = x / np.max(np.abs(x)) + (0.35 if kind != "idle" else 0.25) * groan / np.max(np.abs(groan))
    return finish(x, lp=4000)


def v_hum(rng, kind, v):
    hum = [(250, 150, 1.0), (1000, 300, 0.15), (2500, 400, 0.08)]   # closed-mouth "mm"
    oh = [(470, 200, 1.0), (850, 250, 0.6), (2400, 400, 0.08)]      # "oh"
    if kind == "idle":
        if v == 0:  # "hm-hm"
            d = 0.36
            x = np.zeros(samples(d))
            for i, (a, b) in enumerate([(200, 225), (215, 190)]):
                dd = 0.15
                place(x, harmonic_voice(dd, curve(dd, [(0, a), (1, b)]), hum, tilt=1.4) * bell_env(dd, 0.35, 1.2), i * 0.18)
            return finish(x, lp=3500)
        d = 0.38  # "mmm?" rising
        x = harmonic_voice(d, curve(d, [(0, 185), (0.6, 190), (1, 250)]), hum, tilt=1.4, vib=(5, 0.01)) * bell_env(d, 0.5, 1.2)
        return finish(x, lp=3500)
    if kind == "hurt":
        d = 0.18
        x = harmonic_voice(d, curve(d, [(0, 260), (0.3, 290), (1, 210)]), oh, tilt=1.2, breath=0.12, rng=rng)
        x *= env(d, 0.01, 0.06, 0.03)
        return finish(x, lp=3800)
    d = 0.55
    x = harmonic_voice(d, curve(d, [(0, 250), (0.2, 255), (1, 130)]), oh, tilt=1.3, breath=0.18, rng=rng, vib=(5, 0.015))
    x *= env(d, 0.02, 0.18, 0.1)
    return finish(x, lp=3500)


# Farm animals and pets (husbandry, workstream J).
def v_baa(rng, kind, v):
    # Sheep: a nasal, wavering "baa" (lower and more bleaty than the fawn).
    form = [(650, 220, 1.0), (1500, 350, 0.55), (2500, 400, 0.2)]
    d = {"idle": 0.55 - 0.1 * v, "hurt": 0.25, "death": 0.7}[kind]
    if kind == "idle":
        f0 = curve(d, [(0, 250 + 20 * v), (0.15, 290 + 20 * v), (1, 240)])
    elif kind == "hurt":
        f0 = curve(d, [(0, 330), (0.3, 380), (1, 300)])
    else:
        f0 = curve(d, [(0, 300), (0.2, 310), (1, 170)])
    x = harmonic_voice(d, f0, form, tilt=1.0, breath=0.2, rng=rng, vib=(7, 0.07))
    x *= bell_env(d, 0.2, 1.1) if kind != "death" else env(d, 0.02, 0.2, 0.15)
    return finish(x, lp=4200)


def v_moo(rng, kind, v):
    # Cow: a long low "mooo", the mouth opening (formants rise) as it goes.
    d = {"idle": 0.9 + 0.2 * v, "hurt": 0.35, "death": 1.0}[kind]
    if kind == "idle":
        f0 = curve(d, [(0, 105 + 10 * v), (0.2, 120 + 10 * v), (0.8, 115), (1, 95)])
    elif kind == "hurt":
        f0 = curve(d, [(0, 150), (0.3, 175), (1, 130)])
    else:
        f0 = curve(d, [(0, 130), (0.3, 125), (1, 70)])
    closed = harmonic_voice(d, f0, [(300, 150, 1.0), (800, 250, 0.3)], nharm=30, tilt=1.1, breath=0.15, rng=rng)
    opened = harmonic_voice(d, f0, [(650, 220, 1.0), (1100, 300, 0.5), (2400, 400, 0.08)], nharm=30, tilt=1.0,
                            breath=0.15, rng=rng)
    t = np.clip(times(d) / max(d * 0.5, 1e-3), 0.0, 1.0)
    x = closed * (1 - t) + opened * t
    x *= bell_env(d, 0.35, 1.0) if kind != "death" else env(d, 0.04, 0.3, 0.3)
    return finish(x, lp=3000)


def v_yip(rng, kind, v):
    # Fox: short bright yips and a little chitter.
    form = [(1100, 400, 1.0), (2400, 600, 0.4)]
    if kind == "idle":
        d = 0.3
        x = np.zeros(samples(d))
        for i in range(2 + v):
            dd = 0.08
            f0 = curve(dd, [(0, 700 + 60 * i), (0.35, 1000 + 60 * i), (1, 650)])
            place(x, harmonic_voice(dd, f0, form, nharm=10, tilt=1.2) * bell_env(dd, 0.25, 1.0), i * 0.1)
        return finish(x, lp=6000)
    d = 0.18 if kind == "hurt" else 0.5
    f0 = curve(d, [(0, 900), (0.25, 1250), (1, 800 if kind == "hurt" else 380)])
    x = harmonic_voice(d, f0, form, nharm=10, tilt=1.1, breath=0.15, rng=rng)
    x *= bell_env(d, 0.2, 1.0) if kind == "hurt" else env(d, 0.01, 0.14, 0.1)
    return finish(x, lp=6000)


def v_meow(rng, kind, v):
    # Cat: "mi-aow", the vowel opening from ee to ow.
    d = {"idle": 0.5 - 0.12 * v, "hurt": 0.22, "death": 0.7}[kind]
    if kind == "idle":
        f0 = curve(d, [(0, 520 + 40 * v), (0.4, 680 + 40 * v), (1, 480)])
    elif kind == "hurt":
        f0 = curve(d, [(0, 700), (0.25, 900), (1, 650)])
    else:
        f0 = curve(d, [(0, 650), (0.25, 700), (1, 300)])
    ee = harmonic_voice(d, f0, [(500, 200, 1.0), (2400, 500, 0.7)], nharm=14, tilt=1.1, rng=rng)
    ow = harmonic_voice(d, f0, [(800, 250, 1.0), (1300, 350, 0.6)], nharm=14, tilt=1.1, rng=rng)
    t = np.clip((times(d) / d - 0.15) / 0.5, 0.0, 1.0)
    x = ee * (1 - t) + ow * t
    x *= bell_env(d, 0.35, 1.0) if kind != "death" else env(d, 0.02, 0.25, 0.15)
    return finish(x, lp=6500)


VOICES = {
    "peep": v_peep, "quack": v_quack, "squeak": v_squeak, "bleat": v_bleat, "croak": v_croak, "blub": v_blub,
    "ember": v_ember, "click": v_click, "screech": v_screech, "growl": v_growl, "imp": v_imp, "bones": v_bones,
    "hum": v_hum, "baa": v_baa, "moo": v_moo, "yip": v_yip, "meow": v_meow, "roar": v_roar,
}
VOICE_HURTS = {"squeak": 2}
PURE_TONES = {"peep", "squeak", "screech"}  # families with a second hurt variant (default 1)

# Every archetype in engine/creatures/src/roster.cpp and the voice family it uses.
# Per-archetype gains and pitch variation go into sounds.cfg.
ARCHETYPES = [
    # name,        family,    idle gain, hurt gain, pitch variation
    ("rabbit", "squeak", 0.35, 0.55, 0.08),
    ("fawn", "bleat", 0.4, 0.6, 0.06),
    ("duck", "quack", 0.4, 0.6, 0.08),
    ("hedgehog", "squeak", 0.3, 0.5, 0.12),
    ("frog", "croak", 0.4, 0.55, 0.08),
    ("crab", "click", 0.35, 0.5, 0.1),
    ("minnow", "blub", 0.25, 0.4, 0.12),
    ("reef_fish", "blub", 0.25, 0.4, 0.1),
    ("pufferfish", "blub", 0.3, 0.45, 0.08),
    ("jellyfish", "blub", 0.2, 0.35, 0.06),
    ("anglerfish", "blub", 0.3, 0.5, 0.05),
    ("bat", "screech", 0.3, 0.5, 0.1),
    ("cave_newt", "squeak", 0.25, 0.45, 0.06),
    ("ember_eel", "ember", 0.35, 0.55, 0.08),
    ("villager", "hum", 0.4, 0.6, 0.1),
    ("ash_imp", "imp", 0.45, 0.65, 0.08),
    ("chicken", "peep", 0.4, 0.6, 0.1),
    ("gloomling", "growl", 0.45, 0.65, 0.08),
    ("bone_knight", "bones", 0.45, 0.65, 0.06),
    # Day/night monsters (PRs #86/#87); lines are harmless until they exist.
    ("shade", "ember", 0.35, 0.6, 0.06),  # hooded wisp that burns in sunlight: hiss/sigh
    ("bramble_hound", "growl", 0.45, 0.65, 0.1),
    # Husbandry (workstream J): farm animals and pets.
    ("sheep", "baa", 0.4, 0.6, 0.08),
    ("cow", "moo", 0.45, 0.6, 0.06),
    ("fox", "yip", 0.35, 0.55, 0.08),
    ("cat", "meow", 0.35, 0.55, 0.1),
    # Hell fortresses and the final boss (workstream M, Phase 4).
    ("cinder_knight", "bones", 0.5, 0.7, 0.04),  # armoured fortress guard: clank and groan, lower
    ("hollow_king", "roar", 0.8, 0.85, 0.03),
]


# ---------------------------------------------------------------------------
# Output


def write_wav(path, x):
    pcm = np.clip(np.round(x * 32767.0), -32768, 32767).astype("<i2")
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(pcm.tobytes())


class Writer:
    def __init__(self, out):
        self.out = out
        self.files = {}  # file name -> samples

    def add(self, fname, fn, *args):
        x = fn(rng_for(fname), *args)
        assert np.max(np.abs(x)) < 1.0, fname
        self.files[fname] = x
        return fname

    def many(self, stem, count, fn, *args):
        return [self.add(f"{stem}_{i + 1}.wav", fn, *args) for i in range(count)]


def opts(gain=None, pitch=None, range_=None, voices=None, gap=None):
    s = []
    if gain is not None:
        s.append(f"gain={gain:g}")
    if pitch is not None:
        s.append(f"pitch={pitch:g}")
    if range_ is not None:
        s.append(f"range={range_:g}")
    if voices is not None:
        s.append(f"voices={voices}")
    if gap is not None:
        s.append(f"gap={gap:g}")
    return " ".join(s)


def generate(out):
    w = Writer(out)
    lines = []

    def cue(name, files, **kw):
        if "range" in kw:
            kw["range_"] = kw.pop("range")
        lines.append((name, files, opts(**kw)))

    # Block and movement sounds per material.
    EV = {  # event: (variants, gain, pitch, range, voices, gap)
        "step": (STEP_VARIANTS, 0.42, 0.1, 16, 6, 0.08),
        "block.hit": (2, 0.3, 0.1, 16, 3, 0.05),
        "block.place": (2, 0.6, 0.08, 20, 4, 0.04),
        "block.break": (2, 0.7, 0.08, 24, 6, 0.03),
        "land": (1, 0.55, 0.08, 20, 3, 0.1),
    }
    STEM = {"step": "step", "block.hit": "hit", "block.place": "place", "block.break": "break", "land": "land"}
    GAIN = {"cloth": 0.85, "metal": 0.85, "glass": 0.9, "plant": 0.85, "leaves": 0.9}  # material loudness trims
    lines.append(("# ---- Blocks and movement (materials.cfg picks the material) ----", None, None))
    per_event = {}
    for ev, (count, gain, pitch, rng_, voices, gap) in EV.items():
        lines.append((f"# {ev}", None, None))
        for mat in MATERIALS:
            event = STEM[ev]
            n = EXTRA.get(mat, {}).get(event, count)
            files = w.many(f"{event}_{mat}", n, lambda r, m=mat, e=event: mat_event(m, e, r))
            per_event.setdefault(ev, {})[mat] = files
            g = round(gain * GAIN.get(mat, 1.0), 2)
            cue(f"{ev}.{mat}", files, gain=g, pitch=pitch, range=rng_, voices=voices, gap=gap)
        # Generic parent: dirt-ish for movement, stone for blocks.
        parent = "dirt" if ev in ("step", "land") else "stone"
        cue(ev, per_event[ev][parent], gain=gain, pitch=pitch, range=rng_, voices=voices, gap=gap)
    # Fluids: steps and landings in water/lava are splashes; breaking/placing a fluid is silent-ish.
    lines.append(("# Fluids (materials water and lava)", None, None))
    splash_w = w.many("splash_water", 2, s_splash_water)
    splash_l = w.many("splash_lava", 2, s_splash_lava)
    swim = w.many("swim", 3, s_swim)
    cue("splash", splash_w, gain=0.6, pitch=0.1, range=24, voices=4, gap=0.1)
    cue("splash.water", splash_w, gain=0.6, pitch=0.1, range=24, voices=4, gap=0.1)
    cue("splash.lava", splash_l, gain=0.55, pitch=0.08, range=24, voices=3, gap=0.15)
    cue("swim", swim, gain=0.4, pitch=0.1, range=16, voices=3, gap=0.2)
    cue("step.water", swim, gain=0.3, pitch=0.12, range=16, voices=3, gap=0.15)
    cue("step.lava", splash_l, gain=0.3, pitch=0.1, range=16, voices=2, gap=0.2)
    cue("land.water", splash_w, gain=0.5, pitch=0.1, range=20, voices=3, gap=0.1)
    cue("land.lava", splash_l, gain=0.5, pitch=0.1, range=20, voices=2, gap=0.1)
    cue("block.place.water", splash_w, gain=0.35, pitch=0.12, range=16, voices=2, gap=0.1)
    cue("block.place.lava", splash_l, gain=0.35, pitch=0.1, range=16, voices=2, gap=0.1)

    lines.append(("# ---- Combat ----", None, None))
    cue("combat.swing", w.many("swing", 3, s_swing), gain=0.45, pitch=0.12, range=16, voices=4, gap=0.05)
    cue("combat.hit", w.many("combat_hit", 3, s_combat_hit), gain=0.7, pitch=0.1, range=24, voices=4, gap=0.04)
    cue("bow.draw", [w.add("bow_draw.wav", s_bow_draw)], gain=0.5, pitch=0.05, range=16, voices=2, gap=0.1)
    cue("bow.shoot", [w.add("bow_shoot.wav", s_bow_shoot)], gain=0.6, pitch=0.08, range=24, voices=3, gap=0.05)
    cue("arrow.hit", w.many("arrow_hit", 2, s_arrow_hit), gain=0.65, pitch=0.1, range=24, voices=4, gap=0.03)

    lines.append(("# ---- Player ----", None, None))
    hurt = [w.add(f"player_hurt_{v + 1}.wav", s_player_hurt, v) for v in range(2)]
    cue("player.hurt", hurt, gain=0.7, pitch=0.06, range=24, voices=2, gap=0.15)
    cue("player.death", [w.add("player_death.wav", s_player_death)], gain=0.75, pitch=0.03, range=32, voices=1, gap=0.5)

    lines.append(("# ---- Creatures: one voice family per archetype ----", None, None))
    fam_files = {}
    for fam, fn in VOICES.items():
        idle = [w.add(f"{fam}_idle_{v + 1}.wav", fn, "idle", v) for v in range(2)]
        hurts = [w.add(f"{fam}_hurt_{v + 1}.wav", fn, "hurt", v) for v in range(VOICE_HURTS.get(fam, 1))]
        death = [w.add(f"{fam}_death.wav", fn, "death", 0)]
        fam_files[fam] = (idle, hurts, death)
        if fam in PURE_TONES:  # near-sine voices in the ear's most sensitive band: 3 dB down
            for f in idle + hurts + death:
                w.files[f] = w.files[f] * 10 ** (-3.0 / 20.0)
    # Generic fallbacks for archetypes without lines of their own.
    idle, hurts, death = fam_files["squeak"]
    cue("creature.idle", idle, gain=0.35, pitch=0.12, range=16, voices=4, gap=0.3)
    cue("creature.hurt", hurts, gain=0.55, pitch=0.1, range=20, voices=4, gap=0.1)
    cue("creature.death", death, gain=0.6, pitch=0.08, range=24, voices=3, gap=0.2)
    for name, fam, ig, hg, pv in ARCHETYPES:
        idle, hurts, death = fam_files[fam]
        cue(f"creature.idle.{name}", idle, gain=ig, pitch=pv, range=16, voices=3, gap=0.4)
        cue(f"creature.hurt.{name}", hurts, gain=hg, pitch=pv, range=20, voices=3, gap=0.1)
        cue(f"creature.death.{name}", death, gain=round(hg + 0.05, 2), pitch=pv, range=24, voices=2, gap=0.2)

    lines.append(("# ---- Items and containers ----", None, None))
    cue("item.pickup", w.many("pickup", 2, s_pickup), gain=0.4, pitch=0.12, range=12, voices=4, gap=0.04)
    cue("item.drop", [w.add("drop.wav", s_drop)], gain=0.45, pitch=0.1, range=16, voices=3, gap=0.05)
    cue("eat", w.many("eat", 3, s_eat), gain=0.55, pitch=0.1, range=16, voices=2, gap=0.15)
    cue("tool.break", [w.add("tool_break.wav", s_tool_break)], gain=0.6, pitch=0.06, range=16, voices=2, gap=0.2)
    cue("container.open", [w.add("container_open.wav", s_container_open)], gain=0.55, pitch=0.06, range=16, voices=2, gap=0.1)
    cue("container.close", [w.add("container_close.wav", s_container_close)], gain=0.55, pitch=0.06, range=16, voices=2, gap=0.1)

    lines.append(("# ---- UI (played centred, not in the world) ----", None, None))
    cue("ui.click", [w.add("ui_click.wav", s_ui_click)], gain=0.4, pitch=0.03, voices=4, gap=0.03)
    cue("ui.hover", [w.add("ui_hover.wav", s_ui_hover)], gain=0.15, pitch=0.03, voices=2, gap=0.05)
    cue("ui.open", [w.add("ui_open.wav", s_ui_open)], gain=0.4, pitch=0.0, voices=2, gap=0.08)
    cue("ui.close", [w.add("ui_close.wav", s_ui_close)], gain=0.4, pitch=0.0, voices=2, gap=0.08)
    cue("ui.craft", [w.add("ui_craft.wav", s_ui_craft)], gain=0.45, pitch=0.0, voices=2, gap=0.1)
    cue("ui.error", [w.add("ui_error.wav", s_ui_error)], gain=0.4, pitch=0.0, voices=2, gap=0.15)

    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):  # stale files from an earlier run
        if f.endswith(".wav") and f not in w.files:
            os.remove(os.path.join(out, f))
    for fname, x in w.files.items():
        write_wav(os.path.join(out, fname), x)
    write_cfg(os.path.join(out, "sounds.cfg"), lines)
    return w.files, lines


def write_cfg(path, lines):
    width = max(len(n) for n, f, _ in lines if f is not None)
    out = [
        "# Sound effects (dc/audio/sfx.hpp). Generated by tools/sfx/make_sounds.py: edit",
        "# the generator, not this file.",
        "#   name = file [file ...] [gain=..] [pitch=..] [range=..] [voices=..] [gap=..]",
        "# A name without a line falls back to its parent (step.gravel -> step).",
        "",
    ]
    for name, files, o in lines:
        if files is None:
            if out[-1] != "":
                out.append("")
            out.append(name)
            continue
        out.append(f"{name:<{width}} = {' '.join(files)} {o}".rstrip())
    with open(path, "w", newline="\n") as f:
        f.write("\n".join(out) + "\n")


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=os.path.join(here, "..", "..", "game", "assets", "sounds"))
    ap.add_argument("--table", action="store_true", help="print each file's duration and peak")
    a = ap.parse_args()
    out = os.path.normpath(a.out)
    files, lines = generate(out)
    total = 0
    clipped = []
    for fname in sorted(files):
        x = files[fname]
        size = os.path.getsize(os.path.join(out, fname))
        total += size
        peak = 20 * math.log10(np.max(np.abs(x)) + 1e-12)
        if peak >= -0.1:
            clipped.append(fname)
        if a.table:
            print(f"{fname:<26} {len(x) / SR:6.3f} s  {peak:6.2f} dBFS")
    cues = sum(1 for _, f, _ in lines if f is not None)
    print(f"{len(files)} files, {cues} cues, {total / 1e6:.2f} MB in {out}")
    if clipped:
        raise SystemExit(f"clipping: {clipped}")


if __name__ == "__main__":
    main()
