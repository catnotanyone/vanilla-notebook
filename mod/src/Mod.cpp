// Vanilla Notebook for Bedrock (Android, LeviLauncher preloader). Port of the Fabric mod "Minecraft-Vanilla-Notebook"
// by Juniper (MIT). No game hooks and no signatures: everything goes through the preloader's public API.
//
// v0.5.0 draws the vanilla two-page book (BookUi.hpp) with the game's own book art and bitmap font, both read from
// the notebook's resource pack (and any pack above it), with touch and keyboard text editing (see HANDOFF.md).
// No menu buttons and no game hooks for now: the notebook opens from the on-screen button and the key.
#include <android/log.h>
#include <jni.h>

#include <array>
#include <atomic>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "BitmapFont.hpp"
#include "BrArchive.hpp"
#include "Fsb5.hpp"
#include "BookUi.hpp"
#include "ButtonIcon.hpp"
#include "Json.hpp"
#include "KeyboardMode.hpp"
#include "LauncherOverlay.hpp"
#include "SoundPlayer.hpp"
#include "UiThread.hpp"
#include "Lang.hpp"
#include "Library.hpp"
#include "Notebook.hpp"
#include "ResProbe.hpp"
#include "Resources.hpp"
#include "pl/Input.hpp"
#include "pl/ModMenu.hpp"

#define NB_VERSION "0.10.1"
#define NB_EXPORT extern "C" __attribute__((visibility("default")))
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "Notebook", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "Notebook", __VA_ARGS__)

extern "C" {
// Preloader's C lifecycle ABI (src/pl/legacy/LegacyMod.h).
typedef struct PLModInfo {
    uint32_t size;
    const char* mod_id;
    const char* display_name;
    const char* author;
    const char* version;
    const char* entry_path;
    const char* entry_file_name;
    const char* library_path;
    const char* icon_path;
    const char* manifest_path;
    const char* mod_root_path;
} PLModInfo;
}

namespace {

constexpr const char* kModuleId = "notebook.main";
constexpr const char* kButtonId = "notebook.open";
constexpr int kKeySemicolon = 74;  // AKEYCODE_SEMICOLON, the Java mod's default key

// ------------------------------------------------------------------ settings
struct Config {
    bool showButton = true;
    bool safeFolder = false;  // books in Download/MC Notebook instead of the mod folder (default: the mod folder)
    int openKey = kKeySemicolon;
};

Config g_cfg;
std::string g_modRoot;
std::unique_ptr<nb::Library> g_lib;
std::unique_ptr<nb::Notebook> g_nb;
std::mutex g_mu;  // overlay, key and touch callbacks arrive on different threads
bool g_open = false;
bool g_buttonRegistered = false;
std::atomic<bool> g_enabled{false};
JavaVM* g_vm = nullptr;

std::string configPath() { return g_modRoot + "/config.json"; }

void loadConfig() {
    std::ifstream f(configPath());
    if (!f) return;
    std::stringstream ss;
    ss << f.rdbuf();
    auto v = nb::json::parse(ss.str());
    if (!v || v->type != nb::json::Value::Type::Object) return;
    if (const auto* b = v->find("showButton"); b && b->type == nb::json::Value::Type::Bool) g_cfg.showButton = b->b;
    if (const auto* b = v->find("safeFolder"); b && b->type == nb::json::Value::Type::Bool) g_cfg.safeFolder = b->b;
    if (const auto* k = v->find("openKey"); k && k->type == nb::json::Value::Type::Number)
        g_cfg.openKey = static_cast<int>(k->num);
}

void saveConfig() {
    std::ofstream f(configPath(), std::ios::trunc);
    if (!f) return;
    f << "{\"showButton\":" << (g_cfg.showButton ? "true" : "false") << ",\"safeFolder\":" << (g_cfg.safeFolder ? "true" : "false")
      << ",\"openKey\":" << g_cfg.openKey << "}\n";
}

// ------------------------------------------------------------------ placeholder panel (replaced by the book screen)
namespace pm = pl::modmenu;

void clearOverlay() { pm::submitDrawCommands(kModuleId, std::span<const pm::DrawCommand>{}); }

pm::DrawCommand rect(float x, float y, float w, float h, uint32_t argb) {
    pm::DrawCommand c;
    c.type = pm::DrawCommandType::RectFilled;
    c.x = x; c.y = y; c.w = w; c.h = h; c.color = argb;
    return c;
}
pm::DrawCommand image(const std::string& id, float x, float y, float w, float h) {
    pm::DrawCommand c;
    c.type = pm::DrawCommandType::Image;
    c.x = x; c.y = y; c.w = w; c.h = h; c.imageId = id;
    c.color = 0xFFFFFFFF;  // the overlay's paint takes its alpha from the command colour: 0 would hide the image
    return c;
}

// ------------------------------------------------------------------ book art and font
// The art and the font are plain files of the notebook's own resource pack (textures/notebook/..., installed by the
// launcher into games/com.mojang/resource_packs). The resource packs the player switched on (global_resource_packs.json,
// in that order) are asked first for the vanilla path (textures/ui/book_back, font/default8), so a re-textured pack
// re-themes the notebook; the pack folder inside the mod folder is the last resort.
constexpr const char* kOwnPackUuid = "5ed1630f-f276-43a2-ac59-c5ba90c25e54";
nb::LayeredPack g_art;
nb::BitmapFont g_font;
bool g_packTried = false;
std::string g_artNote = "art: not loaded";
std::map<std::string, std::pair<int, int>> g_images;  // image ids registered so far -> size (the overlay cannot re-register an id)
std::set<std::string> g_imageFailed;                  // ids that failed once: not retried every frame
std::unique_ptr<nb::BookUi> g_ui;                     // after g_nb and g_font: destroyed before them

// art_layers.txt in the mod folder: which layers were searched and where each file came from (for bug reports).
void writeArtReport(const std::string& layers, const nb::ApkArchives* apk) {
    std::ofstream f(g_modRoot + "/art_layers.txt");
    if (!f) return;
    f << "Vanilla Notebook " << NB_VERSION << " art layers\n" << "layers: " << layers << "mod folder\n" << g_artNote << "\n\n";
    for (const char* tex : {"textures/ui/book_back", "textures/ui/book_spine", "textures/ui/book_pageedge_left", "textures/ui/book_pagecrease_left",
                            "textures/ui/book_texteditbox_hover", "textures/ui/button_borderless_light", "textures/ui/edit_box_indent",
                            "textures/ui/close_button_default", "textures/ui/book_edit_default", "textures/ui/nb_arrow_up_default"}) {
        std::string from = "NOT FOUND";
        g_art.texture(tex, &from);
        f << tex << " <- " << from << '\n';
    }
    std::string from = "NOT FOUND";
    g_art.read("font/default8.png", &from);
    f << "font/default8.png <- " << from << '\n';
    for (const char* page : {"font/glyph_00.png", "font/glyph_01.png", "font/glyph_04.png"}) {  // Latin-1, Latin Extended, Cyrillic
        from = "NOT FOUND";
        g_art.read(page, &from);
        f << page << " <- " << from << '\n';
    }
    if (apk) {
        f << "\nvanilla pack archives (" << apk->archiveCount() << "):\n";
        for (size_t i = 0; i < apk->archiveCount() && i < 200; ++i)
            f << "  " << apk->dirOf(i) << "  (" << apk->archive(i).entryCount() << " entries)\n";
    }
}

// packs_state.txt in the mod folder: what the launcher keeps on disk and which packs were taken as active. Written each
// time the set of active packs changes; it is how we find out where server / world packs end up and whether the guess
// about the current world is right.
void writePacksState(const std::filesystem::path& mojang, const nb::ActivePacks& active) {
    namespace fs = std::filesystem;
    std::ofstream f(g_modRoot + "/packs_state.txt");
    if (!f) return;
    const auto now = fs::file_time_type::clock::now();
    auto age = [&](const fs::path& p) -> std::string {
        std::error_code ec;
        const auto t = fs::last_write_time(p, ec);
        if (ec) return "?";
        return std::to_string(std::chrono::duration_cast<std::chrono::minutes>(now - t).count()) + " min ago";
    };
    f << "Vanilla Notebook " << NB_VERSION << " pack state\nactive (highest priority first)";
    if (!active.world.empty()) f << ", world " << active.world;
    f << ":\n";
    for (const auto& d : active.dirs) f << "  " << d.filename().string() << '\n';
    f << "\ncom.mojang: " << mojang.string() << '\n';
    std::error_code ec;
    for (fs::directory_iterator it(mojang, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        f << "  " << it->path().filename().string() << (fs::is_directory(it->path(), e2) ? "/" : "") << "  (" << age(it->path()) << ")\n";
    }
    f << "\nminecraftpe/:\n";
    for (fs::directory_iterator it(mojang / "minecraftpe", ec), end; !ec && it != end; it.increment(ec))
        f << "  " << it->path().filename().string() << "  (" << age(it->path()) << ")\n";
    // every folder with a manifest.json below these roots, with its pack name: where would a server pack be?
    for (const char* root : {"resource_packs", "development_resource_packs", "premium_cache", "minecraftpe/resource_packs"}) {
        f << '\n' << root << "/:\n";
        for (fs::directory_iterator it(mojang / root, ec), end; !ec && it != end; it.increment(ec)) {
            std::string name = "?";
            const std::string m = nb::readWholeFile((it->path() / "manifest.json").string());
            const size_t at = m.find("\"name\"");
            if (at != std::string::npos) {
                const size_t q1 = m.find('"', m.find(':', at) + 1), q2 = m.find('"', q1 + 1);
                if (q1 != std::string::npos && q2 != std::string::npos) name = m.substr(q1 + 1, q2 - q1 - 1);
            }
            f << "  " << it->path().filename().string() << "  [" << name << "]  (" << age(it->path()) << ")\n";
        }
    }
}

std::shared_ptr<nb::ApkArchives> g_apk;  // the game's own resources, opened once
bool g_apkTried = false;
std::string g_layerKey;                  // which packs the current layers were built from
int g_layerGen = 0;                      // part of every image id: new layers draw new images
std::filesystem::file_time_type g_startTime = std::filesystem::file_time_type::min();  // when the mod loaded (the game started)

// Builds the layers the notebook reads its art and font from: the active packs (the current world's, then the global
// ones), the game's own resources, our own copy. Called whenever the notebook opens: the packs that are active change
// with the world, and it costs a few small file reads when nothing changed.
void refreshLayers() {  // g_mu held
    const auto mojang = nb::findComMojang(g_modRoot);
    nb::ActivePacks active;
    if (mojang) active = nb::activePacks(*mojang, g_startTime);
    std::string key = active.world + "|";
    for (const auto& d : active.dirs) key += d.string() + "|";
    if (g_packTried && key == g_layerKey) return;
    g_packTried = true;
    g_layerKey = key;
    ++g_layerGen;
    g_art = nb::LayeredPack();
    g_images.clear();
    g_imageFailed.clear();
    std::string layers;
    if (mojang) {
        for (const auto& dir : active.dirs) {
            const std::string name = dir.filename().string();
            if (name.find(kOwnPackUuid) != std::string::npos) g_art.addOwn(dir, name);
            else g_art.add(dir, name);
            layers += name + ", ";
        }
        writePacksState(*mojang, active);
    } else {
        LOGW("art: game data folder not found");
    }
    // The game's own resources (loose files and .brarchive files inside the APK) come after the player's packs and
    // before our copy of the art, so the notebook is drawn from the game's real files and our copy is only a fallback.
    if (!g_apkTried) {
        g_apkTried = true;
        auto apk = std::make_shared<nb::ApkArchives>();
        const auto apkPath = nb::pickGameApk(nb::readWholeFile("/proc/self/maps"));
        if (apkPath && apk->open(*apkPath, "assets/assets/resource_packs/vanilla/")) g_apk = apk;
    }
    if (g_apk) {
        auto apk = g_apk;
        g_art.addReader("game archives", [apk](const std::string& rel) { return apk->read(rel); });
        layers += "game archives (" + std::to_string(g_apk->archiveCount()) + "), ";
    }
    g_art.addOwn(std::filesystem::path(g_modRoot) / "resources" / "minecraft_resource_packs" / "notebook", "mod folder");
    LOGI("art: layers = %smod folder", layers.c_str());
    std::string artFrom = "none", fontFrom = "none";
    const bool artOk = g_art.texture("textures/ui/book_back", &artFrom).has_value();
    if (const auto sheet = g_art.read("font/default8.png", &fontFrom))
        if (const auto img = nb::decodePng(*sheet)) g_font.load(*img);
    // characters outside the sheet (accents beyond the 57 on it, other scripts) come from the game's glyph pages, read
    // through the same layers; setting the loader also forgets pages cut from the previous layer stack
    g_font.setPageLoader([](int page) -> std::optional<nb::Image> {
        char name[32];
        std::snprintf(name, sizeof name, "font/glyph_%02X.png", page);
        const auto data = g_art.read(name);
        if (!data) return std::nullopt;
        return nb::decodePng(*data);
    });
    g_artNote = std::string("art: ") + (artOk ? artFrom : "NOT found") + ", font: " + (g_font.ok() ? fontFrom : "NOT found");
    LOGI("%s", g_artNote.c_str());
    writeArtReport(layers, g_apk.get());
}
void loadPackOnce() { refreshLayers(); }

// Registers a texture once and returns its image id ("" on failure). With w,h > 0 and a 9-slice description the
// texture is 9-sliced to w x h pixels; otherwise it is scaled up by `scale`.
std::string imageFor(const std::string& tex, int scale, int w = 0, int h = 0) {
    const std::string id = "nb" + std::to_string(g_layerGen) + ":" + tex + ":" + std::to_string(scale) + ":" + std::to_string(w) + "x" + std::to_string(h);
    if (g_images.count(id)) return id;
    if (g_imageFailed.count(id)) return "";
    auto t = g_art.texture(tex);
    if (!t) { LOGW("art: texture %s not found", tex.c_str()); g_imageFailed.insert(id); return ""; }
    nb::Image img = (w > 0 && h > 0 && t->slice) ? nb::nineSlice(t->image, t->slice->b, scale, w, h)
                                                 : nb::scaleInt(t->image, scale);
    img = nb::premultiplied(std::move(img));
    if (!pm::registerImage(id, std::span<const unsigned char>(img.rgba.data(), img.rgba.size()), img.w, img.h)) {
        LOGW("art: registerImage failed for %s", id.c_str());
        g_imageFailed.insert(id);
        return "";
    }
    g_images[id] = {img.w, img.h};
    return id;
}

// One tinted glyph of the bitmap font, registered once per (character, colour, scale).
std::string glyphImage(char32_t cp, uint32_t color, int scale) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "nb%d:g:%u:%d:%08x", g_layerGen, static_cast<unsigned>(cp), scale, color);
    const std::string id = buf;
    if (g_images.count(id)) return id;
    if (g_imageFailed.count(id)) return "";
    nb::Image img = g_font.glyph(cp, color, scale);
    if (img.empty()) return "";  // a space
    img = nb::premultiplied(std::move(img));
    if (!pm::registerImage(id, std::span<const unsigned char>(img.rgba.data(), img.rgba.size()), img.w, img.h)) {
        g_imageFailed.insert(id);
        return "";
    }
    g_images[id] = {img.w, img.h};
    return id;
}

// Draws the notebook screen from the BookUi operations.
void drawNotebook() {  // g_mu held
    if (!g_ui) return;
    const pm::HudSurfaceSize sz = pm::getHudSurfaceSize();
    if (!(sz.width > 0.0f) || !(sz.height > 0.0f)) return;
    g_ui->layout(sz.width, sz.height);
    const int s = g_ui->scale();
    std::vector<pm::DrawCommand> cmds;
    for (const nb::UiOp& op : g_ui->draw()) {
        switch (op.kind) {
            case nb::UiOp::Kind::Fill:
                cmds.push_back(rect(op.x, op.y, op.w, op.h, op.color));
                break;
            case nb::UiOp::Kind::Image: {
                const std::string id =
                    op.sliced ? imageFor(op.tex, s, static_cast<int>(std::lround(op.w)), static_cast<int>(std::lround(op.h)))
                              : imageFor(op.tex, s);
                if (!id.empty()) {
                    const auto size = g_images[id];
                    // Sliced images fill the box; the others keep their own size, centred in it.
                    const float w = op.sliced ? op.w : static_cast<float>(size.first);
                    const float h = op.sliced ? op.h : static_cast<float>(size.second);
                    cmds.push_back(image(id, op.x + (op.w - w) / 2.0f, op.y + (op.h - h) / 2.0f, w, h));
                } else if (op.tex == "textures/ui/book_back") {
                    cmds.push_back(rect(op.x, op.y, op.w, op.h, 0xFFE8D9B0));  // art missing: a flat page
                }
                break;
            }
            case nb::UiOp::Kind::Text: {
                float pen = op.x;
                for (char32_t cp : nb::utf::decode(op.text)) {
                    const std::string id = glyphImage(cp, op.color, s);
                    if (!id.empty()) {
                        const auto size = g_images[id];
                        cmds.push_back(image(id, pen, op.y, static_cast<float>(size.first), static_cast<float>(size.second)));
                    }
                    pen += static_cast<float>(g_font.advance(cp) * s);
                }
                break;
            }
        }
    }
    pm::submitDrawCommands(kModuleId, std::span<const pm::DrawCommand>(cmds));
}

nb::sound::Player g_sound;
bool g_soundsTried = false;
std::map<std::string, std::vector<std::string>> g_soundVariants;  // "flip" -> {"open_flip1", "open_flip2", ...}
std::string g_soundReport = "sounds: not loaded";

// The notebook's sounds are the game's own: the book sounds (sounds/item/book/*.fsb) and the UI click
// (sounds/random/click.fsb) are read from the installed game, decoded (Fsb5.hpp) and written as WAV files into
// <mod folder>/sound_cache, which Android's SoundPool can load (SoundPlayer.hpp). If a sound cannot be found or decoded,
// our own synthesised one (sounds/notebook/<name>.wav in the resource pack, tools/sounds/make_sounds.py) takes its place.
void loadSoundsOnce() {  // g_mu held
    if (g_soundsTried) return;
    g_soundsTried = true;
    loadPackOnce();
    struct Official { const char* name; const char* rel; };
    static const Official kOfficial[] = {
        {"open_flip1", "sounds/item/book/open_flip1.fsb"}, {"open_flip2", "sounds/item/book/open_flip2.fsb"},
        {"open_flip3", "sounds/item/book/open_flip3.fsb"}, {"close_put1", "sounds/item/book/close_put1.fsb"},
        {"close_put2", "sounds/item/book/close_put2.fsb"}, {"click", "sounds/random/click.fsb"}};
    static const std::map<std::string, std::vector<std::string>> kLogical = {
        {"open", {"open_flip1", "open_flip2", "open_flip3"}}, {"flip", {"open_flip1", "open_flip2", "open_flip3"}},
        {"close", {"close_put1", "close_put2"}}, {"click", {"click"}}};
    const std::filesystem::path cache = std::filesystem::path(g_modRoot) / "sound_cache";
    std::error_code ec;
    std::filesystem::create_directories(cache, ec);
    std::vector<std::pair<std::string, std::string>> files;
    std::set<std::string> have;
    std::string report = "sounds:";
    for (const Official& o : kOfficial) {
        const auto bytes = g_art.read(o.rel);
        if (!bytes) { report += std::string(" ") + o.name + "=missing"; continue; }
        const auto pcm = nb::decodeFsb5(*bytes);
        if (!pcm) { report += std::string(" ") + o.name + "=undecodable"; continue; }
        const auto wav = nb::toWav(*pcm);
        const std::filesystem::path out = cache / (std::string(o.name) + ".wav");
        if (!std::filesystem::exists(out, ec) || std::filesystem::file_size(out, ec) != wav.size()) {
            std::ofstream f(out, std::ios::binary | std::ios::trunc);
            f.write(reinterpret_cast<const char*>(wav.data()), static_cast<std::streamsize>(wav.size()));
            if (!f) { report += std::string(" ") + o.name + "=unwritable"; continue; }
        }
        files.emplace_back(o.name, out.string());
        have.insert(o.name);
        report += std::string(" ") + o.name + "=official";
    }
    g_soundVariants.clear();
    for (const auto& [logical, names] : kLogical) {
        for (const auto& n : names)
            if (have.count(n)) g_soundVariants[logical].push_back(n);
        if (!g_soundVariants[logical].empty()) continue;
        const std::string own = "own_" + logical;  // fall back to our synthesised sound
        if (const auto path = g_art.pathOf("sounds/notebook/" + logical + ".wav")) {
            files.emplace_back(own, path->string());
            g_soundVariants[logical].push_back(own);
            report += " " + logical + "=own";
        } else {
            g_soundVariants.erase(logical);
        }
    }
    const std::string r = files.empty() ? "no sound files found" : g_sound.load(g_vm, files);
    g_soundReport = report + " -> " + r;
    LOGI("%s", g_soundReport.c_str());
    { std::ofstream f(g_modRoot + "/art_layers.txt", std::ios::app); f << "\n" << g_soundReport << "\n"; }
}

// The game's own "Sound" volume (options.txt: audio_sound, 0..1) scales ours; if the file or key is missing the
// notebook plays at full volume. SoundPool otherwise follows the phone's media volume only.
float g_soundScale = 1.0f;
void refreshSoundVolume() {
    float scale = 1.0f;
    if (const auto mojang = nb::findComMojang(g_modRoot))
        if (const auto v = nb::optionFloat(nb::readWholeFile((std::filesystem::path(*mojang) / "minecraftpe" / "options.txt").string()), "audio_sound"))
            scale = std::max(0.0f, std::min(1.0f, *v));
    g_soundScale = scale;
}

// Plays the logical sound ("open", "flip", "close", "click"): one of its variants, picked at random, a little detuned.
void playSound(const char* logical) {  // g_mu held
    if (!g_sound.loaded()) return;
    const auto it = g_soundVariants.find(logical);
    if (it == g_soundVariants.end() || it->second.empty()) return;
    static std::mt19937 rng{std::random_device{}()};
    const std::string& name = it->second[rng() % it->second.size()];
    const float rate = 0.96f + static_cast<float>(rng() % 9) * 0.01f;  // 0.96 .. 1.04
    const float volume = std::string(logical) == "click" ? 0.8f : std::string(logical) == "close" ? 0.9f : 1.0f;
    const std::string r = g_sound.play(name, volume * g_soundScale, rate);
    if (r != "ok" && r != "not ready") LOGW("sound %s: %s", name.c_str(), r.c_str());
}

bool g_keyboardMultiline = false;  // the launcher's text field currently takes line breaks (see showKeyboardFor)

// One small worker thread (started in PLMod_Enable, joined in PLMod_Disable). It sleeps on a condition variable and
// wakes only when something happened (the book opened or closed, the on-screen button was switched on or off, the mod
// was enabled), plus every half second while the book is open (cursor blink, and the on-screen button is kept hidden
// against the launcher re-creating it) and once, a second after a change, to catch a late re-creation. With the book
// closed and nothing changing it does not wake at all.
std::thread g_worker;
std::atomic<bool> g_workerRun{false};
std::mutex g_workerMu;
std::condition_variable g_workerCv;
bool g_workerWake = true;  // guarded by g_workerMu: something changed, look at it now
void wakeWorker() {
    {
        std::lock_guard lock(g_workerMu);
        g_workerWake = true;
    }
    g_workerCv.notify_one();
}
void registerButton();    // defined below
void unregisterButton();  // defined below
void drawNotebook();      // defined above

// Opens the folder the books live in: the mod folder (default) or, with the "safe folder" setting, Download/MC Notebook.
// `migrate` is true when the setting has just been changed: books that exist only in the folder being left are then
// copied over (nothing is overwritten or deleted, so switching back and forth never loses a book). When the safe folder
// cannot be written the books stay in the mod folder for this session.
void openLibrary(bool migrate) {  // g_mu held or single-threaded setup
    namespace fs = std::filesystem;
    const fs::path modDir = fs::path(g_modRoot) / "Notebook";
    const fs::path safe = nb::Library::safeFolder(g_modRoot);
    fs::path root = modDir;
    if (g_cfg.safeFolder) {
        if (nb::Library(safe).writable()) {
            if (migrate) LOGI("books: %d copied to %s", nb::Library::copyMissing(modDir, safe), safe.string().c_str());
            root = safe;
        } else {
            LOGW("books: %s cannot be written (does the launcher have all-files access?), the books stay in the mod folder", safe.string().c_str());
        }
    } else if (migrate) {
        std::error_code ec;
        if (fs::is_directory(safe, ec)) LOGI("books: %d copied back from %s", nb::Library::copyMissing(safe, modDir), safe.string().c_str());
    }
    g_lib = std::make_unique<nb::Library>(root);
    if (!g_lib->ensure()) LOGW("could not create the Notebook folder");
    g_nb = std::make_unique<nb::Notebook>(*g_lib);
}

void setOpen(bool open) {  // g_mu held
    if (open == g_open || !g_nb) return;
    g_open = open;
    if (open) {
        refreshLayers();
        if (!g_ui) g_ui = std::make_unique<nb::BookUi>(*g_nb, g_font);
        refreshSoundVolume();
        g_nb->open();
        g_ui->reset();
        drawNotebook();
        playSound("open");
    } else {
        g_nb->close();
        if (g_keyboardMultiline) {  // give the launcher's field its own single-line setup back
            nb::keyboard::configure(g_vm, false);
            g_keyboardMultiline = false;
        }
        pl::input::hideKeyboard();
        clearOverlay();
        playSound("close");
    }
    wakeWorker();
    LOGI("notebook %s", open ? "opened" : "closed");
}

void toggleOpen() {
    if (!g_enabled.load(std::memory_order_acquire)) return;
    std::lock_guard lock(g_mu);
    setOpen(!g_open);
}


// ------------------------------------------------------------------ debug log
// An empty file called `debug_events` in the mod folder turns on logging of key and text events to events.txt
// (the first few hundred), to see what the keyboard sends.
bool g_eventLog = false;
std::mutex g_logMu;

void logKeyEvent(const pl::input::KeyEvent& e) {
    std::lock_guard lock(g_logMu);
    static int logged = 0;
    if (logged++ >= 300) return;
    std::ofstream f(g_modRoot + "/events.txt", std::ios::app);
    f << "KEY code=" << e.keyCode << " unicode=" << e.unicodeChar << " down=" << (e.isKeyDown ? 1 : 0)
      << " openKey=" << g_cfg.openKey << '\n';
}

void logTextEvent(const std::string& text) {
    std::lock_guard lock(g_logMu);
    static int logged = 0;
    if (logged++ >= 300) return;
    std::ofstream f(g_modRoot + "/events.txt", std::ios::app);
    f << "TEXT bytes=" << text.size() << " hex=";
    char hex[4];
    for (unsigned char c : text) { std::snprintf(hex, sizeof hex, "%02x", c); f << hex; }
    f << '\n';
}

// ------------------------------------------------------------------ input
constexpr int kActionDown = 0, kActionUp = 1, kActionMove = 2, kActionCancel = 3, kActionPointerDown = 5, kActionPointerUp = 6;
bool g_consumed[32] = {};

// Shows the soft keyboard for a page (line breaks allowed) or for the name field (single line). The launcher's field
// is single-line; KeyboardMode.hpp switches it right after it is shown (see there). Best effort.
void showKeyboardFor(bool multiline) {
    pl::input::showKeyboard();
    const std::string result = nb::keyboard::configure(g_vm, multiline);
    g_keyboardMultiline = multiline && result == "ok";
    if (g_eventLog) {
        std::lock_guard lock(g_logMu);
        std::ofstream f(g_modRoot + "/events.txt", std::ios::app);
        f << "KEYBOARD multiline=" << (multiline ? 1 : 0) << " -> " << result << '\n';
    }
    if (result != "ok") LOGW("keyboard: %s", result.c_str());
}

// What the screen asked for after an input: redraw, soft keyboard, close.
void applyOutcome(const nb::BookUi::Outcome& o) {  // g_mu held
    if (o.sound) playSound(o.sound == nb::BookUi::kSoundFlip ? "flip" : "click");
    if (o.keyboard > 0) showKeyboardFor(o.multiline);
    else if (o.keyboard < 0) pl::input::hideKeyboard();
    if (o.close) setOpen(false);
    else if (o.redraw) drawNotebook();
}

// While the notebook is open it owns the touch screen: nothing reaches the game.
bool onTouch(const pl::input::TouchEvent& e) {
    std::lock_guard lock(g_mu);
    const int id = e.pointerId;
    const bool valid = id >= 0 && id < 32;
    const bool tracked = valid && g_consumed[id];
    const bool end = e.action == kActionUp || e.action == kActionPointerUp || e.action == kActionCancel;
    if (end) {
        if (!tracked) return false;  // a finger that went down earlier lifts normally
        g_consumed[id] = false;
        if (g_open && g_ui)
            applyOutcome(g_ui->touch(e.action == kActionCancel ? nb::BookUi::TouchKind::Cancel : nb::BookUi::TouchKind::Up, e.x, e.y));
        return true;
    }
    if (!g_open || !g_ui) return tracked;
    if (e.action == kActionDown || e.action == kActionPointerDown) {
        if (valid) g_consumed[id] = true;
        applyOutcome(g_ui->touch(nb::BookUi::TouchKind::Down, e.x, e.y));
    } else if (e.action == kActionMove) {
        applyOutcome(g_ui->touch(nb::BookUi::TouchKind::Move, e.x, e.y));
    }
    return true;
}

// Editing keys (backspace, arrows, enter, back) go to the screen; the game never sees keys while the notebook is
// open, except the system ones (volume, power, home, app switch). Typed characters arrive as text, below.
bool onKey(const pl::input::KeyEvent& e) {
    if (g_eventLog) logKeyEvent(e);
    std::lock_guard lock(g_mu);
    if (!g_open || !g_ui) return false;
    if (const auto k = nb::BookUi::keyFromAndroid(e.keyCode)) {
        if (e.isKeyDown) applyOutcome(g_ui->key(*k));
        return true;
    }
    switch (e.keyCode) {
        case 3: case 24: case 25: case 26: case 164: case 187: return false;
        default: return true;
    }
}

bool onText(const pl::input::TextInputEvent& e) {
    if (g_eventLog) logTextEvent(e.text);
    std::lock_guard lock(g_mu);
    if (!g_open || !g_ui) return false;
    applyOutcome(g_ui->text(e.text));
    return true;
}

// ------------------------------------------------------------------ Mod Menu: module, keybind, on-screen button
void registerButton() {  // g_mu held or single-threaded setup
    if (g_buttonRegistered) return;
    // Look copied from BedrockTools' zoom button: the SVG is the whole button (transparent style colours), Accent preset,
    // the pressed SVG while it is held. No label: with one ("Notes") the launcher made the view as wide as the text
    // (v0.10.0 showed a stretched rectangle); sizeScale(1, 1) is the square size BedrockTools' freelook button asks for.
    g_buttonRegistered = pm::ButtonBuilder(kButtonId, "Notebook")
                             .moduleId(kModuleId)
                             .behavior(pm::ButtonBehavior::Click)
                             .defaultVisible(true)
                             .stylePreset(pm::ButtonStylePreset::Accent)
                             .styleColors(0x00000001, 0x00000001, 0x00000001)
                             .sizeScale(1.0f, 1.0f)
                             .svgIcon(nb::icon::normal())
                             .activeSvgIcon(nb::icon::pressed())
                             .onEvent([](std::string_view, pm::ButtonEvent ev, float) {
                                 if (ev == pm::ButtonEvent::Click) toggleOpen();
                             })
                             .registerButton();
    if (!g_buttonRegistered) LOGW("on-screen button registration failed");
    else wakeWorker();  // the worker (re)creates the launcher's view of it
}

void unregisterButton() {
    if (!g_buttonRegistered) return;
    pm::unregisterButton(kButtonId);
    g_buttonRegistered = false;
    wakeWorker();  // the launcher keeps the old overlay view until told otherwise: the worker removes it
}

void workerMain() {
    {  // load the sounds early, off the UI thread, so the first "open" is already ready
        std::lock_guard lock(g_mu);
        loadSoundsOnce();
    }
    using namespace std::chrono_literals;
    bool uiOk = false;
    int followUps = 0;  // re-applies still due after the last change, while the book is closed
    for (;;) {
        // how long to sleep: not at all if work is waiting, 500 ms while the book is open, 1 s while the ui thread
        // bridge still has to be set up or a follow-up is due, otherwise until woken
        bool open;
        {
            std::lock_guard lock(g_mu);
            open = g_open;
        }
        std::unique_lock lk(g_workerMu);
        if (!g_workerWake) {
            if (open) g_workerCv.wait_for(lk, 500ms, [] { return g_workerWake || !g_workerRun.load(); });
            else if (!uiOk || followUps > 0) g_workerCv.wait_for(lk, 1s, [] { return g_workerWake || !g_workerRun.load(); });
            else g_workerCv.wait(lk, [] { return g_workerWake || !g_workerRun.load(); });
        }
        const bool woken = g_workerWake;
        g_workerWake = false;
        lk.unlock();
        if (!g_workerRun.load()) return;
        if (woken) followUps = 3;  // the launcher also creates / re-creates views by itself shortly after a change
        if (!uiOk) {  // the bridge needs the activity, which may not exist yet when the mod starts
            const std::string r = nb::jni::UiThread::instance().init(g_vm);
            uiOk = r == "ok";
            if (!uiOk) LOGW("ui thread bridge: %s", r.c_str());
        }
        bool want, editing;
        {
            std::lock_guard lock(g_mu);
            if (!g_enabled.load()) continue;
            want = !g_open && g_cfg.showButton;
            editing = g_open && g_ui && g_ui->focus() != nb::BookUi::Focus::None;
            if (editing && !woken) {  // the blink tick
                g_ui->toggleCaret();
                drawNotebook();
            }
        }
        // The launcher's overlay view of our on-screen button: hidden while the book is open, shown otherwise. Applying is
        // cheap (a map lookup; the launcher is only touched when the wanted state differs). See LauncherOverlay.hpp.
        if (uiOk && (woken || open || followUps > 0)) {
            if (!open && followUps > 0 && !woken) --followUps;
            nb::jni::UiThread::instance().post([want] {
                JNIEnv* e = nb::jni::env(g_vm);
                if (!e) return;
                static std::string last;
                const std::string r = nb::launcher::apply(e, kModuleId, kButtonId, want);
                if (r != "ok" && r != last) LOGW("button overlay: %s", r.c_str());
                last = r;
                static std::string lastExtras;
                const std::string x = nb::launcher::extrasStatus();
                if (!x.empty() && x != lastExtras) {
                    lastExtras = x;
                    if (x == "ok") LOGI("button overlay: position + padding handling on");
                    else LOGW("button overlay: position + padding handling off (%s), the button still works", x.c_str());
                }
            });
        }
    }
}

void registerModMenu() {
    const bool ok =
        pm::ModuleBuilder(kModuleId, "Vanilla Notebook")
            .description("Notebook with pages and several books, like the Java mod. Open it with the key or the on-screen button.")
            .defaultEnabled(true)
            .onToggle([](std::string_view, bool on) {
                g_enabled.store(on, std::memory_order_release);
                if (on) wakeWorker();  // the launcher re-creates the button's view itself, the worker then checks it
                if (!on) {
                    std::lock_guard lock(g_mu);
                    setOpen(false);
                }
            })
            .onConfigChanged([](std::string_view, std::string_view key, std::string_view value) {
                std::lock_guard lock(g_mu);
                if (key == "showButton") {
                    g_cfg.showButton = value == "true" || value == "1";
                    if (g_cfg.showButton) registerButton();
                    else unregisterButton();
                    wakeWorker();  // shows / hides the launcher's view (a re-registered button gets no view by itself)
                } else if (key == "safeFolder") {
                    const bool on = value == "true" || value == "1";
                    if (on != g_cfg.safeFolder) {
                        g_cfg.safeFolder = on;
                        setOpen(false);
                        g_ui.reset();  // refers to the notebook, which is replaced
                        g_nb.reset();
                        g_lib.reset();
                        openLibrary(true);
                    }
                } else if (key == "openKey") {
                    g_cfg.openKey = std::atoi(std::string(value).c_str());
                }
                saveConfig();
            })
            .onKeybind([](std::string_view, std::string_view key, bool isDown) {
                if (g_eventLog) {
                    std::lock_guard lock(g_logMu);
                    std::ofstream(g_modRoot + "/events.txt", std::ios::app) << "KEYBIND callback " << key << " down=" << isDown << '\n';
                }
                if (key == "openKey" && isDown) toggleOpen();
            })
            .config("openKey", "Open notebook key", pm::ConfigType::Keybind, std::to_string(g_cfg.openKey))
            .config("showButton", "On-screen button", pm::ConfigType::Toggle, g_cfg.showButton ? "true" : "false")
            .config("safeFolder", "Save books in Download/MC Notebook", pm::ConfigType::Toggle, g_cfg.safeFolder ? "true" : "false")
            .registerModule();
    if (!ok) LOGW("Mod Menu registration failed");
    if (g_cfg.showButton) registerButton();
}

}  // namespace

// ------------------------------------------------------------------ Preloader lifecycle
NB_EXPORT bool PLMod_Load(JavaVM* vm, const PLModInfo* info) {
    g_vm = vm;
    if (info && info->mod_root_path && *info->mod_root_path) g_modRoot = info->mod_root_path;
    if (g_modRoot.empty()) {
        LOGW("no mod root path, notebook disabled");
        return true;  // never block the game from starting
    }
    g_startTime = std::filesystem::file_time_type::clock::now() - std::chrono::seconds(10);  // the game has just started
    loadConfig();
    openLibrary(false);
    pl::input::registerTouchCallback(onTouch);
    pl::input::registerKeyCallback(onKey);
    pl::input::registerTextInputCallback(onText);
    LOGI("Vanilla Notebook " NB_VERSION " loaded (books in %s)", g_lib->root().string().c_str());
    return true;
}

NB_EXPORT bool PLMod_Enable() {
    g_enabled.store(true, std::memory_order_release);
    registerModMenu();
    if (!g_workerRun.exchange(true)) {
        wakeWorker();
        g_worker = std::thread(workerMain);
    }
    std::error_code logEc;
    g_eventLog = !g_modRoot.empty() && std::filesystem::exists(g_modRoot + "/debug_events", logEc);
    // Resource probe: only when an empty file called `probe_res` sits in the mod folder. It looks for the game's
    // vanilla resource pack and writes probe_res.txt; two passes (5 s and 25 s after load) in case the game
    // activity is not ready yet.
    std::error_code ec;
    if (!g_modRoot.empty() && std::filesystem::exists(g_modRoot + "/probe_res", ec)) {
        const std::string out = g_modRoot + "/probe_res.txt";
        JavaVM* vm = g_vm;
        std::thread([vm, out] {
            std::this_thread::sleep_for(std::chrono::seconds(5));
            nb::probe::run(vm, out, false, "pass 1 (5 s)");
            std::this_thread::sleep_for(std::chrono::seconds(20));
            nb::probe::run(vm, out, true, "pass 2 (25 s)");
        }).detach();
    }
    return true;
}

NB_EXPORT bool PLMod_Disable() {
    g_enabled.store(false, std::memory_order_release);
    if (g_workerRun.exchange(false)) {
        wakeWorker();
        if (g_worker.joinable()) g_worker.join();
    }
    g_sound.release();
    g_soundsTried = false;
    {
        std::lock_guard lock(g_mu);
        setOpen(false);
        unregisterButton();
    }
    pm::unregisterModule(kModuleId);
    return true;
}

NB_EXPORT bool PLMod_Unload() {
    g_enabled.store(false, std::memory_order_release);
    if (g_workerRun.exchange(false)) {
        wakeWorker();
        if (g_worker.joinable()) g_worker.join();
    }
    g_sound.release();
    g_soundsTried = false;
    return true;
}
