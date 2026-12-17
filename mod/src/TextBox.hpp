// Multi-line text box model (port of the behaviour of Minecraft's MultiLineEditBox as the notebook uses it):
// word wrap at a pixel width, cursor + selection, 1024 character limit, 14 line limit.
// Pure logic: the caller supplies a Measure function for text width, so it runs in host tests and with any font.
#pragma once
#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Utf.hpp"

namespace nb {

class TextBox {
public:
    using Measure = std::function<float(std::u32string_view)>;
    struct Line {
        size_t begin, end;  // code point range; a hard line break ('\n') belongs to the line it ends
    };

    TextBox(float width, Measure measure, size_t charLimit = 1024, size_t lineLimit = 14)
        : mWidth(width), mMeasure(std::move(measure)), mCharLimit(charLimit), mLineLimit(lineLimit) {
        reflow();
    }

    // ---- content
    void setValue(std::string_view utf8) {
        mText = clean(utf::decode(utf8), true);
        while (utf::utf16Length(mText) > mCharLimit) mText.pop_back();
        mCursor = mAnchor = mText.size();
        mPreferredX = -1;
        reflow();
    }
    std::string value() const { return utf::encode(mText); }
    size_t length() const { return mText.size(); }
    const std::vector<Line>& lines() const { return mLines; }
    // Text of one line as UTF-8, without its trailing line break.
    std::string lineText(size_t i) const {
        if (i >= mLines.size()) return {};
        const Line& l = mLines[i];
        size_t e = l.end;
        if (e > l.begin && mText[e - 1] == U'\n') --e;
        return utf::encode(std::u32string_view(mText).substr(l.begin, e - l.begin));
    }
    float width() const { return mWidth; }
    void setWidth(float w) {
        mWidth = w;
        reflow();
    }

    // ---- cursor and selection (code point indexes)
    size_t cursor() const { return mCursor; }
    bool hasSelection() const { return mCursor != mAnchor; }
    std::pair<size_t, size_t> selection() const { return {std::min(mCursor, mAnchor), std::max(mCursor, mAnchor)}; }
    std::string selectedText() const {
        const auto [a, b] = selection();
        return utf::encode(std::u32string_view(mText).substr(a, b - a));
    }

    size_t lineOf(size_t pos) const {
        for (size_t i = 0; i < mLines.size(); ++i)
            if (pos < mLines[i].end) return i;
        return mLines.size() - 1;
    }
    size_t cursorLine() const { return lineOf(mCursor); }
    // Pixel offset of the cursor from the left edge of its line.
    float cursorX() const { return xAt(cursorLine(), mCursor); }
    float xAt(size_t line, size_t pos) const {
        const Line& l = mLines[line];
        return width(std::u32string_view(mText).substr(l.begin, std::min(pos, l.end) - l.begin));
    }
    // Where a tap lands: the nearest character boundary on the given line at x pixels from its left edge.
    size_t indexAt(size_t line, float x) const {
        line = std::min(line, mLines.size() - 1);
        const Line& l = mLines[line];
        const size_t maxPos = maxPosOnLine(line);
        float w = 0;
        for (size_t k = l.begin; k < maxPos; ++k) {
            const float cw = charWidth(mText[k]);
            if (x < w + cw / 2) return k;
            w += cw;
        }
        return maxPos;
    }
    void setCursor(size_t pos, bool select = false) {
        mCursor = std::min(pos, mText.size());
        if (!select) mAnchor = mCursor;
        mPreferredX = -1;
    }
    void selectAll() {
        mAnchor = 0;
        mCursor = mText.size();
        mPreferredX = -1;
    }

    void left(bool select = false) {
        if (!select && hasSelection()) return setCursor(selection().first);
        setCursor(mCursor > 0 ? mCursor - 1 : 0, select);
    }
    void right(bool select = false) {
        if (!select && hasSelection()) return setCursor(selection().second);
        setCursor(mCursor + 1, select);
    }
    void home(bool select = false) { setCursor(mLines[cursorLine()].begin, select); }
    void end(bool select = false) { setCursor(maxPosOnLine(cursorLine()), select); }
    void up(bool select = false) { vertical(-1, select); }
    void down(bool select = false) { vertical(+1, select); }

    // ---- editing
    // Inserts text at the cursor (replacing the selection). Text that would break the character or line limit
    // is cut short; returns false when nothing could be inserted.
    bool insert(std::string_view utf8) {
        std::u32string ins = clean(utf::decode(utf8), true);
        const auto [s, e] = selection();
        const std::u32string head = mText.substr(0, s);
        const std::u32string tail = mText.substr(e);
        auto fits = [&](const std::u32string& cand) {
            return utf::utf16Length(cand) <= mCharLimit && wrap(cand).size() <= mLineLimit;
        };
        while (!ins.empty() && !fits(head + ins + tail)) ins.pop_back();
        if (ins.empty() && s == e) return false;
        mText = head + ins + tail;
        mCursor = mAnchor = s + ins.size();
        mPreferredX = -1;
        reflow();
        return !ins.empty();
    }
    void backspace() {
        if (hasSelection()) return eraseSelection();
        if (mCursor == 0) return;
        mText.erase(mCursor - 1, 1);
        --mCursor;
        mAnchor = mCursor;
        mPreferredX = -1;
        reflow();
    }
    void erase() {  // the Delete key
        if (hasSelection()) return eraseSelection();
        if (mCursor >= mText.size()) return;
        mText.erase(mCursor, 1);
        mPreferredX = -1;
        reflow();
    }
    std::string cutSelection() {
        std::string s = selectedText();
        eraseSelection();
        return s;
    }

private:
    float charWidth(char32_t c) const { return mMeasure(std::u32string_view(&c, 1)); }
    float width(std::u32string_view s) const {
        float w = 0;
        for (char32_t c : s) w += charWidth(c);
        return w;
    }

    // Drops '\r' and control characters. Tabs become spaces; newlines survive when `keepNewlines`, else become spaces.
    static std::u32string clean(std::u32string s, bool keepNewlines) {
        std::u32string out;
        for (char32_t c : s) {
            if (c == U'\r') continue;
            if (c == U'\t') c = U' ';
            if (c == U'\n' && !keepNewlines) c = U' ';
            if (c < 0x20 && c != U'\n') continue;
            out.push_back(c);
        }
        return out;
    }

    // Word wrap: break after the last space that fits, else in the middle of a long word. Trailing spaces may
    // hang past the edge. Text ending in '\n' gets an extra empty line, so the cursor has somewhere to sit.
    std::vector<Line> wrap(const std::u32string& t) const {
        std::vector<Line> out;
        const size_t npos = static_cast<size_t>(-1);
        size_t begin = 0, lastBreak = npos;
        float w = 0;
        for (size_t i = 0; i < t.size(); ++i) {
            const char32_t c = t[i];
            if (c == U'\n') {
                out.push_back({begin, i + 1});
                begin = i + 1;
                w = 0;
                lastBreak = npos;
                continue;
            }
            const float cw = charWidth(c);
            while (c != U' ' && w + cw > mWidth && i > begin) {
                const size_t brk = (lastBreak != npos && lastBreak > begin) ? lastBreak : i;
                out.push_back({begin, brk});
                begin = brk;
                lastBreak = npos;
                w = width(std::u32string_view(t).substr(begin, i - begin));
            }
            w += cw;
            if (c == U' ') lastBreak = i + 1;
        }
        out.push_back({begin, t.size()});
        return out;
    }
    void reflow() { mLines = wrap(mText); }

    // Furthest cursor position on a line: just before its line break, or the very end for the last line.
    size_t maxPosOnLine(size_t line) const {
        const Line& l = mLines[line];
        return (line + 1 < mLines.size() && l.end > l.begin) ? l.end - 1 : l.end;
    }
    void vertical(int dir, bool select) {
        const size_t line = cursorLine();
        if ((dir < 0 && line == 0) || (dir > 0 && line + 1 >= mLines.size())) {
            // Like Minecraft: up on the first line goes to the start, down on the last to the end.
            const float keep = mPreferredX;
            setCursor(dir < 0 ? 0 : mText.size(), select);
            mPreferredX = keep;
            return;
        }
        const float x = mPreferredX >= 0 ? mPreferredX : cursorX();
        const size_t target = indexAt(static_cast<size_t>(static_cast<int>(line) + dir), x);
        setCursor(target, select);
        mPreferredX = x;
    }
    void eraseSelection() {
        const auto [a, b] = selection();
        mText.erase(a, b - a);
        mCursor = mAnchor = a;
        mPreferredX = -1;
        reflow();
    }

    float mWidth;
    Measure mMeasure;
    size_t mCharLimit, mLineLimit;
    std::u32string mText;
    size_t mCursor = 0, mAnchor = 0;
    float mPreferredX = -1;
    std::vector<Line> mLines;
};

}  // namespace nb
