// Finding and reading the game's vanilla resource pack. The pack lives inside the installed Minecraft APK
// (the same file the game maps into memory), so we read that APK as a ZIP.
#pragma once
#include <filesystem>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "Image.hpp"
#include "Zip.hpp"

namespace nb {

// /proc/self/maps text -> path of the Minecraft APK, e.g. /data/app/~~x/com.mojang.minecraftpe-y/base.apk
inline std::optional<std::string> pickGameApk(const std::string& mapsText) {
    std::istringstream in(mapsText);
    std::string line, fallback;
    while (std::getline(in, line)) {
        const size_t slash = line.find('/');
        if (slash == std::string::npos) continue;
        const std::string p = line.substr(slash);
        if (p.size() < 5 || p.compare(p.size() - 4, 4, ".apk") != 0) continue;
        if (p.find("com.mojang.minecraftpe") == std::string::npos) continue;
        if (p.size() >= 8 && p.compare(p.size() - 8, 8, "base.apk") == 0) return p;
        if (fallback.empty()) fallback = p;
    }
    if (fallback.empty()) return std::nullopt;
    return fallback;
}

inline std::string readWholeFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

struct Texture {
    Image image;
    std::optional<NineSlice> slice;  // from the .json next to the PNG, if any
};

class VanillaPack {
public:
    // Opens an APK and finds where the vanilla pack sits in it (by looking for a file every pack has).
    bool open(const std::string& apkPath) {
        if (!mZip.open(apkPath)) return false;
        for (const char* marker : {"textures/ui/book_back.png", "textures/ui/book_frame.png", "ui/book_screen.json"}) {
            const auto hits = mZip.findSuffix(std::string("resource_packs/vanilla/") + marker, 4);
            if (!hits.empty()) {
                mPrefix = hits[0].substr(0, hits[0].size() - std::string(marker).size());
                return true;
            }
        }
        return false;
    }
    const std::string& prefix() const { return mPrefix; }
    const ZipArchive& zip() const { return mZip; }

    bool has(const std::string& rel) const { return mZip.has(mPrefix + rel); }
    std::optional<std::vector<uint8_t>> read(const std::string& rel) const { return mZip.read(mPrefix + rel); }
    std::optional<std::string> readText(const std::string& rel) const {
        auto b = read(rel);
        if (!b) return std::nullopt;
        return std::string(b->begin(), b->end());
    }

    // "textures/ui/book_back" -> decoded PNG plus its 9-slice description (textures/ui/book_back.json).
    std::optional<Texture> texture(const std::string& relNoExt) const {
        auto png = read(relNoExt + ".png");
        if (!png) return std::nullopt;
        auto img = decodePng(*png);
        if (!img) return std::nullopt;
        Texture t{std::move(*img), std::nullopt};
        if (auto js = readText(relNoExt + ".json")) t.slice = parseNineSlice(*js);
        return t;
    }

private:
    ZipArchive mZip;
    std::string mPrefix;
};


// ------------------------------------------------------------------ resource packs on disk
namespace fs_ = std::filesystem;

// One resource pack folder (the folder that holds manifest.json, textures/, ui/ ...).
class PackDir {
public:
    using Remap = std::vector<std::pair<std::string, std::string>>;  // {from prefix, to prefix}
    using ReadFn = std::function<std::optional<std::vector<uint8_t>>(const std::string&)>;
    PackDir(fs_::path root, std::string label, Remap remap = {})
        : mRoot(std::move(root)), mLabel(std::move(label)), mRemap(std::move(remap)) {}
    // A source that is not a folder (the game's .brarchive files): files come from `fn`.
    PackDir(std::string label, ReadFn fn) : mLabel(std::move(label)), mFn(std::move(fn)) {}
    const std::string& label() const { return mLabel; }
    const fs_::path& root() const { return mRoot; }
    bool isReader() const { return static_cast<bool>(mFn); }
    // With a mapping, "textures/ui/x" is read from "textures/notebook/x": the notebook's own pack keeps its copy of
    // the art under its own folder, so it never replaces a vanilla texture in the game.
    std::string mapped(const std::string& rel) const {
        for (const auto& [from, to] : mRemap)
            if (!from.empty() && rel.compare(0, from.size(), from) == 0) return to + rel.substr(from.size());
        return rel;
    }
    std::optional<std::vector<uint8_t>> read(const std::string& relIn) const {
        if (mFn) return mFn(relIn);
        const std::string rel = mapped(relIn);
        std::ifstream f(mRoot / rel, std::ios::binary);
        if (!f) return std::nullopt;
        std::vector<uint8_t> out((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        return out;
    }

private:
    fs_::path mRoot;
    std::string mLabel;
    Remap mRemap;
    ReadFn mFn;
};

// Several packs in priority order (first = wins). The notebook's own pack (which carries the art) sits at the
// bottom, so a resource pack the player has switched on can re-theme the notebook.
class LayeredPack {
public:
    void add(fs_::path root, std::string label) { mLayers.emplace_back(std::move(root), std::move(label)); }
    // The notebook's own pack: its art sits in textures/notebook/ (textures/ui/ in vanilla) and its font in
    // textures/notebook/font/ (font/ in vanilla), so it never replaces a vanilla file in the game.
    void addOwn(fs_::path root, std::string label) {
        mLayers.emplace_back(std::move(root), std::move(label),
                             PackDir::Remap{{"textures/ui/", "textures/notebook/"}, {"font/", "textures/notebook/font/"}});
    }
    // A layer that reads files through a function (the game's built-in resources inside the APK).
    void addReader(std::string label, PackDir::ReadFn fn) { mLayers.emplace_back(std::move(label), std::move(fn)); }
    // Where `rel` sits as a real file in one of the folder layers (for APIs that need a path, like the sound player).
    std::optional<fs_::path> pathOf(const std::string& rel) const {
        for (const auto& l : mLayers) {
            if (l.isReader()) continue;
            std::error_code ec;
            const fs_::path p = l.root() / l.mapped(rel);
            if (fs_::is_regular_file(p, ec)) return p;
        }
        return std::nullopt;
    }
    size_t layerCount() const { return mLayers.size(); }
    const std::vector<PackDir>& layers() const { return mLayers; }

    std::optional<std::vector<uint8_t>> read(const std::string& rel, std::string* from = nullptr) const {
        for (const auto& l : mLayers)
            if (auto b = l.read(rel)) {
                if (from) *from = l.label();
                return b;
            }
        return std::nullopt;
    }

    // "textures/ui/book_back": the PNG from the highest layer that has it, and its 9-slice json from that same
    // layer (or, if that layer has none, from a lower one, since re-textured packs often ship only the PNG).
    std::optional<Texture> texture(const std::string& relNoExt, std::string* from = nullptr) const {
        for (size_t i = 0; i < mLayers.size(); ++i) {
            auto png = mLayers[i].read(relNoExt + ".png");
            if (!png) continue;
            auto img = decodePng(*png);
            if (!img) continue;
            Texture t{std::move(*img), std::nullopt};
            for (size_t j = i; j < mLayers.size() && !t.slice; ++j)
                if (auto js = mLayers[j].read(relNoExt + ".json"))
                    t.slice = parseNineSlice(std::string(js->begin(), js->end()));
            if (from) *from = mLayers[i].label();
            return t;
        }
        return std::nullopt;
    }

private:
    std::vector<PackDir> mLayers;
};

// <...>/files/mods/xyz -> <...>/files/games/com.mojang (the launcher keeps the game data in its own folder).
inline std::optional<std::string> findComMojang(const std::string& modRoot) {
    std::vector<std::string> candidates;
    const size_t at = modRoot.rfind("/files/");  // last one: the path itself may contain /files/ (Termux tmp dir)
    if (at != std::string::npos) candidates.push_back(modRoot.substr(0, at + 7) + "games/com.mojang");
    candidates.push_back("/storage/emulated/0/Android/data/org.levimc.launcher/files/games/com.mojang");
    candidates.push_back("/storage/emulated/0/games/com.mojang");
    for (const auto& c : candidates) {
        std::error_code ec;
        if (fs_::is_directory(c, ec)) return c;
    }
    return std::nullopt;
}

// Folders of the resource packs listed in minecraftpe/global_resource_packs.json, in the order of that file.
// uuid -> folder, from the manifest.json of every pack folder the launcher keeps under resource_packs/
inline std::vector<std::pair<std::string, fs_::path>> knownPacks(const fs_::path& comMojang) {
    std::vector<std::pair<std::string, fs_::path>> known;
    std::error_code ec;
    for (fs_::directory_iterator it(comMojang / "resource_packs", ec), end; !ec && it != end; it.increment(ec)) {
        std::string m = readWholeFile((it->path() / "manifest.json").string());
        if (m.compare(0, 3, "\xEF\xBB\xBF") == 0) m.erase(0, 3);
        auto mv = json::parse(m);
        if (!mv) continue;
        const auto* header = mv->find("header");
        const auto* uuid = header ? header->find("uuid") : nullptr;
        if (uuid && uuid->type == json::Value::Type::String) known.emplace_back(uuid->str, it->path());
    }
    return known;
}

// The pack ids of a global_resource_packs.json / world_resource_packs.json text, in file order.
inline std::vector<std::string> packIdsOf(std::string text) {
    std::vector<std::string> ids;
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);  // BOM
    auto list = json::parse(text);
    if (!list || list->type != json::Value::Type::Array) return ids;
    for (const auto& e : list->arr) {
        const auto* id = e.find("pack_id");
        if (id && id->type == json::Value::Type::String) ids.push_back(id->str);
    }
    return ids;
}

inline std::vector<fs_::path> activeGlobalPackDirs(const fs_::path& comMojang) {
    std::vector<fs_::path> out;
    const auto known = knownPacks(comMojang);
    for (const auto& id : packIdsOf(readWholeFile((comMojang / "minecraftpe" / "global_resource_packs.json").string())))
        for (const auto& k : known)
            if (k.first == id) {
                out.push_back(k.second);
                break;
            }
    return out;
}

// The world the player has had open since `notBefore` (the game start), the one touched last: its LevelDB files
// (db/LOG, db/CURRENT) are written when a world is opened and level.dat when it is saved. Nothing if no world was
// touched since then (the player is on a server, or in menus).
inline std::optional<fs_::path> currentWorldDir(const fs_::path& comMojang, fs_::file_time_type notBefore) {
    std::error_code ec;
    std::optional<fs_::path> best;
    fs_::file_time_type bestTime = notBefore;
    for (fs_::directory_iterator it(comMojang / "minecraftWorlds", ec), end; !ec && it != end; it.increment(ec)) {
        fs_::file_time_type t = fs_::file_time_type::min();
        for (const char* f : {"db/LOG", "db/CURRENT", "level.dat"}) {
            std::error_code e2;
            const auto ft = fs_::last_write_time(it->path() / f, e2);
            if (!e2 && ft > t) t = ft;
        }
        if (t > bestTime) {
            bestTime = t;
            best = it->path();
        }
    }
    return best;
}

struct ActivePacks {
    std::vector<fs_::path> dirs;  // highest priority first: the current world's packs, then the global ones
    std::string world;            // folder name of the world used, if any
};

inline ActivePacks activePacks(const fs_::path& comMojang, fs_::file_time_type worldNotBefore) {
    ActivePacks out;
    const auto known = knownPacks(comMojang);
    auto add = [&](const std::string& id) {
        for (const auto& k : known)
            if (k.first == id) {
                if (std::find(out.dirs.begin(), out.dirs.end(), k.second) == out.dirs.end()) out.dirs.push_back(k.second);
                return;
            }
    };
    if (const auto world = currentWorldDir(comMojang, worldNotBefore)) {
        out.world = world->filename().string();
        for (const auto& id : packIdsOf(readWholeFile((*world / "world_resource_packs.json").string()))) add(id);
    }
    for (const auto& id : packIdsOf(readWholeFile((comMojang / "minecraftpe" / "global_resource_packs.json").string()))) add(id);
    return out;
}

// "key:value" lines of the game's options.txt: the value of `key` as a number.
inline std::optional<float> optionFloat(const std::string& optionsText, const std::string& key) {
    std::istringstream in(optionsText);
    std::string line;
    while (std::getline(in, line)) {
        if (line.compare(0, key.size() + 1, key + ":") != 0) continue;
        char* end = nullptr;
        const float v = std::strtof(line.c_str() + key.size() + 1, &end);
        if (end != line.c_str() + key.size() + 1) return v;
    }
    return std::nullopt;
}

}  // namespace nb
