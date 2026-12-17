#!/usr/bin/env python3
"""Reference decoder for the game's FSB5 sound files (FMOD FADPCM / PCM16), used to cross-check mod/src/Fsb5.hpp and to
listen to the official sounds on a computer:

    python3 tools/sounds/fsb5_decode.py open_flip1.fsb [out.wav]

Port of the FADPCM routine of vgmstream (src/coding/fadpcm_decoder.c, ISC licence) and its FSB5 header parsing.
"""
import struct
import sys
import wave

COEFS = [(0, 0), (60, 0), (122, 60), (115, 52), (98, 55), (0, 0), (0, 0), (0, 0)]
RATES = {1: 8000, 2: 11000, 3: 11025, 4: 16000, 5: 22050, 6: 24000, 7: 32000, 8: 44100, 9: 48000, 10: 96000}


def clamp16(v):
    return max(-32768, min(32767, v))


def s32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v & 0x80000000 else v


def decode_frame(frame):
    coefs, shifts = struct.unpack_from("<II", frame, 0)
    hist1, hist2 = struct.unpack_from("<hh", frame, 8)
    out = []
    for i in range(8):
        index = ((coefs >> (i * 4)) & 0xF) % 7
        shift = 22 - ((shifts >> (i * 4)) & 0xF)
        c1, c2 = COEFS[index]
        for j in range(4):
            nibbles = struct.unpack_from("<I", frame, 0x0C + 0x10 * i + 4 * j)[0]
            for k in range(8):
                v = (nibbles >> (k * 4)) & 0xF
                v = s32(v << 28) >> shift
                v = clamp16((v - hist2 * c2 + hist1 * c1) >> 6)
                out.append(v)
                hist2, hist1 = hist1, v
    return out


def decode(data):
    magic, version, count, sh_size, name_size, data_size, codec = struct.unpack_from("<4sIIIIII", data, 0)
    if magic != b"FSB5":
        raise ValueError("not an FSB5 file")
    base = 0x3C if version == 1 else 0x40
    lo, hi = struct.unpack_from("<II", data, base)
    rate = RATES.get((lo >> 1) & 0xF, 0)
    channels = {0: 1, 1: 2}.get((lo >> 5) & 3)
    samples = hi >> 2
    offset = ((lo >> 7) | ((hi & 3) << 25)) * 32
    p = base + 8
    more = lo & 1
    while more:
        info = struct.unpack_from("<I", data, p)[0]
        more, size, kind = info & 1, (info >> 1) & 0xFFFFFF, info >> 25
        if kind == 2:
            rate = struct.unpack_from("<I", data, p + 4)[0]
        p += 4 + size
    start = base + sh_size + name_size + offset
    pcm = []
    if codec == 0x10:
        frames = (samples + 255) // 256 * channels  # `samples` counts one channel; frames alternate between channels
        per_channel = [[] for _ in range(channels)]
        for f in range(frames):
            ch = f % channels
            at = start + f * 0x8C
            per_channel[ch] += decode_frame(data[at:at + 0x8C])
        n = min(samples, min(len(c) for c in per_channel))
        for i in range(n):
            for c in per_channel:
                pcm.append(c[i])
    elif codec == 2:
        pcm = list(struct.unpack_from("<%dh" % (samples * channels), data, start))
    else:
        raise ValueError("unsupported codec 0x%x" % codec)
    return rate, channels, pcm


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    rate, channels, pcm = decode(open(sys.argv[1], "rb").read())
    print(f"{rate} Hz, {channels} ch, {len(pcm) // channels} samples, peak {max(abs(v) for v in pcm)}")
    if len(sys.argv) > 2:
        with wave.open(sys.argv[2], "wb") as w:
            w.setnchannels(channels)
            w.setsampwidth(2)
            w.setframerate(rate)
            w.writeframes(struct.pack("<%dh" % len(pcm), *pcm))
