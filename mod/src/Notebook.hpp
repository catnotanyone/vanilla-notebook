// The notebook model: port of the logic in the Java NotebookScreen (pages, books, rename/new/delete).
// No drawing and no Android in here, so it runs in the host tests.
//
// Deliberate differences from the Java mod (all bug fixes, see HANDOFF.md):
//  - "Delete page" removes the last page (Java's loop skipped every other page and kept stale text).
//  - Deleting the book you are standing in returns to the default book (Java kept writing the deleted book back).
//  - Delete acts on the book named in the name field (Java deleted whichever book was open).
//  - Rename writes the new file before removing the old one.
//  - The book list is sorted, and scrolling it cannot run past the last book.
//  - Text is written on flush() (page change, book change, close, timer) rather than on every frame.
#pragma once
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "Library.hpp"
#include "Utf.hpp"

namespace nb {

class Notebook {
public:
    static constexpr size_t kBookButtons = 5;   // book buttons shown at once (Java: switchableBooks)
    static constexpr size_t kPageLimit = 1024;  // characters per page (Java: setCharacterLimit)
    static constexpr size_t kNameLimit = 32;    // book name field length (Java: EditBox default)

    enum class Result { Ok, EmptyName, InvalidName, Exists, NotFound, IoError };

    struct PageButtons {
        bool prev, next, add, del;
    };

    explicit Notebook(Library& lib) : mLib(lib) {}

    // Java: NotebookScreen.init(). Opens default.json, first page, name field "default".
    void open() {
        mLib.ensure();
        mBook = mLib.read(Library::kDefault);
        mPage = 0;
        mOffset = 0;
        mField = "default";
        mDirty = false;
        ++mRevision;
    }
    bool close() { return flush(); }

    // ---- page text
    const Book& book() const { return mBook; }
    size_t pageIndex() const { return mPage; }
    size_t pageCount() const { return mBook.pages.size(); }
    const std::string& pageText() const { return mBook.pages[mPage]; }

    void setPageText(std::string text) {
        text = truncate(std::move(text), kPageLimit);
        if (text == mBook.pages[mPage]) return;
        mBook.pages[mPage] = std::move(text);
        mDirty = true;
    }
    bool dirty() const { return mDirty; }
    bool flush() {
        if (!mDirty) return true;
        if (!mLib.write(mBook)) return false;
        mDirty = false;
        return true;
    }
    // Bumps whenever the model replaced the page text (page/book change); the UI reloads its text box on a change.
    unsigned revision() const { return mRevision; }

    // ---- two-page spread access (the book screen shows pages 2k and 2k+1)
    const std::string& pageTextAt(size_t i) const { return mBook.pages[std::min(i, mBook.pages.size() - 1)]; }
    void setPageTextAt(size_t i, std::string text) {
        if (i >= mBook.pages.size()) return;
        text = truncate(std::move(text), kPageLimit);
        if (text == mBook.pages[i]) return;
        mBook.pages[i] = std::move(text);
        mDirty = true;
    }
    // Turns to page `i` (clamped), saving the book first.
    void goTo(size_t i) {
        flush();
        mPage = std::min(i, mBook.pages.size() - 1);
        ++mRevision;
    }

    // ---- pages
    std::pair<size_t, size_t> pageIndicator() const { return {mPage + 1, std::max<size_t>(mBook.pages.size(), 1)}; }

    PageButtons pageButtons() const {
        const bool last = mPage + 1 == mBook.pages.size();
        return {mPage > 0, !last, last, last};
    }

    void goNext() {
        flush();
        if (mPage + 1 < mBook.pages.size()) ++mPage;
        ++mRevision;
    }
    void goPrev() {
        flush();
        if (mPage > 0) --mPage;
        ++mRevision;
    }
    // Java: newPage() appends a page holding a single space, then turns to it.
    void addPage() {
        mBook.pages.push_back(" ");
        mDirty = true;
        flush();
        goNext();
    }
    // Removes the last page. The only page left is blanked instead of removed.
    void deletePage() {
        if (mBook.pages.size() > 1) mBook.pages.pop_back();
        else mBook.pages[0].clear();
        mPage = std::min(mPage, mBook.pages.size() - 1);
        mDirty = true;
        flush();
        ++mRevision;
    }

    // ---- name field
    const std::string& nameField() const { return mField; }
    void setNameField(const std::string& s) {
        std::u32string cps = utf::decode(s);
        if (cps.size() > kNameLimit) cps.resize(kNameLimit);
        mField = utf::encode(cps);
    }

    // ---- book list
    std::vector<std::string> bookNames() const {
        std::vector<std::string> out;
        for (const auto& f : mLib.list()) out.push_back(Library::displayName(f));
        return out;
    }
    // The names on the (up to) five book buttons, starting at the scroll offset.
    std::vector<std::string> visibleBooks() const {
        const auto all = bookNames();
        std::vector<std::string> out;
        for (size_t i = mOffset; i < all.size() && out.size() < kBookButtons; ++i) out.push_back(all[i]);
        return out;
    }
    size_t bookOffset() const { return mOffset; }
    bool canScrollBack() const { return mOffset > 0; }
    bool canScrollForward() const { return mOffset + 1 < bookNames().size(); }
    void scrollBack() {
        if (mOffset > 0) --mOffset;
    }
    void scrollForward() {
        if (canScrollForward()) ++mOffset;
    }

    // ---- book actions (the buttons next to the name field)
    Result gotoBook(const std::string& displayName) {
        const std::string loc = displayName + Library::kExt;
        if (!mLib.exists(loc)) return Result::NotFound;
        flush();
        mBook = mLib.read(loc);
        mPage = 0;
        mField = displayName;
        mDirty = false;
        ++mRevision;
        return Result::Ok;
    }

    // New book named by the field: refused when empty/invalid or when that book already exists.
    Result newBook() {
        std::string loc;
        if (Result r = locationFromField(loc); r != Result::Ok) return r;
        if (mLib.exists(loc)) return Result::Exists;
        flush();
        mBook = Book{{""}, loc};
        if (!mLib.write(mBook)) return Result::IoError;
        mPage = 0;
        mDirty = false;
        ++mRevision;
        return Result::Ok;
    }

    // Deletes the book named in the field. default.json cannot disappear: it comes back blank.
    Result deleteBook() {
        std::string loc;
        if (Result r = locationFromField(loc); r != Result::Ok) return r;
        if (!mLib.exists(loc)) return Result::NotFound;
        const bool isCurrent = loc == mBook.location;
        if (isCurrent) mDirty = false;
        else flush();
        if (!mLib.remove(loc)) return Result::IoError;
        if (loc == Library::kDefault) mLib.write(Book{{""}, Library::kDefault});
        if (isCurrent) {
            mBook = mLib.read(Library::kDefault);
            mPage = 0;
            mField = "default";
            ++mRevision;
        }
        clampOffset();
        return Result::Ok;
    }

    // Renames the open book to the name in the field (refused when that name is taken).
    Result renameBook() {
        std::string loc;
        if (Result r = locationFromField(loc); r != Result::Ok) return r;
        if (mLib.exists(loc)) return Result::Exists;
        flush();
        Book moved = mBook;
        moved.location = loc;
        if (!mLib.write(moved)) return Result::IoError;
        mLib.remove(mBook.location);
        mBook = std::move(moved);
        return Result::Ok;
    }

private:
    Result locationFromField(std::string& loc) const {
        if (mField.empty()) return Result::EmptyName;
        auto name = Library::fileNameFromField(mField);
        if (!name) return Result::InvalidName;
        loc = *name;
        return Result::Ok;
    }
    void clampOffset() {
        const size_t n = bookNames().size();
        if (mOffset >= n) mOffset = n ? n - 1 : 0;
    }
    static std::string truncate(std::string s, size_t units) {
        std::u32string cps = utf::decode(s);
        if (utf::utf16Length(cps) <= units) return s;
        size_t n = 0;
        size_t keep = 0;
        for (char32_t cp : cps) {
            const size_t w = cp >= 0x10000 ? 2 : 1;
            if (n + w > units) break;
            n += w;
            ++keep;
        }
        cps.resize(keep);
        return utf::encode(cps);
    }

    Library& mLib;
    Book mBook{{""}, Library::kDefault};
    size_t mPage = 0;
    size_t mOffset = 0;
    std::string mField = "default";
    bool mDirty = false;
    unsigned mRevision = 0;
};

}  // namespace nb
