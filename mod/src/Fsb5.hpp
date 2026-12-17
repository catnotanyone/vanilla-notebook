// FMOD's FSB5 sound banks, as the game ships them (sounds/**/*.fsb): one sound each, FADPCM or PCM16, mono or stereo.
// Decoding them lets the notebook play the game's own sounds without shipping any: the mod reads the .fsb from the
// installed APK, decodes it to PCM and writes a WAV for Android's SoundPool (see SoundPlayer.hpp).
//
// Header layout (little endian): "FSB5", version (0 or 1), sample count, sample header bytes, name table bytes, data
// bytes, codec (0x02 PCM16, 0x10 FADPCM), then 0x1C (version 0: 0x20) bytes of ids; the sample header follows: a u64 with
// bit 0 "extra chunks follow", bits 1-4 frequency index, bits 5-6 channels, bits 7-33 data offset / 32, bits 34-63 sample
// count, then chunks (u32: bit 0 more, bits 1-24 size, bits 25-31 type; type 2 is the exact frequency).
// FADPCM is XA/PSX-style ADPCM in 0x8C byte frames of 256 samples (12 byte header, 8 sets of 32 samples); a stereo
// sound alternates one frame per channel. Port of vgmstream's fadpcm_decoder.c (ISC licence); tools/sounds/fsb5_decode.py
// is an independent Python port used to cross-check this one.
#pragma once
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace nb {

struct Pcm {
    int rate = 0;
    int channels = 0;
    std::vector<int16_t> samples;  // interleaved
    size_t frames() const { return channels ? samples.size() / static_cast<size_t>(channels) : 0; }
};

namespace fsb5_detail {

inline uint32_t u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
inline int16_t s16(const uint8_t* p) { return static_cast<int16_t>(static_cast<uint16_t>(p[0] | (p[1] << 8))); }
inline int32_t clamp16(int32_t v) { return std::max(-32768, std::min(32767, v)); }

// One 0x8C byte frame -> 256 samples.
inline void decodeFadpcmFrame(const uint8_t* frame, int16_t* out) {
    static const int kCoefs[8][2] = {{0, 0}, {60, 0}, {122, 60}, {115, 52}, {98, 55}, {0, 0}, {0, 0}, {0, 0}};
    const uint32_t coefs = u32(frame), shifts = u32(frame + 4);
    int32_t hist1 = s16(frame + 8), hist2 = s16(frame + 10);
    int n = 0;
    for (int i = 0; i < 8; ++i) {
        const int index = static_cast<int>((coefs >> (i * 4)) & 0x0F) % 7;
        const int shift = 22 - static_cast<int>((shifts >> (i * 4)) & 0x0F);
        const int coef1 = kCoefs[index][0], coef2 = kCoefs[index][1];
        for (int j = 0; j < 4; ++j) {
            const uint32_t nibbles = u32(frame + 0x0C + 0x10 * i + 4 * j);
            for (int k = 0; k < 8; ++k) {
                int32_t s = static_cast<int32_t>(((nibbles >> (k * 4)) & 0x0F) << 28) >> shift;  // sign extend + scale
                s = clamp16((s - hist2 * coef2 + hist1 * coef1) >> 6);
                out[n++] = static_cast<int16_t>(s);
                hist2 = hist1;
                hist1 = s;
            }
        }
    }
}

}  // namespace fsb5_detail

// The first (only) sound of an FSB5 file, or nullopt if it is not FSB5, damaged or uses another codec.
inline std::optional<Pcm> decodeFsb5(const std::vector<uint8_t>& d) {
    using namespace fsb5_detail;
    if (d.size() < 0x50 || d[0] != 'F' || d[1] != 'S' || d[2] != 'B' || d[3] != '5') return std::nullopt;
    const uint32_t version = u32(&d[4]), sampleHeaderBytes = u32(&d[12]), nameBytes = u32(&d[16]), codec = u32(&d[24]);
    if (version > 1 || u32(&d[8]) < 1) return std::nullopt;
    const size_t base = version == 1 ? 0x3C : 0x40;
    if (d.size() < base + 8) return std::nullopt;
    const uint32_t lo = u32(&d[base]), hi = u32(&d[base + 4]);
    static const int kRates[] = {4000, 8000, 11000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 96000};
    Pcm out;
    const uint32_t freqIndex = (lo >> 1) & 0x0F;
    out.rate = freqIndex < 11 ? kRates[freqIndex] : 0;
    switch ((lo >> 5) & 3) {
        case 0: out.channels = 1; break;
        case 1: out.channels = 2; break;
        default: return std::nullopt;
    }
    uint64_t frames = hi >> 2;
    const uint64_t dataOffset = (static_cast<uint64_t>(lo >> 7) | (static_cast<uint64_t>(hi & 3) << 25)) * 32;
    size_t p = base + 8;
    for (bool more = lo & 1; more;) {  // extra chunks
        if (p + 4 > d.size()) return std::nullopt;
        const uint32_t info = u32(&d[p]);
        const uint32_t size = (info >> 1) & 0xFFFFFF, type = info >> 25;
        if (p + 4 + size > d.size()) return std::nullopt;
        if (type == 2 && size >= 4) out.rate = static_cast<int>(u32(&d[p + 4]));
        more = info & 1;
        p += 4 + size;
    }
    const uint64_t start = base + sampleHeaderBytes + nameBytes + dataOffset;
    if (out.rate < 4000 || out.rate > 192000 || frames == 0 || frames > 20000000 || start > d.size()) return std::nullopt;
    const size_t channels = static_cast<size_t>(out.channels);
    if (codec == 0x02) {  // PCM16
        if (start + frames * channels * 2 > d.size()) return std::nullopt;
        out.samples.resize(static_cast<size_t>(frames) * channels);
        for (size_t i = 0; i < out.samples.size(); ++i) out.samples[i] = s16(&d[static_cast<size_t>(start) + i * 2]);
        return out;
    }
    if (codec != 0x10) return std::nullopt;
    // the stereo click declares twice the samples its data holds: never read past the data block
    const uint64_t dataBytes = u32(&d[20]);
    frames = std::min<uint64_t>(frames, dataBytes / 0x8C / channels * 256);
    if (frames == 0) return std::nullopt;
    const size_t framesPerChannel = static_cast<size_t>((frames + 255) / 256);
    if (start + framesPerChannel * channels * 0x8C > d.size()) return std::nullopt;
    std::vector<std::vector<int16_t>> perChannel(channels, std::vector<int16_t>(framesPerChannel * 256));
    for (size_t f = 0; f < framesPerChannel * channels; ++f)
        decodeFadpcmFrame(&d[static_cast<size_t>(start) + f * 0x8C], perChannel[f % channels].data() + (f / channels) * 256);
    out.samples.resize(static_cast<size_t>(frames) * channels);
    for (size_t i = 0; i < static_cast<size_t>(frames); ++i)
        for (size_t c = 0; c < channels; ++c) out.samples[i * channels + c] = perChannel[c][i];
    return out;
}

// 16-bit PCM WAV file bytes.
inline std::vector<uint8_t> toWav(const Pcm& pcm) {
    std::vector<uint8_t> w;
    auto put32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) w.push_back(static_cast<uint8_t>(v >> (8 * i))); };
    auto put16 = [&](uint16_t v) { w.push_back(static_cast<uint8_t>(v)); w.push_back(static_cast<uint8_t>(v >> 8)); };
    const uint32_t dataBytes = static_cast<uint32_t>(pcm.samples.size() * 2);
    for (char c : std::string("RIFF")) w.push_back(static_cast<uint8_t>(c));
    put32(36 + dataBytes);
    for (char c : std::string("WAVEfmt ")) w.push_back(static_cast<uint8_t>(c));
    put32(16); put16(1); put16(static_cast<uint16_t>(pcm.channels)); put32(static_cast<uint32_t>(pcm.rate));
    put32(static_cast<uint32_t>(pcm.rate * pcm.channels * 2)); put16(static_cast<uint16_t>(pcm.channels * 2)); put16(16);
    for (char c : std::string("data")) w.push_back(static_cast<uint8_t>(c));
    put32(dataBytes);
    for (int16_t s : pcm.samples) put16(static_cast<uint16_t>(s));
    return w;
}

}  // namespace nb
