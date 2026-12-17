// Host tests for the pure logic: no Android, no game. Build and run (see README):
//   g++ -std=c++20 -O2 -Wall -Wextra -Imod/src mod/tests/host_test.cpp -o /tmp/host_test && /tmp/host_test
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>

#include "BitmapFont.hpp"
#include "BookUi.hpp"
#include "ButtonIcon.hpp"
#include "BrArchive.hpp"
#include "Fsb5.hpp"
#include "Json.hpp"
#include "Lang.hpp"
#include "Library.hpp"
#include "Notebook.hpp"
#include "Resources.hpp"
#include "TestData.hpp"
#include "TextBox.hpp"

static int g_fail = 0, g_checks = 0;
#define CHECK(...)                                                                  \
    do {                                                                            \
        ++g_checks;                                                                 \
        if (!(__VA_ARGS__)) {                                                       \
            ++g_fail;                                                               \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__);      \
        }                                                                           \
    } while (0)
#define CHECK_EQ(a, b)                                                                              \
    do {                                                                                            \
        ++g_checks;                                                                                 \
        const auto va = (a);                                                                        \
        const auto vb = (b);                                                                        \
        if (!(va == vb)) {                                                                          \
            ++g_fail;                                                                               \
            std::cout << "FAIL " << __FILE__ << ":" << __LINE__ << "  " << #a << " == " << #b       \
                      << "\n   got: " << va << "\n  want: " << vb << "\n";                          \
        }                                                                                           \
    } while (0)

using namespace nb;
namespace fs = std::filesystem;

static fs::path tempDir(const char* tag) {
    const auto t = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path p = fs::temp_directory_path() / (std::string("nbtest_") + tag + "_" + std::to_string(t));
    fs::create_directories(p);
    return p;
}
static void writeText(const fs::path& p, const std::string& s) {
    std::ofstream f(p, std::ios::binary);
    f << s;
}
static std::string readText(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

// ------------------------------------------------------------------ Utf
static void testUtf() {
    CHECK_EQ(utf::encode(utf::decode("h\xC3\xA9llo \xE2\x82\xAC \xF0\x9F\x98\x80")), std::string("h\xC3\xA9llo \xE2\x82\xAC \xF0\x9F\x98\x80"));
    CHECK_EQ(utf::decode("\xFF").size(), size_t(1));  // bad byte -> U+FFFD, no crash
    CHECK(utf::decode("\xFF")[0] == 0xFFFD);
    CHECK_EQ(utf::utf16Length(utf::decode("a\xF0\x9F\x98\x80")), size_t(3));  // emoji = 2 UTF-16 units
}

// ------------------------------------------------------------------ Json
static void testJson() {
    auto v = json::parse(R"({"content":["a\u003db","line\nbreak",null],"location":"x.json","n":-1.5e2,"t":true})");
    CHECK(v.has_value());
    const auto* c = v->find("content");
    CHECK(c && c->arr.size() == 3);
    CHECK_EQ(c->arr[0].str, std::string("a=b"));  // Gson escapes '=' as \u003d
    CHECK_EQ(c->arr[1].str, std::string("line\nbreak"));
    CHECK(c->arr[2].type == json::Value::Type::Null);
    CHECK(v->find("n")->num == -150.0);
    CHECK(v->find("t")->b);
    auto sp = json::parse(R"(["\ud83d\ude00"])");  // surrogate pair -> one 4-byte code point
    CHECK(sp && sp->arr[0].str == "\xF0\x9F\x98\x80");
    CHECK(!json::parse("{"));
    CHECK(!json::parse(R"({"a":1,})"));
    CHECK(!json::parse(R"({"a":1} x)"));
    CHECK(!json::parse(""));
    CHECK(!json::parse(std::string(200, '[')));  // depth limit, no stack overflow
    CHECK_EQ(json::quote("a\"b\\c\n\t\x01"), std::string("\"a\\\"b\\\\c\\n\\t\\u0001\""));
}

// ------------------------------------------------------------------ Book
static void testBook() {
    Book b{{"one", "two\nlines", "\"quoted\""}, "x.json"};
    auto back = bookFromJson(toJson(b), "x.json");
    CHECK(back && back->pages == b.pages && back->location == "x.json");
    // exactly what the Java mod (Gson) writes, with its HTML-safe escapes and a null page
    auto java = bookFromJson(R"({"content":["a \u003d b",null,"3"],"location":"default.json"})", "default.json");
    CHECK(java && java->pages.size() == 3 && java->pages[0] == "a = b" && java->pages[1].empty());
    auto empty = bookFromJson(R"({"content":[],"location":"x.json"})", "x.json");
    CHECK(empty && empty->pages.size() == 1);  // a book always keeps one page
    CHECK(!bookFromJson("not json", "x.json"));
    CHECK(!bookFromJson(R"({"content":5})", "x.json"));
    CHECK(bookFromJson("{}", "x.json")->pages.size() == 1);
}

// ------------------------------------------------------------------ Library
static void testLibrary() {
    const fs::path d = tempDir("lib");
    Library lib(d / "Notebook");
    CHECK(lib.ensure());
    CHECK(lib.exists("default.json"));
    CHECK_EQ(lib.read("default.json").pages.size(), size_t(1));

    CHECK(lib.write(Book{{"hello", "world"}, "b.json"}));
    CHECK(lib.write(Book{{"x"}, "a.json"}));
    CHECK(!fs::exists(d / "Notebook" / "b.json.tmp"));  // temp file renamed away
    const auto names = lib.list();
    CHECK(names == (std::vector<std::string>{"a.json", "b.json", "default.json"}));  // sorted
    CHECK_EQ(lib.read("b.json").pages[1], std::string("world"));

    writeText(d / "Notebook" / "notes.txt", "ignored");  // only *.json counts
    CHECK_EQ(lib.list().size(), size_t(3));

    // damaged file: original kept as .bak, blank book returned
    writeText(d / "Notebook" / "bad.json", "{ this is not json");
    Book bad = lib.read("bad.json");
    CHECK(bad.pages.size() == 1 && bad.pages[0].empty());
    CHECK_EQ(readText(d / "Notebook" / "bad.json.bak"), std::string("{ this is not json"));
    CHECK(lib.read("bad.json").pages[0].empty());

    CHECK(lib.remove("a.json"));
    CHECK(!lib.exists("a.json"));
    CHECK(!lib.remove("a.json"));

    // names: spaces -> dashes, nothing that can escape the folder
    CHECK_EQ(*Library::fileNameFromField("My Book"), std::string("My-Book.json"));
    CHECK_EQ(*Library::fileNameFromField("ünï"), std::string("ünï.json"));
    CHECK(!Library::fileNameFromField(""));
    CHECK(!Library::fileNameFromField(".."));
    CHECK(!Library::fileNameFromField("../evil"));
    CHECK(!Library::fileNameFromField("a/b"));
    CHECK(!Library::fileNameFromField("a\\b"));
    CHECK(!Library::fileNameFromField("a:b"));
    CHECK(!Library::fileNameFromField(std::string(65, 'x')));
    CHECK_EQ(Library::displayName("default.json"), std::string("default"));
    CHECK_EQ(Library::displayName("weird"), std::string("weird"));
    fs::remove_all(d);
}

// ------------------------------------------------------------------ Notebook
static void testNotebook() {
    const fs::path d = tempDir("nb");
    Library lib(d / "Notebook");
    Notebook n(lib);
    n.open();
    CHECK_EQ(n.pageCount(), size_t(1));
    CHECK_EQ(n.nameField(), std::string("default"));
    auto pb = n.pageButtons();
    CHECK(!pb.prev && !pb.next && pb.add && pb.del);  // single page: add/delete shown, no arrows
    CHECK(n.pageIndicator() == std::pair<size_t, size_t>(1, 1));

    // typing is written on flush
    n.setPageText("first");
    CHECK(n.dirty());
    CHECK(n.flush());
    CHECK_EQ(lib.read("default.json").pages[0], std::string("first"));

    // add pages: a new page holds one space (Java), the view moves to it
    n.addPage();
    CHECK_EQ(n.pageCount(), size_t(2));
    CHECK_EQ(n.pageIndex(), size_t(1));
    CHECK_EQ(n.pageText(), std::string(" "));
    n.setPageText("second");
    n.addPage();
    n.setPageText("third");
    CHECK_EQ(n.pageCount(), size_t(3));
    CHECK_EQ(n.pageIndex(), size_t(2));
    pb = n.pageButtons();
    CHECK(pb.prev && !pb.next && pb.add && pb.del);
    n.goPrev();
    CHECK_EQ(n.pageText(), std::string("second"));
    pb = n.pageButtons();
    CHECK(pb.prev && pb.next && !pb.add && !pb.del);  // add/delete only on the last page
    n.goPrev();
    n.goPrev();  // already first: stays
    CHECK_EQ(n.pageIndex(), size_t(0));
    CHECK_EQ(n.pageText(), std::string("first"));
    n.goNext();
    n.goNext();
    n.goNext();  // already last: stays
    CHECK_EQ(n.pageIndex(), size_t(2));
    CHECK(n.pageIndicator() == std::pair<size_t, size_t>(3, 3));

    // delete page removes the LAST page and keeps every other one intact (the Java loop dropped every other page)
    n.deletePage();
    CHECK_EQ(n.pageCount(), size_t(2));
    CHECK_EQ(n.pageIndex(), size_t(1));
    CHECK_EQ(n.pageText(), std::string("second"));
    CHECK(lib.read("default.json").pages == (std::vector<std::string>{"first", "second"}));
    n.deletePage();
    n.deletePage();  // last remaining page is blanked, not removed
    CHECK_EQ(n.pageCount(), size_t(1));
    CHECK(n.pageText().empty());

    // page limit
    n.setPageText(std::string(2000, 'x'));
    CHECK_EQ(utf::utf16Length(utf::decode(n.pageText())), size_t(1024));

    // revision bumps when the model replaces the text
    const unsigned rev = n.revision();
    n.addPage();
    CHECK(n.revision() != rev);

    // books: new / rename / delete / goto
    n.setNameField("My Book");
    CHECK(n.newBook() == Notebook::Result::Ok);
    CHECK_EQ(n.book().location, std::string("My-Book.json"));
    CHECK(lib.exists("My-Book.json"));
    CHECK(n.newBook() == Notebook::Result::Exists);
    n.setNameField("");
    CHECK(n.newBook() == Notebook::Result::EmptyName);
    n.setNameField("a/b");
    CHECK(n.newBook() == Notebook::Result::InvalidName);

    n.setPageText("kept text");
    n.setNameField("Renamed");
    CHECK(n.renameBook() == Notebook::Result::Ok);
    CHECK(!lib.exists("My-Book.json"));
    CHECK(lib.exists("Renamed.json"));
    CHECK_EQ(lib.read("Renamed.json").pages[0], std::string("kept text"));  // text survived (flushed first)
    n.setNameField("default");
    CHECK(n.renameBook() == Notebook::Result::Exists);  // taken

    CHECK(n.gotoBook("default") == Notebook::Result::Ok);
    CHECK_EQ(n.book().location, std::string("default.json"));
    CHECK_EQ(n.nameField(), std::string("default"));
    CHECK_EQ(n.pageIndex(), size_t(0));
    CHECK(n.gotoBook("nope") == Notebook::Result::NotFound);

    // delete the book you are in -> back to default, deleted file stays deleted
    CHECK(n.gotoBook("Renamed") == Notebook::Result::Ok);
    n.setNameField("Renamed");
    CHECK(n.deleteBook() == Notebook::Result::Ok);
    CHECK(!lib.exists("Renamed.json"));
    CHECK_EQ(n.book().location, std::string("default.json"));
    CHECK_EQ(n.nameField(), std::string("default"));
    n.setPageText("typing after delete");
    n.flush();
    CHECK(!lib.exists("Renamed.json"));  // Java wrote the deleted book back here
    CHECK(n.deleteBook() == Notebook::Result::Ok);  // field = "default": comes back blank
    CHECK(lib.exists("default.json"));
    CHECK(lib.read("default.json").pages.size() == 1 && lib.read("default.json").pages[0].empty());
    n.setNameField("ghost");
    CHECK(n.deleteBook() == Notebook::Result::NotFound);

    // deleting another book leaves the open one alone
    n.setNameField("other");
    CHECK(n.newBook() == Notebook::Result::Ok);
    n.setNameField("default");
    CHECK(n.gotoBook("default") == Notebook::Result::Ok);
    n.setNameField("other");
    CHECK(n.deleteBook() == Notebook::Result::Ok);
    CHECK_EQ(n.book().location, std::string("default.json"));

    // name field limit
    n.setNameField(std::string(50, 'q'));
    CHECK_EQ(n.nameField().size(), size_t(32));
    fs::remove_all(d);
}

static void testBookList() {
    const fs::path d = tempDir("list");
    Library lib(d / "Notebook");
    Notebook n(lib);
    n.open();
    for (char c = 'a'; c <= 'h'; ++c) {  // default + 8 books = 9
        n.setNameField(std::string(1, c));
        n.newBook();
    }
    CHECK_EQ(n.bookNames().size(), size_t(9));
    auto v = n.visibleBooks();
    CHECK_EQ(v.size(), size_t(5));  // five buttons, like Java
    CHECK_EQ(v[0], std::string("a"));  // sorted
    CHECK(!n.canScrollBack());
    for (int i = 0; i < 50; ++i) n.scrollForward();  // cannot run past the end
    CHECK_EQ(n.bookOffset(), size_t(8));
    CHECK_EQ(n.visibleBooks().size(), size_t(1));
    CHECK(!n.canScrollForward());
    for (int i = 0; i < 50; ++i) n.scrollBack();
    CHECK_EQ(n.bookOffset(), size_t(0));
    // deleting from the end pulls the offset back so the list is never empty
    for (int i = 0; i < 8; ++i) n.scrollForward();
    n.setNameField("default");
    n.gotoBook("default");
    n.setNameField("h");
    n.deleteBook();
    CHECK(!n.visibleBooks().empty());
    fs::remove_all(d);
}

// ------------------------------------------------------------------ TextBox (every glyph 1 px wide)
static TextBox::Measure unit() {
    return [](std::u32string_view s) { return static_cast<float>(s.size()); };
}

static void testTextBox() {
    {
        TextBox t(10, unit());
        t.setValue("hello world foo");
        // "hello " | "world foo" would be 9 wide: "world foo" fits in 10
        CHECK_EQ(t.lines().size(), size_t(2));
        CHECK_EQ(t.lines()[0].end, size_t(6));  // break after the space
        t.setValue("abcdefghijklmnopqrstuvwxyz");  // no spaces: broken mid-word
        CHECK_EQ(t.lines().size(), size_t(3));
        CHECK_EQ(t.lines()[0].end - t.lines()[0].begin, size_t(10));
        t.setValue("a\nb\n");
        CHECK_EQ(t.lines().size(), size_t(3));  // trailing newline -> extra empty line for the cursor
        t.setValue("");
        CHECK_EQ(t.lines().size(), size_t(1));
        t.setValue("line1\r\nline2");  // \r is dropped, the newline stays
        CHECK_EQ(t.value(), std::string("line1\nline2"));
    }
    {  // typing
        TextBox t(10, unit(), 20, 3);
        CHECK(t.insert("abc"));
        CHECK_EQ(t.value(), std::string("abc"));
        CHECK_EQ(t.cursor(), size_t(3));
        t.left();
        t.insert("X");
        CHECK_EQ(t.value(), std::string("abXc"));
        t.backspace();
        CHECK_EQ(t.value(), std::string("abc"));
        t.erase();
        CHECK_EQ(t.value(), std::string("ab"));
        t.setCursor(0);
        t.backspace();  // at start: nothing
        CHECK_EQ(t.value(), std::string("ab"));
        t.setCursor(2);
        t.erase();  // at end: nothing
        CHECK_EQ(t.value(), std::string("ab"));
    }
    {  // character limit counts UTF-16 units, over-long paste is cut short
        TextBox t(100, unit(), 5, 14);
        CHECK(t.insert("abcdefgh"));
        CHECK_EQ(t.value(), std::string("abcde"));
        CHECK(!t.insert("z"));  // full
        CHECK_EQ(t.value(), std::string("abcde"));
        t.setValue("a\xF0\x9F\x98\x80" "bcd");  // emoji counts 2: 1+2+3 = 6 > 5 -> last char dropped
        CHECK_EQ(utf::utf16Length(utf::decode(t.value())), size_t(5));
    }
    {  // line limit: refuses what would need another line
        TextBox t(5, unit(), 1024, 2);
        t.insert("aaaaa");
        t.insert("bbbbb");
        CHECK_EQ(t.lines().size(), size_t(2));
        CHECK(!t.insert("c"));  // would be a 3rd line
        CHECK_EQ(t.value(), std::string("aaaaabbbbb"));
        t.backspace();
        CHECK(t.insert("c"));
        CHECK(!t.insert("\n\n\n"));  // newlines count as lines too: 3 newlines would add 3
        TextBox u(5, unit(), 1024, 3);
        u.insert("ab\ncd\nef\ngh");  // 4 lines needed: cut to what fits
        CHECK_EQ(u.lines().size(), size_t(3));
    }
    {  // selection
        TextBox t(50, unit());
        t.setValue("hello world");
        t.selectAll();
        CHECK(t.hasSelection());
        CHECK_EQ(t.selectedText(), std::string("hello world"));
        t.insert("bye");
        CHECK_EQ(t.value(), std::string("bye"));
        CHECK(!t.hasSelection());
        t.setValue("hello world");
        t.setCursor(0);
        t.right(true);
        t.right(true);
        CHECK_EQ(t.selectedText(), std::string("he"));
        CHECK_EQ(t.cutSelection(), std::string("he"));
        CHECK_EQ(t.value(), std::string("llo world"));
        t.selectAll();
        t.backspace();
        CHECK_EQ(t.value(), std::string(""));
        t.setValue("abc");
        t.selectAll();
        t.left();  // collapses to the start of the selection
        CHECK_EQ(t.cursor(), size_t(0));
    }
    {  // vertical movement keeps the column
        TextBox t(50, unit());
        t.setValue("abcdef\nxy\nlonger line");
        t.setCursor(5);  // after 'e' on line 0
        t.down();
        CHECK_EQ(t.cursorLine(), size_t(1));
        CHECK_EQ(t.cursor(), size_t(9));  // clamped to the end of the short line ("abcdef\n" = 7, "xy" -> 9)
        t.down();
        CHECK_EQ(t.cursorLine(), size_t(2));
        CHECK_EQ(t.cursor() - t.lines()[2].begin, size_t(5));  // remembered column 5
        t.down();
        CHECK_EQ(t.cursor(), t.length());  // down on the last line -> end
        t.up();
        t.up();
        t.up();
        CHECK_EQ(t.cursor(), size_t(0));  // up on the first line -> start
        t.home();
        CHECK_EQ(t.cursor(), size_t(0));
        t.end();
        CHECK_EQ(t.cursor(), size_t(6));  // before the line break
    }
    {  // taps
        TextBox t(50, unit());
        t.setValue("hello\nworld");
        CHECK_EQ(t.indexAt(0, 0.2f), size_t(0));
        CHECK_EQ(t.indexAt(0, 2.6f), size_t(3));
        CHECK_EQ(t.indexAt(0, 99.f), size_t(5));  // right of the line: before the line break
        CHECK_EQ(t.indexAt(1, 99.f), size_t(11));
        CHECK_EQ(t.indexAt(9, 0.f), size_t(6));  // below the text: last line
    }
    {  // multibyte
        TextBox t(50, unit());
        t.insert("h\xC3\xA9llo");
        t.left();
        t.left();
        t.left();  // now just after the accented letter
        t.backspace();
        CHECK_EQ(t.value(), std::string("hllo"));
        CHECK_EQ(t.length(), size_t(4));
    }
}

// ------------------------------------------------------------------ Lang
static void testLang() {
    CHECK_EQ(lang::normalize("de-DE"), std::string("de_de"));
    CHECK_EQ(lang::get("de_DE", "key.notebook.open"), std::string("Buch \xC3\x96" "ffnen"));
    CHECK_EQ(lang::get("de_AT", "devwarning.info"), std::string("(Entwicklermodus)"));  // same language
    CHECK_EQ(lang::get("fr_FR", "key.notebook.open"), std::string("Open Book"));        // English fallback
    CHECK_EQ(lang::get("en_US", "gui.done"), std::string("Done"));
    CHECK_EQ(lang::get("en_US", "no.such.key"), std::string("no.such.key"));
    CHECK_EQ(lang::format("Page %s of %s", {"1", "3"}), std::string("Page 1 of 3"));
    CHECK_EQ(lang::format("%s only", {"x", "unused"}), std::string("x only"));
    const auto runs = lang::colorRuns("a\xC2\xA7" "5b\xC2\xA7" "rc", 0xFFFFFF);
    CHECK_EQ(runs.size(), size_t(3));
    CHECK(runs[0].text == "a" && runs[0].rgb == 0xFFFFFF);
    CHECK(runs[1].text == "b" && runs[1].rgb == 0xAA00AA);
    CHECK(runs[2].text == "c" && runs[2].rgb == 0xFFFFFF);  // §r resets
    const auto pride = lang::colorRuns(lang::get("en_US", "notebook.gay"), 0xFFFFFF);
    CHECK(pride.size() > 10);
    CHECK_EQ(lang::get("tt_RU", "devwarning.info").empty(), false);
}


// ------------------------------------------------------------------ Zip / Image / Resources
static void testResources() {
    const fs::path d = tempDir("zip");
    const fs::path apk = d / "base.apk";
    {
        std::ofstream f(apk, std::ios::binary);
        f.write(reinterpret_cast<const char*>(testdata::kZip), static_cast<std::streamsize>(testdata::kZip_size));
    }
    ZipArchive z;
    CHECK(z.open(apk.string()));
    CHECK_EQ(z.entryCount(), size_t(5));
    CHECK(z.has("assets/other/notes.txt"));
    CHECK(!z.has("nope"));
    auto txt = z.read("assets/other/notes.txt");  // deflated
    CHECK(txt && txt->size() == 500 && std::string(txt->begin(), txt->begin() + 10) == "hello zip\n");
    auto stored = z.read("assets/resource_packs/vanilla/textures/ui/book_back.json");  // stored
    CHECK(stored && std::string(stored->begin(), stored->end()).find("nineslice_size") != std::string::npos);
    auto empty = z.read("empty.txt");
    CHECK(empty && empty->empty());
    CHECK(!z.read("nope").has_value());
    CHECK_EQ(z.list("assets/resource_packs/").size(), size_t(3));
    CHECK_EQ(z.findSuffix("book_back.png").size(), size_t(1));

    // damaged archives are refused, not trusted
    CHECK(!ZipArchive().open((d / "missing.apk").string()));
    {
        std::ofstream f(d / "junk.apk", std::ios::binary);
        f << std::string(300, 'x');
    }
    CHECK(!ZipArchive().open((d / "junk.apk").string()));
    {  // flip a byte inside the deflated data: CRC/inflate check must reject it
        std::string bytes(reinterpret_cast<const char*>(testdata::kZip), testdata::kZip_size);
        bytes[60] = static_cast<char>(bytes[60] ^ 0x5A);
        std::ofstream f(d / "corrupt.apk", std::ios::binary);
        f << bytes;
        ZipArchive c;
        if (c.open((d / "corrupt.apk").string()))
            CHECK(!c.read("assets/resource_packs/vanilla/textures/ui/book_back.png").has_value());
    }

    // vanilla pack lookup inside the APK
    VanillaPack pack;
    CHECK(pack.open(apk.string()));
    CHECK_EQ(pack.prefix(), std::string("assets/resource_packs/vanilla/"));
    CHECK(pack.has("textures/ui/book_back.png"));
    auto tex = pack.texture("textures/ui/book_back");
    CHECK(tex && tex->image.w == 28 && tex->image.h == 28);
    CHECK(tex && tex->slice && tex->slice->b.left == 14 && tex->slice->b.bottom == 14);
    CHECK(!pack.texture("textures/ui/missing").has_value());

    // PNG decode straight from memory, same picture
    auto direct = decodePng(testdata::kBookBackPng, testdata::kBookBackPng_size);
    CHECK(direct && direct->rgba == tex->image.rgba);
    CHECK(!decodePng(testdata::kBookBackPng, 20).has_value());  // truncated

    // nine-slice json: number and [l,t,r,b] forms
    auto ns = parseNineSlice(R"({"nineslice_size":[0,40,40,40],"tiled":true,"base_size":[40,120]})");
    CHECK(ns && ns->b.left == 0 && ns->b.top == 40 && ns->b.right == 40 && ns->b.bottom == 40 && ns->tiled);
    CHECK(!parseNineSlice("{}"));
    CHECK(!parseNineSlice(R"({"nineslice_size":[1,2]})"));

    // crop / scale / 9-slice
    const Image& src = tex->image;
    Image c = crop(src, 2, 3, 5, 4);
    CHECK(c.w == 5 && c.h == 4);
    CHECK(std::memcmp(c.px(0, 0), src.px(2, 3), 4) == 0 && std::memcmp(c.px(4, 3), src.px(6, 6), 4) == 0);
    Image big = scaleInt(src, 3);
    CHECK(big.w == 84 && big.h == 84);
    CHECK(std::memcmp(big.px(4, 5), src.px(1, 1), 4) == 0);
    Image sliced = nineSlice(src, tex->slice->b, 2, 200, 120);
    CHECK(sliced.w == 200 && sliced.h == 120);
    CHECK(std::memcmp(sliced.px(0, 0), src.px(0, 0), 4) == 0);             // top-left corner pixel
    CHECK(std::memcmp(sliced.px(199, 119), src.px(27, 27), 4) == 0);       // bottom-right corner pixel
    CHECK(std::memcmp(sliced.px(199, 0), src.px(27, 0), 4) == 0);          // top-right corner pixel
    CHECK(std::memcmp(sliced.px(100, 60), src.px(14, 14), 4) == 0);        // 14+14 = 28: the middle stretches the border-line pixels
    CHECK(sliced.px(100, 60)[0] == 253 && sliced.px(100, 60)[3] == 255);   // the parchment colour, fully opaque
    Image tiny = nineSlice(src, tex->slice->b, 2, 10, 10);                 // smaller than the borders: no crash
    CHECK(tiny.w == 10 && tiny.h == 10);
    CHECK(nineSlice(Image{}, Borders{}, 1, 5, 5).w == 5);                  // empty source: blank, no crash

    Image px = Image::blank(1, 1);
    px.rgba = {200, 100, 50, 128};
    Image pm = premultiplied(px);
    CHECK(pm.rgba[0] == 100 && pm.rgba[1] == 50 && pm.rgba[2] == 25 && pm.rgba[3] == 128);

    // which APK is the game: base.apk of the Minecraft package, not other apps' APKs
    const std::string maps =
        "7f00-7f10 r--p 00000000 fd:09 1 /data/app/~~a/org.levimc.launcher-b/base.apk\n"
        "7f20-7f30 r--p 00000000 fd:09 2 /data/app/~~c/com.google.android.gms-d/base.apk\n"
        "7f40-7f50 r--p 00000000 fd:09 3 /data/app/~~e/com.mojang.minecraftpe-f/split_config.arm64.apk\n"
        "7f60-7f70 r--p 00000000 fd:09 4 /data/app/~~e/com.mojang.minecraftpe-f/base.apk\n";
    CHECK_EQ(*pickGameApk(maps), std::string("/data/app/~~e/com.mojang.minecraftpe-f/base.apk"));
    CHECK(!pickGameApk("7f00 r--p /system/framework/framework-res.apk\n").has_value());
    CHECK_EQ(*pickGameApk("7f00 r--p /data/app/x/com.mojang.minecraftpe-y/split_a.apk\n"),
             std::string("/data/app/x/com.mojang.minecraftpe-y/split_a.apk"));
    fs::remove_all(d);
}

static void putFile(const fs::path& p, const std::string& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << bytes;
}

static void testLayeredPack() {
    const fs::path d = tempDir("layers");
    const std::string png(reinterpret_cast<const char*>(testdata::kBookBackPng), testdata::kBookBackPng_size);
    // bottom layer: the mod's own copy (png + 9-slice json); top layer: a player's pack with only a different png
    const std::string json = R"({"nineslice_size":14})";
    putFile(d / "art" / "textures/ui/book_back.png", png);
    putFile(d / "art" / "textures/ui/book_back.json", json);
    putFile(d / "art" / "textures/ui/only_bottom.png", png);
    std::string recolored = png;  // not a valid PNG on purpose: a damaged upper layer must fall through
    recolored[0] = 'X';
    putFile(d / "pack" / "textures/ui/book_back.png", recolored);
    putFile(d / "pack" / "textures/ui/other.png", png);

    LayeredPack lp;
    lp.add(d / "pack", "pack");
    lp.add(d / "art", "bundled");
    CHECK_EQ(lp.layerCount(), size_t(2));
    std::string from;
    auto t = lp.texture("textures/ui/book_back", &from);
    CHECK(t && t->image.w == 28);
    CHECK_EQ(from, std::string("bundled"));  // damaged top png is skipped
    CHECK(t && t->slice && t->slice->b.left == 14);
    from.clear();
    CHECK(lp.texture("textures/ui/other", &from) && from == "pack");
    CHECK(lp.texture("textures/ui/other", &from)->slice == std::nullopt);  // no json anywhere
    CHECK(!lp.texture("textures/ui/missing"));
    CHECK(lp.read("textures/ui/only_bottom.png", &from) && from == "bundled");

    // a valid upper png wins, and takes the json of a lower layer when it has none itself
    putFile(d / "pack" / "textures/ui/book_back.png", png);
    CHECK(lp.texture("textures/ui/book_back", &from) && from == "pack");
    CHECK(lp.texture("textures/ui/book_back")->slice.has_value());

    // active global packs: order of the json file, folders found by manifest uuid
    const fs::path mojang = d / "files" / "games" / "com.mojang";
    putFile(mojang / "resource_packs" / "A pack" / "manifest.json", R"({"header":{"uuid":"aaaa-1"}})");
    putFile(mojang / "resource_packs" / "B pack" / "manifest.json", "\xEF\xBB\xBF" R"({"header":{"uuid":"bbbb-2"}})");
    putFile(mojang / "resource_packs" / "broken" / "manifest.json", "not json");
    putFile(mojang / "minecraftpe" / "global_resource_packs.json",
            R"([{"pack_id":"bbbb-2","version":[1,0,0]},{"pack_id":"missing","version":[1]},{"pack_id":"aaaa-1","version":[1]}])");
    auto dirs = activeGlobalPackDirs(mojang);
    CHECK_EQ(dirs.size(), size_t(2));
    CHECK(dirs.size() == 2 && dirs[0].filename() == "B pack" && dirs[1].filename() == "A pack");
    CHECK(activeGlobalPackDirs(d / "nowhere").empty());

    const std::string mod = (d / "files" / "mods" / "x").string();
    CHECK(findComMojang(mod).has_value() && *findComMojang(mod) == mojang.string());
    fs::remove_all(d);
}


// ---- bitmap font, own-pack path remap, the notebook screen
static Image syntheticFontSheet() {
    Image sh = Image::blank(128, 120);
    auto lit = [&](int cp, int cols) {
        for (int x = 0; x < cols; ++x)
            for (int y = BitmapFont::kTop; y < BitmapFont::kTop + 7; ++y) {
                uint8_t* p = sh.px((cp % 16) * 8 + x, (cp / 16) * 12 + y);
                p[0] = p[1] = p[2] = 255;
                p[3] = 255;
            }
    };
    for (int cp = 0x21; cp <= 0x7E; ++cp) lit(cp, cp == 'i' ? 1 : cp == 'l' ? 2 : 5);
    return sh;
}

static void testSafeFolder() {
    CHECK(Library::safeFolder("/storage/emulated/0/Android/media/org.levimc.launcher/minecraft/com.mojang.minecraftpe/mods/Notebook") ==
          fs::path("/storage/emulated/0/Download/MC Notebook"));
    CHECK(Library::safeFolder("/storage/1234-ABCD/Android/data/x") == fs::path("/storage/1234-ABCD/Download/MC Notebook"));
    CHECK(Library::safeFolder("/data/local/tmp/mod") == fs::path("/storage/emulated/0/Download/MC Notebook"));
    CHECK(Library::safeFolder("/Android/x") == fs::path("/storage/emulated/0/Download/MC Notebook"));

    const fs::path d = tempDir("safe");
    Library a(d / "a"), b(d / "b");
    CHECK(a.ensure() && a.write(Book{{"one"}, "x.json"}) && a.write(Book{{"two"}, "y.json"}));
    CHECK(b.writable() && !fs::exists(d / "b" / ".nb_write_test"));
    CHECK(b.ensure() && b.write(Book{{"mine"}, "x.json"}));
    putFile(d / "a" / "notes.txt", "not a book");
    CHECK_EQ(Library::copyMissing(d / "a", d / "b"), 1);  // only y.json: x.json and default.json are already there, notes.txt is no book
    CHECK_EQ(b.read("x.json").pages[0], std::string("mine"));  // never overwritten
    CHECK_EQ(b.read("y.json").pages[0], std::string("two"));
    CHECK(!fs::exists(d / "b" / "notes.txt"));
    CHECK_EQ(Library::copyMissing(d / "a", d / "b"), 0);  // nothing left to copy
    CHECK_EQ(Library::copyMissing(d / "missing", d / "c"), 0);
    putFile(d / "file", "x");
    CHECK(!Library(d / "file" / "sub").writable());  // a folder under a file cannot be made
}

static void testBitmapFont() {
    BitmapFont f;
    CHECK(!f.ok());
    CHECK(!f.load(Image::blank(8, 8)));
    CHECK(f.load(syntheticFontSheet()));
    CHECK_EQ(f.advance('A'), 6);
    CHECK_EQ(f.advance('i'), 2);
    CHECK_EQ(f.advance('l'), 3);
    CHECK_EQ(f.advance(' '), 4);
    CHECK_EQ(f.advance(U'\u00e4'), f.advance('?'));  // outside ASCII -> '?'
    CHECK_EQ(f.textWidth(U"Ail "), 6 + 2 + 3 + 4);
    Image g = f.glyph('A', 0xFF102030, 3);
    CHECK_EQ(g.w, 15);
    CHECK_EQ(g.h, 24);
    CHECK(g.px(0, 0)[0] == 0x10 && g.px(0, 0)[1] == 0x20 && g.px(0, 0)[2] == 0x30 && g.px(0, 0)[3] == 255);
    CHECK(g.px(0, 23)[3] == 0);  // the descender row of 'A' is empty
    CHECK(f.glyph(' ', 0xFF000000, 3).empty());
    BitmapFont none;
    CHECK(none.glyph('A', 0xFF000000, 3).empty());
    CHECK_EQ(none.advance('A'), 6);

    // non-ASCII: the sheet's own accented cells, then glyph pages, then '?'
    CHECK_EQ(BitmapFont::cellOf('A'), 65);
    CHECK_EQ(BitmapFont::cellOf(U'\u00c0'), 0);
    CHECK_EQ(BitmapFont::cellOf(U'\u0207'), 24);
    CHECK_EQ(BitmapFont::cellOf(U'\u00c7'), 128);
    CHECK_EQ(BitmapFont::cellOf(U'\u0192'), 159);
    CHECK_EQ(BitmapFont::cellOf(U'\u00e1'), -1);  // a-acute is not on the sheet (it is on glyph page 00)
    Image sheet = syntheticFontSheet();
    for (int x = 0; x < 4; ++x)  // cell 129 is u-diaeresis: 4 columns of ink
        for (int y = BitmapFont::kTop; y < BitmapFont::kTop + 7; ++y) sheet.px((129 % 16) * 8 + x, (129 / 16) * 12 + y)[3] = 255;
    BitmapFont f2;
    CHECK(f2.load(sheet));
    CHECK(f2.has(U'\u00fc') && !f2.has(U'\u00e1'));
    CHECK_EQ(f2.advance(U'\u00fc'), 5);
    CHECK_EQ(f2.advance(U'\u00e1'), f2.advance('?'));  // no loader: '?'
    int asked = 0;
    f2.setPageLoader([&](int page) -> std::optional<Image> {
        ++asked;
        if (page != 0) return std::nullopt;
        Image pg = Image::blank(256, 256);  // cell 0xE1 (a-acute): 10 columns x 8 rows of ink, from cell row 4
        for (int x = 0; x < 10; ++x)
            for (int y = 4; y < 12; ++y) pg.px((0xE1 % 16) * 16 + x, (0xE1 / 16) * 16 + y)[3] = 255;
        return pg;
    });
    CHECK(f2.has(U'\u00e1'));
    CHECK_EQ(f2.advance(U'\u00e1'), 5 + 1);  // 10 page pixels -> 5 drawn pixels, plus the gap
    Image pa = f2.glyph(U'\u00e1', 0xFF102030, 2);
    CHECK(pa.w == 10 && pa.h == 16);
    CHECK(pa.px(0, 4)[3] == 255 && pa.px(0, 0)[3] == 0 && pa.px(0, 15)[3] == 0 && pa.px(0, 4)[0] == 0x10);  // inked rows 4..11 -> drawn rows 2..5
    CHECK(f2.glyph(U'\u00e1', 0xFF102030, 2).w == 10);
    CHECK(!f2.has(U'\u0416') && f2.advance(U'\u0416') == f2.advance('?'));  // page 04 is missing
    CHECK(!f2.has(U'\u0417'));
    CHECK_EQ(asked, 2);  // page 00 and page 04, each once, also the failed one
    CHECK(f2.glyph(U'\u0416', 0xFF000000, 1).w == f2.glyph('?', 0xFF000000, 1).w);
}

static void testOwnPackRemap() {
    const fs::path d = tempDir("ownpack");
    const std::string png(reinterpret_cast<const char*>(testdata::kBookBackPng), testdata::kBookBackPng_size);
    putFile(d / "own" / "textures/notebook/book_back.png", png);
    putFile(d / "own" / "textures/notebook/book_back.json", R"({"nineslice_size":14})");
    putFile(d / "own" / "textures/notebook/font/default8.png", png);
    putFile(d / "own" / "textures/ui/book_back.png", "vanilla path must not be read from the own pack");
    putFile(d / "theme" / "textures/ui/book_back.png", png);
    LayeredPack lp;
    lp.addOwn(d / "own", "own");
    std::string from;
    auto t = lp.texture("textures/ui/book_back", &from);
    CHECK(t && from == "own" && t->slice && t->slice->b.left == 14);
    CHECK(lp.read("font/default8.png", &from) && from == "own");
    CHECK(!lp.read("textures/ui/nothing.png"));
    // a re-textured pack above the own pack wins, at the vanilla path
    LayeredPack themed;
    themed.add(d / "theme", "theme");
    themed.addOwn(d / "own", "own");
    CHECK(themed.texture("textures/ui/book_back", &from) && from == "theme");
    CHECK(themed.texture("textures/ui/book_back")->slice.has_value());  // json comes from the own layer
    fs::remove_all(d);
}

static bool overlaps(const UiRect& a, const UiRect& b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}
static std::pair<float, float> centerOf(const UiRect& r) { return {r.x + r.w / 2, r.y + r.h / 2}; }

static BookUi::Outcome tap(BookUi& ui, int widget) {
    const auto [x, y] = centerOf(ui.rect(widget));
    ui.touch(BookUi::TouchKind::Down, x, y);
    return ui.touch(BookUi::TouchKind::Up, x, y);
}

static bool hasText(const std::vector<UiOp>& ops, const std::string& s) {
    for (const auto& op : ops)
        if (op.kind == UiOp::Kind::Text && op.text == s) return true;
    return false;
}
static bool hasImage(const std::vector<UiOp>& ops, const std::string& tex) {
    for (const auto& op : ops)
        if (op.kind == UiOp::Kind::Image && op.tex == tex) return true;
    return false;
}

static void testBookUi() {
    const fs::path d = tempDir("bookui");
    Library lib(d / "Notebook");
    Notebook nb(lib);
    nb.open();
    BitmapFont font;
    font.load(syntheticFontSheet());
    BookUi ui(nb, font);
    ui.layout(1600, 720);
    ui.reset();
    CHECK_EQ(ui.scale(), 3);

    // layout: everything on screen; the left column clear of the book; the vanilla numbers
    for (int w = 0; w < BookUi::kWidgetCount; ++w) {
        const UiRect& r = ui.rect(w);
        CHECK(r.x >= 0 && r.y >= 0 && r.x + r.w <= 1600 && r.y + r.h <= 720);
        if (w <= BookUi::kBook4) CHECK(!overlaps(r, ui.bookRect()));
    }
    CHECK_EQ(ui.rect(BookUi::kTextL).w, 128.0f * 3);
    CHECK_EQ(ui.rect(BookUi::kTextL).h, 149.0f * 3);
    CHECK_EQ(ui.bookRect().w, 320.0f * 3);
    CHECK_EQ(ui.bookRect().h, 207.0f * 3);
    CHECK_EQ(ui.rect(BookUi::kTextR).x - ui.rect(BookUi::kTextL).x, 150.0f * 3);  // 21 -> 171
    for (int a = 0; a < BookUi::kWidgetCount; ++a)
        for (int b = a + 1; b < BookUi::kWidgetCount; ++b) {
            const bool toolVsPencil = (a == BookUi::kPencilL || a == BookUi::kPencilR) && b >= BookUi::kNewLine && b <= BookUi::kDel;
            if (!toolVsPencil) CHECK(!overlaps(ui.rect(a), ui.rect(b)));
        }
    // a small and a narrow screen still lay out inside the screen
    ui.layout(720, 360);
    CHECK_EQ(ui.scale(), 1);
    for (int w = 0; w < BookUi::kWidgetCount; ++w) CHECK(ui.rect(w).x + ui.rect(w).w <= 720 + 0.01f);
    ui.layout(1600, 720);

    // one page: the left page and the blank right page, a pencil on each, no arrows, no tools
    CHECK(ui.enabled(BookUi::kTextL) && ui.enabled(BookUi::kTextR));
    CHECK(ui.enabled(BookUi::kPencilL) && ui.enabled(BookUi::kPencilR));
    CHECK(!ui.enabled(BookUi::kPrev) && !ui.enabled(BookUi::kNext));
    CHECK(!ui.enabled(BookUi::kNewLine) && !ui.enabled(BookUi::kAdd) && !ui.enabled(BookUi::kDel));
    CHECK(ui.enabled(BookUi::kClose));
    CHECK(ui.enabled(BookUi::kBook0) && !ui.enabled(BookUi::kBook1));
    CHECK_EQ(ui.hit(centerOf(ui.rect(BookUi::kName)).first, centerOf(ui.rect(BookUi::kName)).second), int(BookUi::kName));
    CHECK_EQ(ui.hit(centerOf(ui.rect(BookUi::kTextR)).first, centerOf(ui.rect(BookUi::kTextR)).second), int(BookUi::kTextR));
    CHECK_EQ(ui.hit(1.0f, 715.0f), int(BookUi::kNone));

    // typing needs focus
    ui.text("ignored");
    CHECK_EQ(nb.pageTextAt(0), std::string(""));
    auto o = ui.touch(BookUi::TouchKind::Down, centerOf(ui.rect(BookUi::kTextL)).first, centerOf(ui.rect(BookUi::kTextL)).second);
    ui.touch(BookUi::TouchKind::Up, centerOf(ui.rect(BookUi::kTextL)).first, centerOf(ui.rect(BookUi::kTextL)).second);
    CHECK(o.redraw && o.keyboard == 1 && o.multiline);
    CHECK(ui.focus() == BookUi::Focus::Page && ui.side() == 0);
    CHECK(ui.enabled(BookUi::kNewLine) && ui.enabled(BookUi::kAdd) && ui.enabled(BookUi::kDel) && !ui.enabled(BookUi::kPencilL));
    ui.text("hello");
    CHECK_EQ(nb.pageTextAt(0), std::string("hello"));
    ui.key(BookUi::Key::Enter);
    ui.text("w");
    CHECK_EQ(nb.pageTextAt(0), std::string("hello\nw"));
    tap(ui, BookUi::kNewLine);  // the on-screen New line button (the launcher's keyboard has no Enter)
    ui.text("x");
    CHECK_EQ(nb.pageTextAt(0), std::string("hello\nw\nx"));
    ui.key(BookUi::Key::Backspace);
    ui.key(BookUi::Key::Backspace);
    CHECK_EQ(nb.pageTextAt(0), std::string("hello\nw"));
    ui.key(BookUi::Key::Backspace);
    ui.key(BookUi::Key::Backspace);
    CHECK_EQ(nb.pageTextAt(0), std::string("hello"));
    ui.key(BookUi::Key::Left);
    ui.text("X");
    CHECK_EQ(nb.pageTextAt(0), std::string("hellXo"));
    // a tap in the text places the cursor: far left of line 0 -> position 0
    const UiRect tr = ui.rect(BookUi::kTextL);
    ui.touch(BookUi::TouchKind::Down, tr.x + 1, tr.y + 2);
    ui.touch(BookUi::TouchKind::Up, tr.x + 1, tr.y + 2);
    CHECK_EQ(ui.pageBox(0).cursor(), size_t(0));

    // the drawing ops: the vanilla pieces in the vanilla order, the text, the label, the cursor
    {
        const auto ops = ui.draw();
        CHECK(ops.front().kind == UiOp::Kind::Fill && ops[1].tex == "textures/ui/book_back" && ops[1].sliced);
        CHECK(ops[2].tex == "textures/ui/book_spine" && ops[3].tex == "textures/ui/book_pageedge_left");
        CHECK(hasImage(ops, "textures/ui/book_pagecrease_right") && hasImage(ops, "textures/ui/close_button_default"));
        CHECK(hasImage(ops, "textures/ui/book_texteditbox_hover"));  // the page being edited
        CHECK(hasText(ops, "hellXo") && hasText(ops, "Page 1 of 2"));
        CHECK(hasImage(ops, "textures/ui/book_newline_default") && hasImage(ops, "textures/ui/book_addtextpage_default"));
        CHECK(hasText(ops, "Page 2 of 2"));  // the blank right page counts
        bool cursor = false;
        for (const auto& op : ops)
            if (op.kind == UiOp::Kind::Fill && op.w == 3 && op.h == 27) cursor = true;
        CHECK(cursor);
    }
    // the text keeps 2 units of space inside the frame of the page being edited
    {
        const auto ops = ui.draw();
        const UiRect& r = ui.rect(BookUi::kTextL);
        bool padded = false;
        for (const auto& op : ops)
            if (op.kind == UiOp::Kind::Text && op.text == "hellXo") padded = op.x == r.x + 2 * 3 && op.y == r.y + 2 * 3;
        CHECK(padded);
        // a tap in the padding itself (left of the first letter, above the first line) still lands on line 0, column 0
        ui.touch(BookUi::TouchKind::Down, r.x + 1, r.y + 1);
        ui.touch(BookUi::TouchKind::Up, r.x + 1, r.y + 1);
        CHECK_EQ(ui.pageBox(0).cursor(), size_t(0));
        ui.key(BookUi::Key::End);
    }
    // the cursor blinks: hidden after a toggle, shown again by any input
    {
        auto cursorDrawn = [&] {
            for (const auto& op : ui.draw())
                if (op.kind == UiOp::Kind::Fill && op.w == 3 && op.h == 27) return true;
            return false;
        };
        CHECK(ui.caretVisible() && cursorDrawn());
        ui.toggleCaret();
        CHECK(!ui.caretVisible() && !cursorDrawn());
        ui.key(BookUi::Key::Right);
        CHECK(ui.caretVisible() && cursorDrawn());
        ui.toggleCaret();
        ui.text("");
        CHECK(cursorDrawn());
    }

    // sounds: pages flip, buttons click, the pencil and typing are silent
    {
        CHECK_EQ(ui.text("").sound, 0);
        CHECK_EQ(ui.key(BookUi::Key::Right).sound, 0);
    }
    // pages: add -> a right page appears and is edited; add again -> a new spread
    CHECK_EQ(tap(ui, BookUi::kAdd).sound, int(BookUi::kSoundFlip));
    CHECK_EQ(nb.pageCount(), size_t(2));
    CHECK(ui.focus() == BookUi::Focus::Page && ui.side() == 1);
    CHECK(ui.enabled(BookUi::kTextR) && ui.enabled(BookUi::kPencilL) && !ui.enabled(BookUi::kPencilR));
    CHECK(!ui.enabled(BookUi::kPrev) && !ui.enabled(BookUi::kNext));
    ui.key(BookUi::Key::Backspace);  // the new page holds one space
    ui.text("page two");
    CHECK_EQ(nb.pageTextAt(1), std::string("page two"));
    CHECK_EQ(nb.pageTextAt(0), std::string("hellXo"));
    {
        const auto ops = ui.draw();
        CHECK(hasText(ops, "Page 1 of 2") && hasText(ops, "Page 2 of 2") && hasText(ops, "page two"));
    }
    tap(ui, BookUi::kAdd);
    CHECK_EQ(nb.pageCount(), size_t(3));
    CHECK_EQ(ui.leftIndex(), size_t(2));
    CHECK(ui.side() == 0 && ui.pageBox(0).value() == " " && ui.pageBox(1).value().empty() && ui.enabled(BookUi::kTextR));
    CHECK(ui.enabled(BookUi::kPrev) && !ui.enabled(BookUi::kNext));
    tap(ui, BookUi::kPrev);
    CHECK_EQ(ui.leftIndex(), size_t(0));
    CHECK(ui.focus() == BookUi::Focus::None);
    CHECK_EQ(ui.pageBox(0).value(), std::string("hellXo"));
    CHECK_EQ(ui.pageBox(1).value(), std::string("page two"));
    CHECK(ui.enabled(BookUi::kNext) && !ui.enabled(BookUi::kPrev));
    CHECK_EQ(tap(ui, BookUi::kPencilR).sound, 0);  // the pencil starts editing that page, cursor at the end
    CHECK(ui.focus() == BookUi::Focus::Page && ui.side() == 1 && ui.pageBox(1).cursor() == size_t(8));
    CHECK(!ui.enabled(BookUi::kAdd));  // not the last page
    tap(ui, BookUi::kNext);
    CHECK_EQ(ui.leftIndex(), size_t(2));
    // the blank page after the last one becomes a real page with the first character
    tap(ui, BookUi::kTextR);
    CHECK(ui.focus() == BookUi::Focus::Page && ui.side() == 1 && !ui.enabled(BookUi::kAdd) && !ui.enabled(BookUi::kDel));
    CHECK_EQ(nb.pageCount(), size_t(3));
    ui.text("v");
    CHECK_EQ(nb.pageCount(), size_t(4));
    CHECK_EQ(nb.pageTextAt(3), std::string("v"));
    CHECK_EQ(nb.pageTextAt(2), std::string(" "));
    CHECK(ui.enabled(BookUi::kDel));
    tap(ui, BookUi::kDel);
    CHECK_EQ(nb.pageCount(), size_t(3));
    CHECK(ui.pageBox(1).value().empty());
    tap(ui, BookUi::kPencilL);
    CHECK(ui.enabled(BookUi::kDel));
    tap(ui, BookUi::kDel);
    CHECK_EQ(nb.pageCount(), size_t(2));
    CHECK_EQ(ui.leftIndex(), size_t(0));
    CHECK_EQ(ui.pageBox(1).value(), std::string("page two"));

    // a press that slides off the button does nothing; releasing on it activates
    ui.touch(BookUi::TouchKind::Down, centerOf(ui.rect(BookUi::kClose)).first, centerOf(ui.rect(BookUi::kClose)).second);
    CHECK_EQ(ui.pressed(), int(BookUi::kClose));
    ui.touch(BookUi::TouchKind::Move, 5, 700);
    CHECK_EQ(ui.pressed(), int(BookUi::kNone));
    o = ui.touch(BookUi::TouchKind::Up, centerOf(ui.rect(BookUi::kClose)).first, centerOf(ui.rect(BookUi::kClose)).second);
    CHECK(!o.close);

    // name field + new book
    o = ui.touch(BookUi::TouchKind::Down, centerOf(ui.rect(BookUi::kName)).first, centerOf(ui.rect(BookUi::kName)).second);
    ui.touch(BookUi::TouchKind::Up, centerOf(ui.rect(BookUi::kName)).first, centerOf(ui.rect(BookUi::kName)).second);
    CHECK(ui.focus() == BookUi::Focus::Name && o.keyboard == 1 && !o.multiline);  // the name is a single line
    for (int i = 0; i < 7; ++i) ui.key(BookUi::Key::Backspace);
    ui.text("journal\n");  // a newline never enters the name
    CHECK_EQ(nb.nameField(), std::string("journal "));
    ui.key(BookUi::Key::Backspace);
    CHECK_EQ(nb.nameField(), std::string("journal"));
    CHECK_EQ(tap(ui, BookUi::kNewBook).sound, int(BookUi::kSoundClick));
    CHECK_EQ(nb.book().location, std::string("journal.json"));
    CHECK_EQ(nb.bookNames().size(), size_t(2));
    CHECK(ui.enabled(BookUi::kBook1));
    CHECK_EQ(ui.pageBox(0).value(), std::string(""));
    tap(ui, BookUi::kTextR);  // typing on the blank page of a one-page book adds the second page
    ui.text("r");
    CHECK_EQ(nb.pageCount(), size_t(2));
    CHECK_EQ(nb.pageTextAt(0), std::string(""));
    CHECK_EQ(nb.pageTextAt(1), std::string("r"));
    tap(ui, BookUi::kBook0);  // sorted: "default" first
    CHECK_EQ(nb.book().location, std::string("default.json"));
    CHECK_EQ(ui.nameBox().value(), std::string("default"));
    CHECK_EQ(ui.pageBox(0).value(), std::string("hellXo"));
    CHECK_EQ(ui.pageBox(1).value(), std::string("page two"));

    // rename + delete act on the name field
    tap(ui, BookUi::kBook1);
    CHECK_EQ(nb.nameField(), std::string("journal"));
    tap(ui, BookUi::kName);
    ui.text("2");
    tap(ui, BookUi::kRename);
    CHECK_EQ(nb.book().location, std::string("journal2.json"));
    tap(ui, BookUi::kDelete);
    CHECK_EQ(nb.book().location, std::string("default.json"));
    CHECK_EQ(nb.bookNames().size(), size_t(1));

    // back key: first leaves the text field, then closes; a tap outside only drops the focus; the X closes
    CHECK(ui.focus() == BookUi::Focus::Name);
    o = ui.key(BookUi::Key::Back);
    CHECK(!o.close && o.keyboard == -1 && ui.focus() == BookUi::Focus::None);
    o = ui.key(BookUi::Key::Back);
    CHECK(o.close);
    tap(ui, BookUi::kTextL);
    o = ui.touch(BookUi::TouchKind::Down, 1599, 719);
    CHECK(o.keyboard == -1 && ui.focus() == BookUi::Focus::None);
    ui.touch(BookUi::TouchKind::Up, 1599, 719);
    CHECK(tap(ui, BookUi::kClose).close);

    // key codes
    CHECK(BookUi::keyFromAndroid(67) == BookUi::Key::Backspace);
    CHECK(BookUi::keyFromAndroid(4) == BookUi::Key::Back);
    CHECK(BookUi::keyFromAndroid(66) == BookUi::Key::Enter);
    CHECK(!BookUi::keyFromAndroid(74).has_value());  // ';' is not an editing key

    // long text wraps at the text box width and stops at 14 lines
    tap(ui, BookUi::kTextL);
    ui.text(std::string(400, 'W'));
    CHECK(ui.pageBox(0).lines().size() <= 14);
    for (size_t i = 0; i < ui.pageBox(0).lines().size(); ++i)
        CHECK(font.textWidth(utf::decode(ui.pageBox(0).lineText(i))) * ui.scale() <= int(ui.rect(BookUi::kTextL).w) - 4 * ui.scale());
    fs::remove_all(d);
}


// ---- .brarchive reader, ranged zip reads, reader layers
static std::vector<uint8_t> makeBrArchive(const std::vector<std::pair<std::string, std::string>>& files) {
    std::vector<uint8_t> out;
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i))); };
    const uint64_t magic = BrArchive::kMagic;
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>(magic >> (8 * i)));
    u32(static_cast<uint32_t>(files.size()));
    u32(1);
    uint32_t offset = 0;
    for (const auto& [name, data] : files) {
        std::vector<uint8_t> e(BrArchive::kEntry, 0);
        e[0] = static_cast<uint8_t>(name.size());
        std::copy(name.begin(), name.end(), e.begin() + 1);
        for (int i = 0; i < 4; ++i) e[1 + BrArchive::kMaxName + i] = static_cast<uint8_t>(offset >> (8 * i));
        for (int i = 0; i < 4; ++i) e[1 + BrArchive::kMaxName + 4 + i] = static_cast<uint8_t>(data.size() >> (8 * i));
        out.insert(out.end(), e.begin(), e.end());
        offset += static_cast<uint32_t>(data.size());
    }
    for (const auto& f : files) out.insert(out.end(), f.second.begin(), f.second.end());
    return out;
}

static void testBrArchive() {
    const std::string png(reinterpret_cast<const char*>(testdata::kBookBackPng), testdata::kBookBackPng_size);
    const auto bytes = makeBrArchive({{"textures/ui/book_back.png", png},
                                      {"textures/ui/book_back.json", R"({"nineslice_size":14})"},
                                      {"ui/book_screen.json", "{}"}});
    BrArchive a;
    CHECK(a.openBytes(bytes));
    CHECK_EQ(a.entryCount(), size_t(3));
    CHECK(a.has("ui/book_screen.json") && !a.has("ui/nothing.json"));
    const auto got = a.read("textures/ui/book_back.png");
    CHECK(got && std::string(got->begin(), got->end()) == png);
    CHECK_EQ(a.findSuffix("book_back.json").size(), size_t(1));
    // damaged input is refused, not crashed on
    BrArchive bad;
    CHECK(!bad.openBytes({}));
    auto wrongMagic = bytes;
    wrongMagic[0] ^= 0xFF;
    CHECK(!bad.openBytes(wrongMagic));
    auto wrongVersion = bytes;
    wrongVersion[12] = 7;
    CHECK(!bad.openBytes(wrongVersion));
    auto truncated = bytes;
    truncated.resize(100);
    CHECK(!bad.openBytes(truncated));
    auto shortData = bytes;
    shortData.resize(shortData.size() - 1);  // the last entry now reaches past the end: it is skipped
    BrArchive partial;
    CHECK(partial.openBytes(shortData) && partial.entryCount() == 2 && !partial.has("ui/book_screen.json"));

    // inside a stored zip entry (the APK case): only the index and the asked-for files are read. The archive of a
    // directory holds the files directly in it, named without the directory.
    const auto dirBytes = makeBrArchive({{"book_back.png", png}, {"book_back.json", R"({"nineslice_size":14})"}});
    const fs::path d = tempDir("brzip");
    {
        std::ofstream f(d / "game.apk", std::ios::binary);
        // minimal zip with one stored entry "assets/vanilla/__brarchive/ui.brarchive"
        const std::string name = "assets/vanilla/__brarchive/textures/ui.brarchive";
        auto le = [&](uint64_t v, int n) { for (int i = 0; i < n; ++i) f.put(static_cast<char>((v >> (8 * i)) & 0xFF)); };
        const uint32_t crc = static_cast<uint32_t>(crc32(0, dirBytes.data(), static_cast<uInt>(dirBytes.size())));
        le(0x04034b50, 4); le(20, 2); le(0, 2); le(0, 2); le(0, 2); le(0, 2); le(crc, 4);
        le(dirBytes.size(), 4); le(dirBytes.size(), 4); le(name.size(), 2); le(0, 2);
        f.write(name.data(), static_cast<std::streamsize>(name.size()));
        f.write(reinterpret_cast<const char*>(dirBytes.data()), static_cast<std::streamsize>(dirBytes.size()));
        const uint32_t cdOff = 30 + static_cast<uint32_t>(name.size()) + static_cast<uint32_t>(dirBytes.size());
        le(0x02014b50, 4); le(20, 2); le(20, 2); le(0, 2); le(0, 2); le(0, 2); le(0, 2); le(crc, 4);
        le(dirBytes.size(), 4); le(dirBytes.size(), 4); le(name.size(), 2); le(0, 2); le(0, 2); le(0, 2); le(0, 2); le(0, 4); le(0, 4);
        f.write(name.data(), static_cast<std::streamsize>(name.size()));
        const uint32_t cdSize = 46 + static_cast<uint32_t>(name.size());
        le(0x06054b50, 4); le(0, 2); le(0, 2); le(1, 2); le(1, 2); le(cdSize, 4); le(cdOff, 4); le(0, 2);
    }
    ApkArchives apk;
    CHECK(!apk.open((d / "nothing.apk").string(), "assets/vanilla/"));
    CHECK(apk.open((d / "game.apk").string(), "assets/vanilla/"));
    CHECK_EQ(apk.archiveCount(), size_t(1));
    CHECK_EQ(apk.dirOf(0), std::string("textures/ui"));
    const auto fromApk = apk.read("textures/ui/book_back.png");
    CHECK(fromApk && std::string(fromApk->begin(), fromApk->end()) == png);
    CHECK(apk.has("textures/ui/book_back.json") && !apk.has("textures/ui/missing.png") && !apk.has("book_back.json"));
    CHECK(!apk.read("textures/ui/missing.png") && !apk.read("textures/other/book_back.png"));
    ApkArchives wrongPack;
    CHECK(wrongPack.open((d / "game.apk").string(), "assets/other/") && wrongPack.archiveCount() == 0);
    ZipArchive z;
    CHECK(z.open((d / "game.apk").string()));
    const std::string entry = "assets/vanilla/__brarchive/textures/ui.brarchive";
    CHECK(z.isStored(entry));
    const auto slice = z.readStoredRange(entry, 0, 8);
    CHECK(slice && slice->size() == 8 && (*slice)[0] == 0x7D);
    CHECK(!z.readStoredRange(entry, dirBytes.size(), 1).has_value());  // outside the entry

    // a reader layer sits between folder layers and falls through when it has nothing
    LayeredPack lp;
    lp.addReader("vanilla", [&](const std::string& rel) { return apk.read(rel); });
    putFile(d / "own" / "textures/notebook/extra.png", png);
    lp.addOwn(d / "own", "own");
    std::string from;
    CHECK(lp.texture("textures/ui/book_back", &from) && from == "vanilla");
    CHECK(lp.texture("textures/ui/extra", &from) && from == "own");
    CHECK(lp.texture("textures/ui/book_back")->slice && lp.texture("textures/ui/book_back")->slice->b.left == 14);
    CHECK(!lp.pathOf("textures/ui/book_back.png").has_value());  // only inside the archive
    CHECK(lp.pathOf("textures/ui/extra.png").has_value());
    fs::remove_all(d);
}


// ---- FSB5 / FADPCM decoder
static std::vector<uint8_t> makeFsb5(uint32_t codec, int channels, uint32_t frames, int rate, const std::vector<uint8_t>& data, bool freqChunk = true) {
    std::vector<uint8_t> out;
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i))); };
    for (char c : std::string("FSB5")) out.push_back(static_cast<uint8_t>(c));
    const uint32_t sampleHeader = freqChunk ? 8 + 8 : 8;
    u32(1); u32(1); u32(sampleHeader); u32(0); u32(static_cast<uint32_t>(data.size())); u32(codec);
    for (int i = 0; i < 8 + 16 + 8 + 4 - 4; ++i) out.push_back(0);  // up to the 0x3C byte header
    out.resize(0x3C);
    const uint32_t lo = (freqChunk ? 1u : 0u) | (0u << 1) | ((channels == 2 ? 1u : 0u) << 5);
    u32(lo);
    u32(frames << 2);
    if (freqChunk) {
        u32((2u << 25) | (4u << 1));  // type 2 (frequency), size 4, last chunk
        u32(static_cast<uint32_t>(rate));
    }
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

static std::vector<uint8_t> fadpcmFrame(uint32_t coefs, uint32_t shifts, int16_t h1, int16_t h2, const std::vector<std::pair<int, uint32_t>>& words) {
    std::vector<uint8_t> f(0x8C, 0);
    auto put32 = [&](size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) f[at + i] = static_cast<uint8_t>(v >> (8 * i)); };
    put32(0, coefs); put32(4, shifts);
    f[8] = static_cast<uint8_t>(h1); f[9] = static_cast<uint8_t>(static_cast<uint16_t>(h1) >> 8);
    f[10] = static_cast<uint8_t>(h2); f[11] = static_cast<uint8_t>(static_cast<uint16_t>(h2) >> 8);
    for (const auto& [index, word] : words) put32(0x0C + 4 * static_cast<size_t>(index), word);
    return f;
}

static void testFsb5() {
    using Words = std::vector<std::pair<int, uint32_t>>;
    // all zero nibbles decode to silence
    auto silent = decodeFsb5(makeFsb5(0x10, 1, 256, 22050, fadpcmFrame(0, 0, 0, 0, {})));
    CHECK(silent && silent->rate == 22050 && silent->channels == 1 && silent->samples.size() == 256);
    CHECK(silent && std::all_of(silent->samples.begin(), silent->samples.end(), [](int16_t s) { return s == 0; }));
    // nibble 1 -> +1, nibble 0xF -> -1 (coefficient set 0 has no prediction)
    auto simple = decodeFsb5(makeFsb5(0x10, 1, 256, 22050, fadpcmFrame(0, 0, 0, 0, Words{{0, 0xF1}})));
    CHECK(simple && simple->samples[0] == 1 && simple->samples[1] == -1 && simple->samples[2] == 0);
    // prediction: coefficient set 1 (60 / 64 of the previous sample): 4, then 0 + 4*60/64 = 3; the header history seeds it
    auto predict = decodeFsb5(makeFsb5(0x10, 1, 256, 22050, fadpcmFrame(1, 0, 0, 0, Words{{0, 0x04}})));
    CHECK(predict && predict->samples[0] == 4 && predict->samples[1] == 3 && predict->samples[2] == 2);
    auto seeded = decodeFsb5(makeFsb5(0x10, 1, 256, 22050, fadpcmFrame(1, 0, 640, 0, {})));
    CHECK(seeded && seeded->samples[0] == 600);  // 640 * 60 / 64
    // a shift factor scales the nibble: factor 3 -> 8x
    auto scaled = decodeFsb5(makeFsb5(0x10, 1, 256, 22050, fadpcmFrame(0, 3, 0, 0, Words{{0, 0x01}})));
    CHECK(scaled && scaled->samples[0] == 0 + 1 * (1 << 3));
    // clamping: a huge history with a big coefficient stays within 16 bits
    auto loud = decodeFsb5(makeFsb5(0x10, 1, 256, 22050, fadpcmFrame(2, 0, 32767, -32768, {})));
    CHECK(loud && loud->samples[0] == 32767);
    // stereo: frames alternate between the channels; the sample count limits the output
    auto left = fadpcmFrame(0, 0, 0, 0, Words{{0, 0x01}}), right = fadpcmFrame(0, 0, 0, 0, Words{{0, 0x0F}});
    std::vector<uint8_t> stereoData = left;
    stereoData.insert(stereoData.end(), right.begin(), right.end());
    auto stereo = decodeFsb5(makeFsb5(0x10, 2, 200, 44100, stereoData));
    CHECK(stereo && stereo->channels == 2 && stereo->frames() == 200 && stereo->samples[0] == 1 && stereo->samples[1] == -1);
    // frequency: the chunk wins, else the index table
    CHECK(decodeFsb5(makeFsb5(0x10, 1, 256, 30614, fadpcmFrame(0, 0, 0, 0, {})))->rate == 30614);
    CHECK(decodeFsb5(makeFsb5(0x10, 1, 256, 0, fadpcmFrame(0, 0, 0, 0, {}), false))->rate == 4000);  // no chunk: the index table (0 = 4000)
    // a header that declares more samples than the data holds is cut to the data
    CHECK(decodeFsb5(makeFsb5(0x10, 1, 1000, 22050, fadpcmFrame(0, 0, 0, 0, {})))->frames() == 256);
    // PCM16
    std::vector<uint8_t> pcm = {1, 0, 0xFF, 0xFF, 0x34, 0x12};
    auto raw = decodeFsb5(makeFsb5(0x02, 1, 3, 22050, pcm));
    CHECK(raw && raw->samples.size() == 3 && raw->samples[0] == 1 && raw->samples[1] == -1 && raw->samples[2] == 0x1234);
    // refused, not crashed on
    CHECK(!decodeFsb5({}).has_value());
    auto badMagic = makeFsb5(0x10, 1, 256, 22050, fadpcmFrame(0, 0, 0, 0, {}));
    badMagic[0] = 'X';
    CHECK(!decodeFsb5(badMagic).has_value());
    auto truncated = makeFsb5(0x10, 1, 256, 22050, fadpcmFrame(0, 0, 0, 0, {}));
    truncated.resize(truncated.size() - 20);
    CHECK(!decodeFsb5(truncated).has_value());
    CHECK(!decodeFsb5(makeFsb5(0x0B, 1, 256, 22050, fadpcmFrame(0, 0, 0, 0, {}))).has_value());  // MPEG: not supported
    // WAV bytes
    const auto wav = toWav(*simple);
    CHECK(wav.size() == 44 + 256 * 2 && std::string(wav.begin(), wav.begin() + 4) == "RIFF" && wav[44] == 1 && wav[46] == 0xFF);

    // the game's real files, when the vanilla pack is at hand (NOTEBOOK_VANILLA_RP, default /home/claude/rp): the same
    // sounds decoded by tools/sounds/fsb5_decode.py give these sizes, peaks and checksums
    const char* env = std::getenv("NOTEBOOK_VANILLA_RP");
    const fs::path rp = env ? env : "/home/claude/rp";
    struct Real { const char* file; int rate, channels; size_t frames; int peak; uint32_t hash; };
    const Real reals[] = {{"sounds/item/book/open_flip1.fsb", 30614, 1, 22528, 14798, 2461465841u},
                          {"sounds/item/book/close_put2.fsb", 24834, 1, 8960, 6107, 3497165974u},
                          {"sounds/random/click.fsb", 38320, 2, 10752, 31631, 2294303476u}};
    for (const Real& r : reals) {
        const std::string bytes = readWholeFile((rp / r.file).string());
        if (bytes.empty()) continue;  // not available: skipped
        const auto dec = decodeFsb5(std::vector<uint8_t>(bytes.begin(), bytes.end()));
        CHECK(dec.has_value());
        if (!dec) continue;
        CHECK(dec->rate == r.rate && dec->channels == r.channels && dec->frames() == r.frames);
        int peak = 0;
        uint32_t h = 0;
        for (size_t i = 0; i < dec->samples.size(); ++i) {
            peak = std::max(peak, std::abs(static_cast<int>(dec->samples[i])));
            h = h * 31u + static_cast<uint16_t>(dec->samples[i]) + static_cast<uint32_t>(i);
        }
        CHECK_EQ(peak, r.peak);
        CHECK_EQ(h, r.hash);
    }
}


// ---- which packs are active: global packs, the current world's packs, options.txt
static void testActivePacks() {
    const fs::path d = tempDir("activepacks");
    auto pack = [&](const std::string& dir, const std::string& uuid) {
        putFile(d / "resource_packs" / dir / "manifest.json", R"({"header":{"uuid":")" + uuid + R"("}})");
    };
    pack("pA", "A"); pack("pB", "B"); pack("pG", "G");
    putFile(d / "minecraftpe/global_resource_packs.json", "\xEF\xBB\xBF[{\"pack_id\":\"G\",\"version\":[1,0,0]},{\"pack_id\":\"unknown\"}]");
    auto world = [&](const std::string& name, const std::string& packs, fs::file_time_type when) {
        putFile(d / "minecraftWorlds" / name / "world_resource_packs.json", packs);
        putFile(d / "minecraftWorlds" / name / "db/LOG", "x");
        fs::last_write_time(d / "minecraftWorlds" / name / "db/LOG", when);
        fs::last_write_time(d / "minecraftWorlds" / name / "world_resource_packs.json", when);
    };
    const auto now = fs::file_time_type::clock::now();
    world("w1", R"([{"pack_id":"A"}])", now - std::chrono::hours(5));
    world("w2", R"([{"pack_id":"B"},{"pack_id":"G"}])", now - std::chrono::hours(1));

    CHECK_EQ(activeGlobalPackDirs(d).size(), size_t(1));  // "unknown" has no folder
    auto all = activePacks(d, now - std::chrono::hours(10));
    CHECK(all.world == "w2" && all.dirs.size() == 2 && all.dirs[0].filename() == "pB" && all.dirs[1].filename() == "pG");  // world first, G once
    auto older = activePacks(d, now - std::chrono::minutes(30));  // the game started after both worlds were last touched
    CHECK(older.world.empty() && older.dirs.size() == 1 && older.dirs[0].filename() == "pG");  // no world opened this session
    auto none = activePacks(d / "missing", now);
    CHECK(none.dirs.empty() && none.world.empty());
    CHECK(packIdsOf("[{\"pack_id\":\"X\"},{\"nope\":1}]").size() == 1 && packIdsOf("not json").empty());

    const std::string options = "gfx_fancygraphics:1\naudio_sound:0.35\naudio_music:abc\n";
    CHECK(optionFloat(options, "audio_sound") && std::abs(*optionFloat(options, "audio_sound") - 0.35f) < 1e-6f);
    CHECK(!optionFloat(options, "audio_music").has_value() && !optionFloat(options, "audio_master").has_value());
    fs::remove_all(d);
}


void testButtonIcon() {
    for (const std::string& svg : {nb::icon::normal(), nb::icon::pressed()}) {
        CHECK(svg.rfind("<svg ", 0) == 0 && svg.size() > 100 && svg.compare(svg.size() - 6, 6, "</svg>") == 0);
        size_t open = 0, close = 0, selfClose = 0;
        for (size_t i = 0; i < svg.size(); ++i) {
            if (svg[i] == '<') (svg[i + 1] == '/' ? close : open)++;
            if (svg[i] == '/' && svg[i + 1] == '>') ++selfClose;
        }
        CHECK(open == close + selfClose);  // every element is closed
        CHECK(svg.find("viewBox=\"0 0 64 64\"") != std::string::npos);
        CHECK(svg.size() < 2048);  // goes through ButtonInfo as bytes on every registration
    }
    CHECK(nb::icon::normal() != nb::icon::pressed());
    CHECK(nb::icon::pressed().find("scale(0.85)") != std::string::npos && nb::icon::normal().find("scale(") == std::string::npos);
}

int main() {
    testUtf();
    testJson();
    testBook();
    testLibrary();
    testNotebook();
    testBookList();
    testTextBox();
    testLang();
    testResources();
    testLayeredPack();
    testSafeFolder();
    testBitmapFont();
    testOwnPackRemap();
    testBookUi();
    testBrArchive();
    testFsb5();
    testActivePacks();
    testButtonIcon();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
