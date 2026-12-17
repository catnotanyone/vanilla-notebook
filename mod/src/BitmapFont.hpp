// The game's bitmap font (font/default8.png): a 128x120 sheet of 16 x 10 cells, each 8 wide and 12 high. Printable ASCII
// sits in ASCII order (the cell of 'A' is column 1 of row 4). A glyph is drawn from cell rows 3..10 (cap height 7 plus
// one row for descenders); its width is the rightmost lit column + 1, followed by one empty column. A space is 4 wide.
// This is the same font Java Minecraft draws and it is what the book screens use, so lowercase letters look right
// (the TTF in the game APK is the all-caps title font).
//
// Beyond ASCII: the same sheet also holds 57 accented letters and symbols in its first two and last two rows (cells
// 0..24 and 128..159, the layout of Java's ascii.png; `cellOf` maps them from Unicode). Every other character comes
// from the game's 256x256 "glyph pages" (font/glyph_XX.png, XX = the high byte of the code point in hex, 16x16 cells of
// 16x16 pixels), asked for through `setPageLoader` when first needed and drawn at half size so they sit next to the
// ASCII letters; what has no glyph anywhere is drawn as '?'.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

#include "Image.hpp"

namespace nb {

class BitmapFont {
public:
    static constexpr int kCellW = 8, kCellH = 12, kColumns = 16;
    static constexpr int kTop = 3, kRows = 8;  // glyph rows inside a cell
    static constexpr int kFirst = 0x20, kLast = 0x7E;
    static constexpr int kLineHeight = 9;    // pixels per text line in the book
    static constexpr int kSheetCells = 160;  // 16 columns x 10 rows
    static constexpr int kPageCell = 16;     // a vanilla glyph page cell, in page pixels

    using PageLoader = std::function<std::optional<Image>(int page)>;

    bool load(const Image& sheet) {
        mOk = false;
        if (sheet.w < kCellW * kColumns || sheet.h < kCellH * 8) return false;
        mSheet = sheet;
        for (int cell = 0; cell < kSheetCells; ++cell) {
            int maxX = -1;
            for (int x = 0; x < kCellW; ++x)
                for (int y = 0; y < kCellH; ++y)
                    if (alphaAt(cell, x, y) > 0) maxX = x;
            mWidth[cell] = maxX < 0 ? (cell == ' ' ? 3 : 0) : maxX + 1;
        }
        mOk = true;
        return true;
    }
    bool ok() const { return mOk; }

    // Where characters outside the sheet are looked for (set at start; called on the thread that measures / draws, the
    // page images and the glyphs cut from them are cached, a page that failed to load is not asked for again).
    void setPageLoader(PageLoader loader) {
        mLoader = std::move(loader);
        mPages.clear();
        mGlyphs.clear();
    }

    // The sheet cell of a character, or -1: printable ASCII is its own cell, the accented ones follow Java's layout.
    static int cellOf(char32_t cp) {
        if (cp >= kFirst && cp <= kLast) return static_cast<int>(cp);
        static constexpr char32_t kRow01[25] = {  // cells 0..24 (the rest of row 1 is not mapped)
            0x00C0, 0x00C1, 0x00C2, 0x00C8, 0x00CA, 0x00CB, 0x00CD, 0x00D3, 0x00D4, 0x00D5, 0x00DA, 0x00DF, 0x00E3,
            0x00F5, 0x011F, 0x0130, 0x0131, 0x0152, 0x0153, 0x015E, 0x015F, 0x0174, 0x0175, 0x017E, 0x0207};
        static constexpr char32_t kRow89[32] = {  // cells 128..159
            0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8,
            0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5, 0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2,
            0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00F8, 0x00A3, 0x00D8, 0x00D7, 0x0192};
        for (int i = 0; i < 25; ++i)
            if (kRow01[i] == cp) return i;
        for (int i = 0; i < 32; ++i)
            if (kRow89[i] == cp) return 128 + i;
        return -1;
    }

    // True when `cp` has a picture of its own (a sheet cell with ink, or a glyph on a page); false -> drawn as '?'.
    bool has(char32_t cp) const { return kind(cp) != Kind::Missing; }

    // Pixels from one pen position to the next, gap included.
    int advance(char32_t cp) const {
        if (!mOk) return 6;
        switch (kind(cp)) {
            case Kind::Sheet: return mWidth[cellOf(cp)] + 1;
            case Kind::Page: return pageGlyph(cp)->width + 1;
            case Kind::Missing: break;
        }
        return mWidth['?'] + 1;
    }
    int textWidth(std::u32string_view s) const {
        int w = 0;
        for (char32_t c : s) w += advance(c);
        return w;
    }

    // One glyph of `cp` (of '?' when it has none) tinted with `argb`, scaled by an integer factor. Empty image for a
    // space or a missing sheet.
    Image glyph(char32_t cp, uint32_t argb, int scale) const {
        if (!mOk || scale < 1) return Image{};
        const Kind k = kind(cp);
        if (k == Kind::Missing) cp = U'?';
        if (cp == U' ') return Image{};
        const uint8_t r = (argb >> 16) & 0xFF, gr = (argb >> 8) & 0xFF, b = argb & 0xFF, ca = (argb >> 24) & 0xFF;
        Image g;
        if (k == Kind::Page) {
            const PageGlyph* pg = pageGlyph(cp);
            g = Image::blank(pg->width, kRows);
            for (int y = 0; y < kRows; ++y)
                for (int x = 0; x < pg->width; ++x) {
                    uint8_t* px = &g.rgba[(static_cast<size_t>(y) * pg->width + x) * 4];
                    px[0] = r; px[1] = gr; px[2] = b;
                    px[3] = static_cast<uint8_t>(pg->alpha[static_cast<size_t>(y) * pg->width + x] * ca / 255);
                }
        } else {
            const int cell = cellOf(cp);
            const int gw = mWidth[cell];
            if (gw <= 0) return Image{};
            g = Image::blank(gw, kRows);
            for (int y = 0; y < kRows; ++y)
                for (int x = 0; x < gw; ++x) {
                    const int a = alphaAt(cell, x, kTop + y) * ca / 255;
                    uint8_t* px = &g.rgba[(static_cast<size_t>(y) * gw + x) * 4];
                    px[0] = r; px[1] = gr; px[2] = b; px[3] = static_cast<uint8_t>(a);
                }
        }
        return scaleInt(g, scale);
    }

private:
    enum class Kind { Sheet, Page, Missing };
    struct PageGlyph {
        int width = 0;               // in drawn pixels (half the page pixels, rounded up); 0 = no glyph
        std::vector<uint8_t> alpha;  // width * kRows
    };

    Kind kind(char32_t cp) const {
        if (!mOk) return Kind::Missing;
        if (const int cell = cellOf(cp); cell >= 0 && (mWidth[cell] > 0 || cp == U' ')) return Kind::Sheet;
        return pageGlyph(cp) ? Kind::Page : Kind::Missing;
    }

    // A glyph from a page, cut out and halved (each drawn pixel is the mean of a 2x2 block of page pixels), cached.
    // A page may be larger than 256x256 (a retextured pack): the cell is then sampled at its own resolution.
    const PageGlyph* pageGlyph(char32_t cp) const {
        if (!mLoader || cp > 0xFFFF || (cp >= kFirst && cp <= kLast)) return nullptr;
        if (const auto it = mGlyphs.find(cp); it != mGlyphs.end()) return it->second.width > 0 ? &it->second : nullptr;
        PageGlyph out;
        const int page = static_cast<int>(cp >> 8), cell = static_cast<int>(cp & 0xFF);
        auto pit = mPages.find(page);
        if (pit == mPages.end()) {
            std::optional<Image> img = mLoader(page);
            if (img && (img->empty() || img->w < kPageCell * 16 || img->h < kPageCell * 16)) img.reset();
            pit = mPages.emplace(page, std::move(img)).first;
        }
        if (pit->second) {
            const Image& pg = *pit->second;
            const int cw = pg.w / 16, ch = pg.h / 16;
            const int x0 = (cell % 16) * cw, y0 = (cell / 16) * ch;
            int maxX = -1;
            for (int x = 0; x < cw; ++x)
                for (int y = 0; y < ch; ++y)
                    if (pg.px(x0 + x, y0 + y)[3] > 0) maxX = x;
            if (maxX >= 0) {
                out.width = std::max(1, ((maxX + 1) * kPageCell / cw + 1) / 2);
                out.alpha.assign(static_cast<size_t>(out.width) * kRows, 0);
                for (int y = 0; y < kRows; ++y)
                    for (int x = 0; x < out.width; ++x) {
                        int sum = 0, n = 0;
                        for (int dy = 0; dy < 2; ++dy)
                            for (int dx = 0; dx < 2; ++dx) {
                                const int sx = (x * 2 + dx) * cw / kPageCell, sy = (y * 2 + dy) * ch / kPageCell;
                                if (sx < cw && sy < ch) {
                                    sum += pg.px(x0 + sx, y0 + sy)[3];
                                    ++n;
                                }
                            }
                        out.alpha[static_cast<size_t>(y) * out.width + x] = static_cast<uint8_t>(n ? sum / n : 0);
                    }
            }
        }
        const auto ins = mGlyphs.emplace(cp, std::move(out));
        return ins.first->second.width > 0 ? &ins.first->second : nullptr;
    }

    int alphaAt(int cell, int x, int y) const {
        const int px = (cell % kColumns) * kCellW + x;
        const int py = (cell / kColumns) * kCellH + y;
        if (px >= mSheet.w || py >= mSheet.h) return 0;
        return mSheet.rgba[(static_cast<size_t>(py) * mSheet.w + px) * 4 + 3];
    }

    Image mSheet;
    std::array<int, kSheetCells> mWidth{};
    bool mOk = false;
    PageLoader mLoader;
    mutable std::map<int, std::optional<Image>> mPages;
    mutable std::map<char32_t, PageGlyph> mGlyphs;
};

}  // namespace nb
