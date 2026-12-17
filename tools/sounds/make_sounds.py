#!/usr/bin/env python3
"""Synthesises the notebook's own sounds (pure Python, no dependencies, deterministic):

    python3 tools/sounds/make_sounds.py            writes sounds/notebook/{open,close,flip,click}.wav into the resource pack

16-bit mono WAV at 22.05 kHz, each well under 20 KB. They are made from filtered noise (paper), a short low thump
(the cover) and a tick (a button), not taken from the game, so there is nothing of Mojang's in them.
Listen to them and change the numbers at will; the mod only needs the four file names.
"""
import math
import random
import struct
import wave
from pathlib import Path

RATE = 22050
OUT = Path(__file__).resolve().parents[2] / "mod/resources/minecraft_resource_packs/notebook/sounds/notebook"


def noise(n, rng):
    return [rng.uniform(-1.0, 1.0) for _ in range(n)]


def lowpass(x, k):
    """one-pole low pass, k in (0,1): smaller = duller"""
    y, out = 0.0, []
    for v in x:
        y += k * (v - y)
        out.append(y)
    return out


def highpass(x, k):
    low = lowpass(x, k)
    return [a - b for a, b in zip(x, low)]


def env(n, attack, decay_tau):
    """quick linear attack (seconds), then exponential decay with time constant decay_tau (seconds)"""
    a = max(1, int(attack * RATE))
    return [(i / a if i < a else 1.0) * math.exp(-(i - a if i >= a else 0) / (decay_tau * RATE)) for i in range(n)]


def thump(n, freq, tau):
    return [math.sin(2 * math.pi * freq * i / RATE) * math.exp(-i / (tau * RATE)) for i in range(n)]


def mix(*tracks):
    n = max(len(t) for t in tracks)
    out = [0.0] * n
    for t in tracks:
        for i, v in enumerate(t):
            out[i] += v
    return out


def scaled(x, g):
    return [v * g for v in x]


def delayed(x, seconds):
    return [0.0] * int(seconds * RATE) + x


def rustle(rng, seconds, loud, dull, tau):
    n = int(seconds * RATE)
    body = highpass(lowpass(noise(n, rng), dull), 0.02)
    return scaled([a * b for a, b in zip(body, env(n, 0.004, tau))], loud)


def save(name, samples, peak=0.85):
    top = max(1e-9, max(abs(v) for v in samples))
    fade = int(0.008 * RATE)
    data = []
    for i, v in enumerate(samples):
        v = v / top * peak
        if i > len(samples) - fade:
            v *= (len(samples) - i) / fade
        data.append(int(max(-1.0, min(1.0, v)) * 32767))
    OUT.mkdir(parents=True, exist_ok=True)
    with wave.open(str(OUT / name), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(struct.pack("<%dh" % len(data), *data))
    print(f"{name}: {len(data) / RATE * 1000:.0f} ms, {OUT / name}")


def main():
    rng = random.Random(1234)
    # opening the cover: a soft thump and a rustle of pages
    save("open.wav", mix(scaled(thump(int(0.22 * RATE), 85, 0.07), 0.9), delayed(rustle(rng, 0.30, 0.8, 0.35, 0.09), 0.03)))
    # closing: a lower, shorter thump with a little paper
    save("close.wav", mix(scaled(thump(int(0.2 * RATE), 70, 0.06), 1.0), delayed(rustle(rng, 0.16, 0.45, 0.25, 0.05), 0.02)))
    # turning a page: two swishes of paper
    save("flip.wav", mix(rustle(rng, 0.17, 0.9, 0.5, 0.055), delayed(rustle(rng, 0.12, 0.5, 0.4, 0.04), 0.07)))
    # a button: a short, dry tick
    tick = [math.sin(2 * math.pi * 1700 * i / RATE) * math.exp(-i / (0.006 * RATE)) for i in range(int(0.04 * RATE))]
    save("click.wav", mix(tick, scaled(rustle(rng, 0.03, 0.25, 0.6, 0.01), 0.5)), peak=0.6)


if __name__ == "__main__":
    main()
