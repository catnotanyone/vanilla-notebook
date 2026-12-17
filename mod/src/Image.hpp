// RGBA images: PNG decoding (stb_image) and the few operations the book screen needs
// (crop, integer upscale, 9-slice to a size, premultiply). Pixel art stays crisp: nearest-neighbour only.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Json.hpp"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-value"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_FAILURE_STRINGS
#include "../third_party/stb_image.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace nb {

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;  // w*h*4, straight (not premultiplied) alpha unless premultiplied() was applied

    bool empty() const { return w <= 0 || h <= 0 || rgba.size() != static_cast<size_t>(w) * h * 4; }
    uint8_t* px(int x, int y) { return &rgba[(static_cast<size_t>(y) * w + x) * 4]; }
    const uint8_t* px(int x, int y) const { return &rgba[(static_cast<size_t>(y) * w + x) * 4]; }

    static Image blank(int w, int h) {
        Image i;
        i.w = w;
        i.h = h;
        i.rgba.assign(static_cast<size_t>(w) * h * 4, 0);
        return i;
    }
};

inline std::optional<Image> decodePng(const uint8_t* data, size_t size) {
    if (size > 0x7FFFFFFF) return std::nullopt;
    int w = 0, h = 0, comp = 0;
    stbi_uc* p = stbi_load_from_memory(data, static_cast<int>(size), &w, &h, &comp, 4);
    if (!p) return std::nullopt;
    Image img;
    img.w = w;
    img.h = h;
    img.rgba.assign(p, p + static_cast<size_t>(w) * h * 4);
    stbi_image_free(p);
    return img;
}
inline std::optional<Image> decodePng(const std::vector<uint8_t>& v) { return decodePng(v.data(), v.size()); }

inline Image crop(const Image& src, int x, int y, int w, int h) {
    Image out = Image::blank(w, h);
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            const int sx = x + i, sy = y + j;
            if (sx >= 0 && sy >= 0 && sx < src.w && sy < src.h) std::memcpy(out.px(i, j), src.px(sx, sy), 4);
        }
    return out;
}

// Stretches (or shrinks) with nearest-neighbour sampling into a w x h image.
inline Image resizeNearest(const Image& src, int w, int h) {
    Image out = Image::blank(w, h);
    if (src.empty() || w <= 0 || h <= 0) return out;
    for (int j = 0; j < h; ++j) {
        const int sy = std::min(src.h - 1, static_cast<int>((static_cast<int64_t>(j) * src.h) / h));
        for (int i = 0; i < w; ++i) {
            const int sx = std::min(src.w - 1, static_cast<int>((static_cast<int64_t>(i) * src.w) / w));
            std::memcpy(out.px(i, j), src.px(sx, sy), 4);
        }
    }
    return out;
}

inline Image scaleInt(const Image& src, int factor) { return resizeNearest(src, src.w * factor, src.h * factor); }

struct Borders {
    int left = 0, top = 0, right = 0, bottom = 0;  // in source pixels
};

// Bedrock's `nineslice_size` is a number (all sides) or [left, top, right, bottom]; `tiled` is read but the
// book art is stretched either way.
struct NineSlice {
    Borders b;
    bool tiled = false;
};

inline std::optional<NineSlice> parseNineSlice(std::string_view text) {
    auto v = json::parse(text);
    if (!v || v->type != json::Value::Type::Object) return std::nullopt;
    NineSlice ns;
    if (const auto* t = v->find("tiled"); t && t->type == json::Value::Type::Bool) ns.tiled = t->b;
    const auto* s = v->find("nineslice_size");
    if (!s) return std::nullopt;
    if (s->type == json::Value::Type::Number) {
        const int n = static_cast<int>(s->num);
        ns.b = {n, n, n, n};
    } else if (s->type == json::Value::Type::Array && s->arr.size() == 4) {
        for (const auto& e : s->arr)
            if (e.type != json::Value::Type::Number) return std::nullopt;
        ns.b = {static_cast<int>(s->arr[0].num), static_cast<int>(s->arr[1].num), static_cast<int>(s->arr[2].num),
                static_cast<int>(s->arr[3].num)};
    } else {
        return std::nullopt;
    }
    return ns;
}

// 9-slice to outW x outH. The borders are scaled up by `scale` (nearest); the edges and the middle stretch.
// If the target is smaller than the two borders put together, the borders shrink to fit.
inline Image nineSlice(const Image& src, const Borders& b, int scale, int outW, int outH) {
    Image out = Image::blank(outW, outH);
    if (src.empty() || outW <= 0 || outH <= 0) return out;
    int dl = b.left * scale, dr = b.right * scale, dt = b.top * scale, db = b.bottom * scale;
    if (dl + dr > outW) { dl = outW * dl / std::max(1, dl + dr); dr = outW - dl; }
    if (dt + db > outH) { dt = outH * dt / std::max(1, dt + db); db = outH - dt; }
    const int sx[4] = {0, b.left, src.w - b.right, src.w};
    const int sy[4] = {0, b.top, src.h - b.bottom, src.h};
    const int dx[4] = {0, dl, outW - dr, outW};
    const int dy[4] = {0, dt, outH - db, outH};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            int srcX = sx[c], srcW = sx[c + 1] - sx[c];
            int srcY = sy[r], srcH = sy[r + 1] - sy[r];
            // Like the game: when the borders use up the whole texture (28 px with 14 px borders), the middle
            // stretches the single pixel row/column at the border.
            if (c == 1 && srcW <= 0) { srcX = std::clamp(b.left, 0, src.w - 1); srcW = 1; }
            if (r == 1 && srcH <= 0) { srcY = std::clamp(b.top, 0, src.h - 1); srcH = 1; }
            const int dw = dx[c + 1] - dx[c], dh = dy[r + 1] - dy[r];
            if (srcW <= 0 || srcH <= 0 || dw <= 0 || dh <= 0) continue;
            const Image part = resizeNearest(crop(src, srcX, srcY, srcW, srcH), dw, dh);
            for (int j = 0; j < dh; ++j) std::memcpy(out.px(dx[c], dy[r] + j), part.px(0, j), static_cast<size_t>(dw) * 4);
        }
    return out;
}

// The overlay turns the bytes into an ARGB_8888 bitmap, which Android treats as premultiplied.
inline Image premultiplied(Image img) {
    for (size_t i = 0; i + 3 < img.rgba.size(); i += 4) {
        const unsigned a = img.rgba[i + 3];
        if (a == 255) continue;
        img.rgba[i] = static_cast<uint8_t>((img.rgba[i] * a + 127) / 255);
        img.rgba[i + 1] = static_cast<uint8_t>((img.rgba[i + 1] * a + 127) / 255);
        img.rgba[i + 2] = static_cast<uint8_t>((img.rgba[i + 2] * a + 127) / 255);
    }
    return img;
}

}  // namespace nb
