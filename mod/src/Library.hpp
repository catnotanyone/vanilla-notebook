// The Notebook folder: one JSON file per book (same layout as the Java mod: Notebook/<name>.json).
#pragma once
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include "Book.hpp"
#include "Utf.hpp"

namespace nb {

namespace fs = std::filesystem;

class Library {
public:
    static constexpr const char* kExt = ".json";
    static constexpr const char* kDefault = "default.json";

    explicit Library(fs::path root) : mRoot(std::move(root)) {}

    const fs::path& root() const { return mRoot; }

    // Creates the folder and default.json when they are missing (Java: Notebook.onInitialize).
    bool ensure() {
        std::error_code ec;
        fs::create_directories(mRoot, ec);
        if (ec) return false;
        if (!exists(kDefault)) return write(Book{{""}, kDefault});
        return true;
    }

    // Book file names ("default.json", ...), sorted so the list is stable (Java used the raw directory order).
    std::vector<std::string> list() const {
        std::vector<std::string> out;
        std::error_code ec;
        for (fs::directory_iterator it(mRoot, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            if (!it->is_regular_file(e2)) continue;
            const std::string name = it->path().filename().string();
            if (isBookFile(name)) out.push_back(name);
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    bool exists(const std::string& location) const {
        std::error_code ec;
        return fs::is_regular_file(mRoot / location, ec);
    }

    // Reads a book. A missing file gives a new blank book (and creates it, like Java). A damaged file is
    // kept as <name>.bak and replaced by a blank book, so a bad write can never lose the original text.
    Book read(const std::string& location) {
        std::string text;
        if (readFile(mRoot / location, text)) {
            if (auto b = bookFromJson(text, location)) return *b;
            std::error_code ec;
            fs::copy_file(mRoot / location, mRoot / (location + ".bak"), fs::copy_options::overwrite_existing, ec);
        }
        Book b{{""}, location};
        write(b);
        return b;
    }

    // Writes through a temp file + rename so a crash in the middle never leaves half a book.
    bool write(Book b) {
        b.normalize();
        const fs::path target = mRoot / b.location;
        const fs::path tmp = mRoot / (b.location + ".tmp");
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) return false;
            const std::string json = toJson(b);
            f.write(json.data(), static_cast<std::streamsize>(json.size()));
            f.flush();
            if (!f) return false;
        }
        std::error_code ec;
        fs::rename(tmp, target, ec);
        if (ec) {
            fs::remove(tmp, ec);
            return false;
        }
        return true;
    }

    // The optional "safe" place for the books, in the user's Download folder so that removing or reinstalling the mod
    // (which wipes its own folder) cannot take the notebooks with it: <shared storage>/Download/MC Notebook. The shared
    // storage root is whatever comes before "/Android/" in the mod folder's path, "/storage/emulated/0" if there is none.
    static fs::path safeFolder(const std::string& modRoot) {
        const size_t at = modRoot.find("/Android/");
        const std::string base = (at != std::string::npos && at > 0) ? modRoot.substr(0, at) : std::string("/storage/emulated/0");
        return fs::path(base) / "Download" / "MC Notebook";
    }

    // Can books be written here? Creates the folder and a throw-away file (Download needs "all files" access, which the
    // launcher may not have been given: then this is false and the caller keeps the books where they were).
    bool writable() const {
        std::error_code ec;
        fs::create_directories(mRoot, ec);
        if (ec) return false;
        const fs::path probe = mRoot / ".nb_write_test";
        {
            std::ofstream f(probe, std::ios::binary | std::ios::trunc);
            if (!f) return false;
            f << "ok";
            f.flush();
            if (!f) return false;
        }
        fs::remove(probe, ec);
        return true;
    }

    // Copies the book files that `from` has and `to` has not (never overwrites, never deletes): used when the books
    // are moved between the mod folder and the safe folder. Returns how many were copied.
    static int copyMissing(const fs::path& from, const fs::path& to) {
        std::error_code ec;
        fs::create_directories(to, ec);
        if (ec) return 0;
        int copied = 0;
        for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            if (!it->is_regular_file(e2)) continue;
            const std::string name = it->path().filename().string();
            if (!isBookFile(name) || fs::exists(to / name, e2)) continue;
            if (fs::copy_file(it->path(), to / name, fs::copy_options::none, e2) && !e2) ++copied;
        }
        return copied;
    }

    bool remove(const std::string& location) {
        std::error_code ec;
        return fs::remove(mRoot / location, ec) && !ec;
    }

    // "My Book" -> "My-Book.json" (Java: spaces become dashes). Rejects empty names and anything that
    // could leave the folder (path separators, "..", control characters).
    static std::optional<std::string> fileNameFromField(const std::string& field) {
        if (field.empty()) return std::nullopt;
        std::string name = field;
        std::replace(name.begin(), name.end(), ' ', '-');
        if (name == "." || name == "..") return std::nullopt;
        if (utf::decode(name).size() > 64) return std::nullopt;
        for (unsigned char c : name)
            if (c < 0x20 || c == 0x7F || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' ||
                c == '<' || c == '>' || c == '|')
                return std::nullopt;
        return name + kExt;
    }

    // "default.json" -> "default"
    static std::string displayName(const std::string& location) {
        const std::string ext = kExt;
        if (location.size() > ext.size() && location.compare(location.size() - ext.size(), ext.size(), ext) == 0)
            return location.substr(0, location.size() - ext.size());
        return location;
    }

private:
    static bool isBookFile(const std::string& name) {
        const std::string ext = kExt;
        return name.size() > ext.size() && name.compare(name.size() - ext.size(), ext.size(), ext) == 0;
    }
    static bool readFile(const fs::path& p, std::string& out) {
        std::ifstream f(p, std::ios::binary);
        if (!f) return false;
        std::ostringstream ss;
        ss << f.rdbuf();
        out = ss.str();
        return true;
    }

    fs::path mRoot;
};

}  // namespace nb
