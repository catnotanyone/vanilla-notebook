// Translations. The mod's own strings come from the Java mod's lang files (generated into LangData.hpp).
// The two strings Java borrowed from vanilla (Done, Page x of y) have English defaults here until they are
// read from the game's own language files.
#pragma once
#include <cctype>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "LangData.hpp"

namespace nb::lang {

inline std::string normalize(std::string_view code) {
    std::string out;
    for (char c : code) out.push_back(c == '-' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

inline const Table* findTable(std::string_view code) {
    for (unsigned i = 0; i < kTableCount; ++i)
        if (code == kTables[i].code) return &kTables[i];
    return nullptr;
}

inline const char* lookup(const Table* t, std::string_view key) {
    if (!t) return nullptr;
    for (unsigned i = 0; i < t->count; ++i)
        if (key == t->entries[i].key) return t->entries[i].value;
    return nullptr;
}

inline const char* builtin(std::string_view key) {
    if (key == "gui.done") return "Done";
    if (key == "book.pageIndicator") return "Page %s of %s";
    return nullptr;
}

// locale: "de_DE", "de-de", "en_US" ... Falls back to the same language (de_AT -> de_DE), then English, then the key.
inline std::string get(std::string_view locale, std::string_view key) {
    const std::string loc = normalize(locale);
    if (const char* v = lookup(findTable(loc), key)) return v;
    const std::string prefix = loc.substr(0, loc.find('_'));
    for (unsigned i = 0; i < kTableCount; ++i) {
        const std::string code = kTables[i].code;
        if (code.substr(0, code.find('_')) == prefix)
            if (const char* v = lookup(&kTables[i], key)) return v;
    }
    if (const char* v = lookup(findTable("en_us"), key)) return v;
    if (const char* v = builtin(key)) return v;
    return std::string(key);
}

// "Page %s of %s" + {"1","3"} -> "Page 1 of 3"
inline std::string format(std::string pattern, std::initializer_list<std::string> args) {
    std::string out;
    auto it = args.begin();
    for (size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '%' && i + 1 < pattern.size() && pattern[i + 1] == 's') {
            if (it != args.end()) out += *it++;
            ++i;
        } else {
            out.push_back(pattern[i]);
        }
    }
    return out;
}

// Minecraft colour codes ("§5Happy §9pride") -> runs of text with an RGB colour, for drawing one text
// command per run. Code 'r' resets to the default colour. Other formatting codes (bold etc.) are ignored.
struct Run {
    std::string text;
    unsigned rgb;
};
inline std::vector<Run> colorRuns(std::string_view s, unsigned defaultRgb) {
    static const unsigned kColors[16] = {0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA,
                                         0xFFAA00, 0xAAAAAA, 0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
                                         0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF};
    std::vector<Run> runs;
    unsigned cur = defaultRgb;
    std::string text;
    auto flush = [&] {
        if (!text.empty()) runs.push_back({text, cur});
        text.clear();
    };
    for (size_t i = 0; i < s.size(); ++i) {
        // '§' is U+00A7, UTF-8 C2 A7
        if (static_cast<unsigned char>(s[i]) == 0xC2 && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xA7) {
            const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i + 2])));
            int idx = -1;
            if (c >= '0' && c <= '9') idx = c - '0';
            else if (c >= 'a' && c <= 'f') idx = 10 + (c - 'a');
            if (idx >= 0 || c == 'r') {
                flush();
                cur = idx >= 0 ? kColors[idx] : defaultRgb;
            }
            i += 2;
            continue;
        }
        text.push_back(s[i]);
    }
    flush();
    return runs;
}

}  // namespace nb::lang
