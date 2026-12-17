// One notebook = one JSON file in the Notebook folder, the same shape the Java mod writes (Gson):
//   {"content":["page 1","page 2"],"location":"default.json"}
#pragma once
#include <optional>
#include <string>
#include <vector>

#include "Json.hpp"

namespace nb {

struct Book {
    std::vector<std::string> pages;  // never empty once it went through normalize()
    std::string location;            // file name, e.g. "default.json"

    // A book always has at least one page (Java replaces an empty book with {""}).
    void normalize() {
        if (pages.empty()) pages.push_back("");
    }
};

inline std::string toJson(const Book& b) {
    std::string out = "{\"content\":[";
    for (size_t i = 0; i < b.pages.size(); ++i) {
        if (i) out += ',';
        out += json::quote(b.pages[i]);
    }
    out += "],\"location\":";
    out += json::quote(b.location);
    out += '}';
    return out;
}

// Accepts files written by the Java mod (Gson) and by this one. `null` pages read as "".
// The location always comes from the file name the caller read it from, not from the JSON.
inline std::optional<Book> bookFromJson(std::string_view text, const std::string& location) {
    auto v = json::parse(text);
    if (!v || v->type != json::Value::Type::Object) return std::nullopt;
    Book b;
    b.location = location;
    if (const auto* c = v->find("content"); c && c->type == json::Value::Type::Array) {
        for (const auto& p : c->arr) b.pages.push_back(p.type == json::Value::Type::String ? p.str : "");
    } else if (const auto* c2 = v->find("content"); c2 && c2->type != json::Value::Type::Null) {
        return std::nullopt;
    }
    b.normalize();
    return b;
}

}  // namespace nb
