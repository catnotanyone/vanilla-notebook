// The notebook screen: the vanilla Bedrock book (ui/book_screen.json) as it is, a 320 x 207 two-page spread with
// the page edges, creases and spine that give it depth, plus the notebook's own column on the left (name field,
// new / rename / delete book, the book list). Pure logic, no Android: it turns the notebook model + touches +
// typed text into drawing operations (the mod draws them through the overlay) and back into model actions, so it
// runs in the host tests.
//
// All numbers are GUI units (one unit = `scale` pixels) and come from the vanilla book_screen.json:
//   book 320x207 at the top of a 231 high block; pages 160x207; text box 128x149 at (16 + 5, 23) / (16 + 160 - 5, 23);
//   page number label at y=13; pencil 19x18 and the page tools at y=173; arrows 24x24 at (7,174) / (289,174);
//   close button 14x14 at (292,7); spine 8 wide; edge and crease images as in `book_panel`.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "BitmapFont.hpp"
#include "Lang.hpp"
#include "Notebook.hpp"
#include "TextBox.hpp"
#include "Utf.hpp"

namespace nb {

struct UiRect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

// One thing to draw. Coordinates are in surface pixels.
struct UiOp {
    enum class Kind { Fill, Image, Text };
    Kind kind = Kind::Fill;
    float x = 0, y = 0, w = 0, h = 0;
    uint32_t color = 0;
    std::string tex;      // Image: "textures/ui/book_back"
    bool sliced = false;  // Image: 9-slice the texture to w x h pixels (else keep its size, scaled by the GUI scale)
    std::string text;     // Text: top-left corner at x,y; the glyph height is 8 * scale
};

class BookUi {
public:
    enum Widget : int {
        kNone = -1,
        kName = 0, kNewBook, kRename, kDelete, kScrollUp, kScrollDown,
        kBook0, kBook1, kBook2, kBook3, kBook4,
        kTextL, kTextR,      // the two page text boxes
        kPencilL, kPencilR,  // start editing a page
        kNewLine, kAdd, kDel,  // tools of the page being edited
        kPrev, kNext, kClose,
        kWidgetCount
    };
    enum class TouchKind { Down, Move, Up, Cancel };
    enum class Key { Backspace, Delete, Enter, Left, Right, Up, Down, Home, End, Back };
    enum class Focus { None, Page, Name };

    struct Outcome {
        bool redraw = false;
        bool close = false;
        int keyboard = 0;        // 1 = show the soft keyboard, -1 = hide it
        bool multiline = false;  // with keyboard == 1: the field takes line breaks (a page) or not (the name)
        int sound = 0;           // kSoundClick / kSoundFlip: a sound to play for this input
    };
    static constexpr int kSoundClick = 1, kSoundFlip = 2;

    static constexpr uint32_t kTextColor = 0xFF000000;        // $book_page_text_color
    static constexpr uint32_t kPageNumberColor = 0xFFBDA387;  // $book_page_number_color
    static constexpr float kBookW = 320, kBookH = 207, kBlockH = 231, kColumnW = 120;
    static constexpr float kTextPad = 2;  // units between the frame of the page being edited and its text

    BookUi(Notebook& nb, const BitmapFont& font)
        : mNb(nb), mFont(font),
          mBox{TextBox((128.0f - 2 * kTextPad) * 3, [this](std::u32string_view v) { return measure(v); }, Notebook::kPageLimit, 14),
               TextBox((128.0f - 2 * kTextPad) * 3, [this](std::u32string_view v) { return measure(v); }, Notebook::kPageLimit, 14)},
          mName(100.0f * 3, [this](std::u32string_view v) { return measure(v); }, Notebook::kNameLimit, 1) {}
    BookUi(const BookUi&) = delete;
    BookUi& operator=(const BookUi&) = delete;

    // ---- layout -------------------------------------------------------------------------------------------
    // Call whenever the surface size may have changed.
    void layout(float width, float height) {
        mW = width;
        mH = height;
        mScale = std::max(1, std::min(static_cast<int>(height / kBlockH), static_cast<int>(width / (kColumnW + kBookW))));
        const float s = static_cast<float>(mScale);
        mBookX = std::max((width / s - kBookW) / 2.0f, kColumnW);
        mBookY = std::max(0.0f, (height / s - kBlockH) / 2.0f);
        // unit -> pixel, relative to the book / to the block's top-left
        auto B = [&](float ux, float uy, float w, float h) { return UiRect{(mBookX + ux) * s, (mBookY + uy) * s, w * s, h * s}; };
        auto C = [&](float ux, float uy, float w, float h) { return UiRect{ux * s, (mBookY + uy) * s, w * s, h * s}; };
        mBookRect = B(0, 0, kBookW, kBookH);
        mRect[kName] = C(5, 5, 108, 20);
        mRect[kNewBook] = C(5, 30, 20, 20);
        mRect[kRename] = C(30, 30, 20, 20);
        mRect[kDelete] = C(55, 30, 20, 20);
        mRect[kScrollUp] = C(79, 30, 16, 20);
        mRect[kScrollDown] = C(97, 30, 16, 20);
        for (int i = 0; i < 5; ++i) mRect[kBook0 + i] = C(5, 55 + 25.0f * i, 108, 20);
        mRect[kTextL] = B(21, 23, 128, 149);
        mRect[kTextR] = B(171, 23, 128, 149);
        mRect[kPencilL] = B(kCenterL - 9.5f, 173, 19, 18);
        mRect[kPencilR] = B(kCenterR - 9.5f, 173, 19, 18);
        mRect[kPrev] = B(7, 174, 24, 24);
        mRect[kNext] = B(289, 174, 24, 24);
        mRect[kClose] = B(292, 7, 14, 14);
        mBox[0].setWidth((128.0f - 2 * kTextPad) * s);
        mBox[1].setWidth((128.0f - 2 * kTextPad) * s);
        mName.setWidth(100.0f * s);
        placeTools();
    }
    int scale() const { return mScale; }
    const UiRect& rect(int w) const { return mRect[w]; }
    const UiRect& bookRect() const { return mBookRect; }

    // ---- model sync ---------------------------------------------------------------------------------------
    size_t leftIndex() const { return mNb.pageIndex() & ~static_cast<size_t>(1); }
    // The right page of the spread is a real page, or (after the last page) a blank one that becomes a real page
    // when the first character is typed into it.
    bool rightIsReal() const { return leftIndex() + 1 < mNb.pageCount(); }
    // Reloads the text boxes from the notebook (after open, page change, book change ...).
    void sync() {
        mBox[0].setValue(mNb.pageTextAt(leftIndex()));
        mBox[1].setValue(rightIsReal() ? mNb.pageTextAt(leftIndex() + 1) : std::string());
        mName.setValue(mNb.nameField());
    }
    void reset() {
        mFocus = Focus::None;
        mPressed = kNone;
        sync();
        placeTools();
    }
    Focus focus() const { return mFocus; }
    // The text cursor blinks: the mod flips it twice a second while a field is being edited; every edit, touch
    // or key shows it again.
    void toggleCaret() { mCaret = !mCaret; }
    bool caretVisible() const { return mCaret; }
    int side() const { return mSide; }
    int pressed() const { return mPressed; }
    const TextBox& pageBox(int side) const { return mBox[side]; }
    const TextBox& nameBox() const { return mName; }

    bool enabled(int w) const {
        if (w < 0 || w >= kWidgetCount) return false;
        const bool editing = mFocus == Focus::Page;
        const size_t idx = leftIndex() + static_cast<size_t>(mSide);
        const bool lastPage = idx + 1 == mNb.pageCount();
        if (w >= kBook0 && w <= kBook4) return static_cast<size_t>(w - kBook0) < mNb.visibleBooks().size();
        switch (w) {
            case kScrollUp: return mNb.canScrollBack();
            case kScrollDown: return mNb.canScrollForward();
            case kPencilL: return !(editing && mSide == 0);
            case kPencilR: return !(editing && mSide == 1);
            case kNewLine: return editing;
            case kAdd: case kDel: return editing && lastPage;
            case kPrev: return leftIndex() > 0;
            case kNext: return leftIndex() + 2 < mNb.pageCount();
            default: return true;
        }
    }
    int hit(float x, float y) const {
        for (int w = kWidgetCount - 1; w >= 0; --w)
            if (enabled(w) && mRect[w].contains(x, y)) return w;
        return kNone;
    }

    // ---- drawing ------------------------------------------------------------------------------------------
    std::vector<UiOp> draw() const {
        std::vector<UiOp> ops;
        const float s = static_cast<float>(mScale);
        auto B = [&](float ux, float uy, float w, float h) { return UiRect{(mBookX + ux) * s, (mBookY + uy) * s, w * s, h * s}; };
        ops.push_back(mkFill(0, 0, mW, mH, 0xA0000000));  // the game, dimmed

        // the book: back (the paper), spine, page edges, page creases (vanilla layers 0..3)
        ops.push_back(mkImage("textures/ui/book_back", mBookRect, true));
        ops.push_back(mkImage("textures/ui/book_spine", B(156, 1, 8, 205), true));
        ops.push_back(mkImage("textures/ui/book_pageedge_left", B(7, 7, 153, 191), true));
        ops.push_back(mkImage("textures/ui/book_pageedge_right", B(160, 7, 153, 191), true));
        ops.push_back(mkImage("textures/ui/book_pagecrease_left", B(40, 5, 120, 193), true));
        ops.push_back(mkImage("textures/ui/book_pagecrease_right", B(160, 5, 120, 193), true));

        // pages
        const size_t count = std::max(mNb.pageCount(), leftIndex() + 2);  // the blank right page counts as a page
        for (int side = 0; side < 2; ++side) {
            const size_t idx = leftIndex() + static_cast<size_t>(side);
            const int box = kTextL + side;
            const bool editing = mFocus == Focus::Page && mSide == side;
            if (editing) ops.push_back(mkImage("textures/ui/book_texteditbox_hover", mRect[box], true));
            const TextBox& tb = mBox[side];
            const float tx = mRect[box].x + kTextPad * s, ty = mRect[box].y + kTextPad * s;  // text sits inside the frame
            for (size_t i = 0; i < tb.lines().size() && i < 14; ++i)
                ops.push_back(mkText(tx, ty + static_cast<float>(i) * BitmapFont::kLineHeight * s, tb.lineText(i), kTextColor));
            if (editing && mCaret) {
                const size_t line = std::min<size_t>(tb.cursorLine(), 13);
                ops.push_back(mkFill(tx + tb.cursorX(), ty + static_cast<float>(line) * BitmapFont::kLineHeight * s,
                                     std::max(1.0f, s), BitmapFont::kLineHeight * s, kTextColor));
            }
            const std::string label = lang::format(lang::get("en_us", "book.pageIndicator"),
                                                   {std::to_string(idx + 1), std::to_string(count)});
            const float cx = (mBookX + (side == 0 ? kCenterL : kCenterR)) * s;
            ops.push_back(mkText(cx - textPx(label) / 2.0f, (mBookY + 13) * s, label, kPageNumberColor));
        }

        // page buttons
        if (enabled(kPrev)) ops.push_back(mkImage(stateTex("textures/ui/book_pageleft", kPrev), mRect[kPrev], false));
        if (enabled(kNext)) ops.push_back(mkImage(stateTex("textures/ui/book_pageright", kNext), mRect[kNext], false));
        ops.push_back(mkImage(closeTex(), mRect[kClose], false));
        for (int w : {kPencilL, kPencilR})
            if (enabled(w)) ops.push_back(mkImage(stateTex("textures/ui/book_edit", w), mRect[w], false));
        if (enabled(kNewLine)) ops.push_back(mkImage(stateTex("textures/ui/book_newline", kNewLine), mRect[kNewLine], false));
        if (enabled(kAdd)) ops.push_back(mkImage(stateTex("textures/ui/book_addtextpage", kAdd), mRect[kAdd], false));
        if (enabled(kDel)) ops.push_back(mkImage("textures/ui/book_trash_default", mRect[kDel], false));

        // left column: name field, book actions, book list
        const UiRect& nr = mRect[kName];
        ops.push_back(mkImage(mFocus == Focus::Name ? "textures/ui/edit_box_indent_hover" : "textures/ui/edit_box_indent", nr, true));
        ops.push_back(mkText(nr.x + 4 * s, nr.y + 6 * s, mName.lineText(0), 0xFFFFFFFF));
        if (mFocus == Focus::Name && mCaret)
            ops.push_back(mkFill(nr.x + 4 * s + mName.cursorX(), nr.y + 5 * s, std::max(1.0f, s), 10 * s, 0xFFFFFFFF));
        buttonWithIcon(ops, kNewBook, "textures/ui/book_addtextpage_default");
        buttonWithIcon(ops, kRename, "textures/ui/book_edit_default");
        buttonWithIcon(ops, kDelete, "textures/ui/book_trash_default");
        // the scroll arrows are the Java mod's own sprites (green up, red down), drawn without a frame
        if (enabled(kScrollUp)) ops.push_back(mkImage(stateTex("textures/ui/nb_arrow_up", kScrollUp), mRect[kScrollUp], false));
        if (enabled(kScrollDown)) ops.push_back(mkImage(stateTex("textures/ui/nb_arrow_down", kScrollDown), mRect[kScrollDown], false));
        const auto names = mNb.visibleBooks();
        const std::string current = Library::displayName(mNb.book().location);
        for (size_t i = 0; i < names.size(); ++i) {
            const int w = kBook0 + static_cast<int>(i);
            ops.push_back(mkImage(buttonTex(w, names[i] == current), mRect[w], true));
            const std::string label = fit(names[i], mRect[w].w - 8 * s);
            ops.push_back(mkText(centeredX(mRect[w], label), mRect[w].y + 6 * s, label, kTextColor));
        }
        return ops;
    }

    // ---- input --------------------------------------------------------------------------------------------
    Outcome touch(TouchKind kind, float x, float y) {
        Outcome o;
        mCaret = true;
        switch (kind) {
            case TouchKind::Down: {
                const int w = hit(x, y);
                mPressed = kNone;
                o.redraw = true;
                if (w == kTextL || w == kTextR) {
                    focusPage(w == kTextR ? 1 : 0, o);
                    const float sc = static_cast<float>(mScale), lh = BitmapFont::kLineHeight * sc;
                    TextBox& tb = mBox[mSide];
                    const size_t line = static_cast<size_t>(std::max(0.0f, std::floor((y - mRect[w].y - kTextPad * sc) / lh)));
                    tb.setCursor(tb.indexAt(std::min(line, tb.lines().size() - 1), x - mRect[w].x - kTextPad * sc));
                } else if (w == kName) {
                    focusName(o);
                    mName.setCursor(mName.indexAt(0, x - (mRect[kName].x + 4.0f * static_cast<float>(mScale))));
                } else if (w != kNone) {
                    mPressed = w;
                } else {
                    blur(o);
                }
                break;
            }
            case TouchKind::Move:
                if (mPressed != kNone && hit(x, y) != mPressed) {
                    mPressed = kNone;
                    o.redraw = true;
                }
                break;
            case TouchKind::Up: {
                const int w = mPressed;
                mPressed = kNone;
                o.redraw = true;
                if (w != kNone && hit(x, y) == w) activate(w, o);
                break;
            }
            case TouchKind::Cancel:
                mPressed = kNone;
                o.redraw = true;
                break;
        }
        return o;
    }

    // Text committed by the keyboard (soft or hardware).
    Outcome text(std::string_view utf8) {
        Outcome o;
        mCaret = true;
        if (mFocus == Focus::Page) {
            insertIntoPage(utf8);
            o.redraw = true;
        } else if (mFocus == Focus::Name) {
            std::string flat;
            for (char c : utf8) flat.push_back(c == '\n' || c == '\r' ? ' ' : c);
            if (mName.insert(flat)) mNb.setNameField(mName.value());
            o.redraw = true;
        }
        return o;
    }

    Outcome key(Key k) {
        Outcome o;
        mCaret = true;
        if (k == Key::Back) {
            if (mFocus != Focus::None) blur(o);
            else o.close = true;
            o.redraw = true;
            return o;
        }
        TextBox* box = mFocus == Focus::Page ? &mBox[mSide] : mFocus == Focus::Name ? &mName : nullptr;
        if (!box) return o;
        switch (k) {
            case Key::Backspace: box->backspace(); break;
            case Key::Delete: box->erase(); break;
            case Key::Enter:
                if (mFocus == Focus::Page) insertIntoPage("\n");
                else blur(o);
                break;
            case Key::Left: box->left(); break;
            case Key::Right: box->right(); break;
            case Key::Up: if (mFocus == Focus::Page) box->up(); break;
            case Key::Down: if (mFocus == Focus::Page) box->down(); break;
            case Key::Home: box->home(); break;
            case Key::End: box->end(); break;
            case Key::Back: break;
        }
        storeFocused();
        o.redraw = true;
        return o;
    }

    // Android key code -> editing key (nullopt for keys the notebook ignores).
    static std::optional<Key> keyFromAndroid(int code) {
        switch (code) {
            case 4: return Key::Back;
            case 67: return Key::Backspace;
            case 112: return Key::Delete;
            case 66: case 160: return Key::Enter;
            case 21: return Key::Left;
            case 22: return Key::Right;
            case 19: return Key::Up;
            case 20: return Key::Down;
            case 122: return Key::Home;
            case 123: return Key::End;
            default: return std::nullopt;
        }
    }

private:
    static constexpr float kCenterL = 85, kCenterR = 235;  // page centres (the content is shifted 5 towards the spine)

    float measure(std::u32string_view v) const {
        float w = 0;
        for (char32_t c : v) w += static_cast<float>(mFont.advance(c) * mScale);
        return w;
    }
    float textPx(const std::string& s) const { return measure(utf::decode(s)); }
    float centeredX(const UiRect& r, const std::string& s) const { return r.x + (r.w - textPx(s)) / 2.0f; }

    // Shortens a label with "..." until it fits.
    std::string fit(const std::string& s, float maxPx) const {
        if (textPx(s) <= maxPx) return s;
        std::u32string cps = utf::decode(s);
        while (!cps.empty() && textPx(utf::encode(cps) + "...") > maxPx) cps.pop_back();
        return utf::encode(cps) + "...";
    }

    // The tools of the page being edited sit in a row at the bottom of that page: New line, add page, delete page.
    void placeTools() {
        const float s = static_cast<float>(mScale);
        const float cx = mSide == 0 ? kCenterL : kCenterR;
        const float x0 = cx - 27;  // 16 + 3 + 16 + 3 + 16 = 54 wide
        auto B = [&](float ux, float uy, float w, float h) { return UiRect{(mBookX + ux) * s, (mBookY + uy) * s, w * s, h * s}; };
        mRect[kNewLine] = B(x0, 173, 16, 16);
        mRect[kAdd] = B(x0 + 19, 173, 16, 16);
        mRect[kDel] = B(x0 + 38, 173, 16, 16);
    }

    static UiOp mkFill(float x, float y, float w, float h, uint32_t argb) {
        UiOp o;
        o.kind = UiOp::Kind::Fill;
        o.x = x; o.y = y; o.w = w; o.h = h; o.color = argb;
        return o;
    }
    static UiOp mkImage(const std::string& tex, const UiRect& r, bool sliced) {
        UiOp o;
        o.kind = UiOp::Kind::Image;
        o.x = r.x; o.y = r.y; o.w = r.w; o.h = r.h; o.tex = tex; o.sliced = sliced;
        return o;
    }
    static UiOp mkText(float x, float y, const std::string& s, uint32_t argb) {
        UiOp o;
        o.kind = UiOp::Kind::Text;
        o.x = x; o.y = y; o.text = s; o.color = argb;
        return o;
    }

    std::string stateTex(const std::string& base, int widget) const {
        return base + (mPressed == widget ? "_pressed" : "_default");
    }
    std::string closeTex() const {
        return mPressed == kClose ? "textures/ui/close_button_pressed" : "textures/ui/close_button_default";
    }
    std::string buttonTex(int widget, bool selected) const {
        if (mPressed == widget) return "textures/ui/button_borderless_lightpressed";
        if (selected) return "textures/ui/button_borderless_lighthover";
        return "textures/ui/button_borderless_light";
    }
    void buttonWithIcon(std::vector<UiOp>& ops, int widget, const std::string& icon) const {
        ops.push_back(mkImage(buttonTex(widget, false), mRect[widget], true));
        const float s = static_cast<float>(mScale);
        const UiRect& r = mRect[widget];
        const float iw = 16 * s;
        ops.push_back(mkImage(icon, UiRect{r.x + (r.w - iw) / 2, r.y + (r.h - iw) / 2, iw, iw}, false));
    }
    void focusPage(int side, Outcome& o) {
        mSide = side;
        mFocus = Focus::Page;
        o.keyboard = 1;
        o.multiline = true;
        placeTools();
    }
    void focusName(Outcome& o) {
        mFocus = Focus::Name;
        o.keyboard = 1;
        o.multiline = false;
    }
    void blur(Outcome& o) {
        if (mFocus != Focus::None) o.keyboard = -1;
        mFocus = Focus::None;
        o.redraw = true;
    }

    // Writes the edited text box back into the model.
    void storeFocused() {
        if (mFocus == Focus::Page) mNb.setPageTextAt(leftIndex() + static_cast<size_t>(mSide), mBox[mSide].value());
        else if (mFocus == Focus::Name) mNb.setNameField(mName.value());
    }
    void insertIntoPage(std::string_view utf8) {
        if (mSide == 1 && !rightIsReal()) {  // the blank page after the last one: make it a real page first
            const size_t keep = mNb.pageIndex();
            mNb.goTo(mNb.pageCount() - 1);
            mNb.addPage();
            mNb.goTo(keep);
            if (!rightIsReal()) return;  // the notebook refused another page
        }
        if (mBox[mSide].insert(utf8)) storeFocused();
    }

    void activate(int w, Outcome& o) {
        o.sound = (w == kPrev || w == kNext || w == kAdd || w == kDel) ? kSoundFlip
                  : (w == kPencilL || w == kPencilR) ? 0 : kSoundClick;
        switch (w) {
            case kNewBook: mNb.newBook(); sync(); break;
            case kRename: mNb.renameBook(); sync(); break;
            case kDelete: mNb.deleteBook(); sync(); break;
            case kScrollUp: mNb.scrollBack(); break;
            case kScrollDown: mNb.scrollForward(); break;
            case kPrev: mNb.goTo(leftIndex() >= 2 ? leftIndex() - 2 : 0); blur(o); sync(); break;
            case kNext: mNb.goTo(leftIndex() + 2); blur(o); sync(); break;
            case kPencilL: case kPencilR:
                focusPage(w == kPencilR ? 1 : 0, o);
                mBox[mSide].setCursor(mBox[mSide].length());
                break;
            case kNewLine: insertIntoPage("\n"); break;
            case kAdd: {
                mNb.goTo(mNb.pageCount() - 1);
                mNb.addPage();
                sync();
                const int side = static_cast<int>(mNb.pageIndex() & 1);
                focusPage(side, o);
                mBox[mSide].setCursor(mBox[mSide].length());
                break;
            }
            case kDel: {
                mNb.deletePage();
                sync();
                placeTools();
                break;
            }
            case kClose:
                blur(o);
                o.close = true;
                break;
            default:
                if (w >= kBook0 && w <= kBook4) {
                    const auto names = mNb.visibleBooks();
                    const size_t i = static_cast<size_t>(w - kBook0);
                    if (i < names.size()) { mNb.gotoBook(names[i]); blur(o); sync(); }
                }
                break;
        }
    }

    Notebook& mNb;
    const BitmapFont& mFont;
    int mScale = 3;  // declared before the text boxes: their measure function reads it
    TextBox mBox[2];
    TextBox mName;
    UiRect mRect[kWidgetCount];
    UiRect mBookRect;
    float mW = 0, mH = 0, mBookX = 120, mBookY = 0;
    Focus mFocus = Focus::None;
    bool mCaret = true;
    int mSide = 0;
    int mPressed = kNone;
};

}  // namespace nb
