// One-shot probe: where can the mod read the game's vanilla resource pack from, and where do the
// active resource packs and options.txt live? Runs only when an (empty) file named `probe_res` exists in the
// mod folder, and writes the answers to <mod folder>/probe_res.txt. Nothing here is used by the book itself yet.
#pragma once
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <jni.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

#include "BrArchive.hpp"
#include "Resources.hpp"

namespace nb::probe {

namespace fs = std::filesystem;

class Report {
public:
    void add(const std::string& s) { mOut << s << '\n'; }
    std::string text() const { return mOut.str(); }

private:
    std::ostringstream mOut;
};

// AttachCurrentThread takes JNIEnv** on Android and void** in the JDK headers; accept either.
template <class VM>
auto attachThread(VM* vm, JNIEnv** env, int) -> decltype(vm->AttachCurrentThread(env, nullptr)) {
    return vm->AttachCurrentThread(env, nullptr);
}
template <class VM>
jint attachThread(VM* vm, JNIEnv** env, long) {
    return vm->AttachCurrentThread(reinterpret_cast<void**>(env), nullptr);
}

struct Jni {
    JNIEnv* e;
    Report& r;

    bool pending(const std::string& what) {
        if (!e->ExceptionCheck()) return false;
        e->ExceptionClear();
        r.add("    (exception: " + what + ")");
        return true;
    }
    jclass find(const char* name) {
        jclass c = e->FindClass(name);
        if (pending(std::string("FindClass ") + name) || !c) return nullptr;
        return c;
    }
    std::string str(jstring s) {
        if (!s) return "(null)";
        const char* c = e->GetStringUTFChars(s, nullptr);
        std::string out = c ? c : "";
        if (c) e->ReleaseStringUTFChars(s, c);
        return out;
    }
    jobject call(jobject o, const char* name, const char* sig, jobject arg = nullptr, bool withArg = false) {
        jclass c = e->GetObjectClass(o);
        jmethodID m = e->GetMethodID(c, name, sig);
        if (pending(std::string("GetMethodID ") + name) || !m) return nullptr;
        jobject res = withArg ? e->CallObjectMethod(o, m, arg) : e->CallObjectMethod(o, m);
        if (pending(std::string("call ") + name)) return nullptr;
        return res;
    }
    std::string callString(jobject o, const char* name) {
        return str(static_cast<jstring>(call(o, name, "()Ljava/lang/String;")));
    }
    std::string className(jobject o) {
        jobject cls = e->GetObjectClass(o);
        return callString(cls, "getName");
    }
};

struct Candidate {
    std::string label;
    jobject assets = nullptr;
    std::string pkg, codePath, filesDir;
};

inline Candidate describe(Jni& j, jobject ctx, const std::string& label) {
    Candidate c;
    c.label = label;
    c.assets = j.call(ctx, "getAssets", "()Landroid/content/res/AssetManager;");
    c.pkg = j.callString(ctx, "getPackageName");
    c.codePath = j.callString(ctx, "getPackageCodePath");
    jobject file = j.call(ctx, "getExternalFilesDir", "(Ljava/lang/String;)Ljava/io/File;", nullptr, true);
    c.filesDir = file ? j.callString(file, "getAbsolutePath") : "(none)";
    j.r.add("[" + label + "] package=" + c.pkg + " codePath=" + c.codePath + " externalFilesDir=" + c.filesDir +
            " assets=" + (c.assets ? "yes" : "NO"));
    return c;
}

inline std::vector<std::string> listDir(AAssetManager* am, const char* dir, size_t limit) {
    std::vector<std::string> out;
    if (AAssetDir* d = AAssetManager_openDir(am, dir)) {
        while (const char* n = AAssetDir_getNextFileName(d)) {
            if (out.size() >= limit) break;
            out.push_back(n);
        }
        AAssetDir_close(d);
    }
    return out;
}

inline std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& x : v) s += (s.empty() ? "" : ", ") + x;
    return s.empty() ? "(empty or not found)" : s;
}

inline void probeAssets(Jni& j, const Candidate& c) {
    if (!c.assets) return;
    AAssetManager* am = AAssetManager_fromJava(j.e, c.assets);
    if (!am) {
        j.r.add("  AAssetManager_fromJava failed");
        return;
    }
    j.r.add("  assets root: " + join(listDir(am, "", 40)));
    j.r.add("  assets resource_packs: " + join(listDir(am, "resource_packs", 40)));
    j.r.add("  assets resource_packs/vanilla: " + join(listDir(am, "resource_packs/vanilla", 40)));
    j.r.add("  textures/ui files (first 6): " + join(listDir(am, "resource_packs/vanilla/textures/ui", 6)));
    static const char* kFiles[] = {
        "resource_packs/vanilla/textures/ui/book_back.png",   "resource_packs/vanilla/textures/ui/book_back.json",
        "resource_packs/vanilla/font/minecraft-ten.ttf",       "resource_packs/vanilla/ui/book_screen.json",
        "resource_packs/vanilla/sounds/sound_definitions.json", "resource_packs/vanilla/sounds/item/book/open_flip1.fsb",
        "resource_packs/vanilla/texts/en_US.lang",             "resource_packs/vanilla/ui/_global_variables.json"};
    for (const char* f : kFiles) {
        AAsset* a = AAssetManager_open(am, f, AASSET_MODE_STREAMING);
        if (a) {
            j.r.add(std::string("  OPEN ok  ") + f + "  (" + std::to_string(AAsset_getLength(a)) + " bytes)");
            AAsset_close(a);
        } else {
            j.r.add(std::string("  OPEN FAIL ") + f);
        }
    }
}

inline std::vector<std::string> dirNames(const std::string& dir, size_t limit) {
    std::vector<std::string> names;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (names.size() >= limit) break;
        names.push_back(it->path().filename().string() + (it->is_directory(ec) ? "/" : ""));
    }
    std::sort(names.begin(), names.end());
    return names;
}

// Bounded search for a file name below `root` (the launcher keeps game data in a few places).
inline void findFile(const fs::path& root, const std::string& name, int depth, size_t& visited, std::vector<std::string>& hits) {
    std::error_code ec;
    if (depth < 0 || visited > 20000 || hits.size() > 6) return;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        ++visited;
        std::error_code e2;
        if (it->is_directory(e2)) findFile(it->path(), name, depth - 1, visited, hits);
        else if (it->path().filename() == name) hits.push_back(it->path().string());
    }
}

inline void probeFiles(Report& r, const std::set<std::string>& filesDirs) {
    std::set<std::string> roots{"/storage/emulated/0/games/com.mojang"};
    for (const auto& d : filesDirs)
        if (d != "(none)" && !d.empty()) roots.insert(d + "/games/com.mojang");
    for (const auto& root : roots) {
        std::error_code ec;
        r.add("[files] " + root + (fs::is_directory(root, ec) ? "  (exists)" : "  (missing)"));
        r.add("  top level: " + join(dirNames(root, 30)));
        r.add("  minecraftpe/: " + join(dirNames(root + "/minecraftpe", 30)));
        std::vector<std::string> packs;
        for (const auto& n : dirNames(root + "/resource_packs", 40)) {
            const std::string base = root + "/resource_packs/" + n;
            std::error_code e2;
            packs.push_back(n + (fs::exists(base + "manifest.json", e2) ? " [manifest]" : "") +
                            (fs::is_directory(base + "textures/ui", e2) ? " [textures/ui]" : "") +
                            (fs::is_directory(base + "ui", e2) ? " [ui]" : ""));
        }
        r.add("  resource_packs: " + join(packs));
        // Packs the launcher installed for mods (levilauncher_rp_*): what is really on disk, to compare with the mod's pack.
        for (const auto& n : dirNames(root + "/resource_packs", 60)) {
            if (n.rfind("levilauncher_rp_", 0) != 0) continue;
            const std::string base = root + "/resource_packs/" + n;
            std::vector<std::string> files;
            std::error_code e4;
            for (fs::recursive_directory_iterator it(base, e4), end; !e4 && it != end; it.increment(e4))
                if (it->is_regular_file(e4) && files.size() < 40)
                    files.push_back(fs::relative(it->path(), base, e4).string());
            std::sort(files.begin(), files.end());
            r.add("  installed mod pack " + n + " files: " + join(files));
            std::string defs = readWholeFile(base + "ui/_ui_defs.json");
            if (defs.size() > 400) defs.resize(400);
            r.add("    ui/_ui_defs.json: " + (defs.empty() ? std::string("(missing)") : defs));
            std::string man = readWholeFile(base + "manifest.json");
            const size_t v = man.find("\"version\"");
            r.add("    manifest version: " + (v == std::string::npos ? std::string("?") : man.substr(v, 40)));
        }
        const std::string gp = root + "/minecraftpe/global_resource_packs.json";
        std::error_code e3;
        if (fs::exists(gp, e3)) {
            std::string t = readWholeFile(gp);
            if (t.size() > 800) t.resize(800);
            r.add("  global_resource_packs.json: " + t);
        } else {
            r.add("  global_resource_packs.json: missing");
        }
    }
    // options.txt: wherever it is
    for (const auto& d : filesDirs) {
        if (d == "(none)" || d.empty()) continue;
        std::vector<std::string> hits;
        size_t visited = 0;
        findFile(d, "options.txt", 5, visited, hits);
        r.add("[options.txt search under " + d + "] visited " + std::to_string(visited) + " entries: " + join(hits));
        for (const auto& h : hits) {
            std::ifstream opt(h);
            std::string line;
            while (std::getline(opt, line))  // only the language / GUI scale lines, nothing else from the file
                if (line.rfind("game_language", 0) == 0 || line.rfind("gfx_guiscale", 0) == 0) r.add("  " + h + ": " + line);
        }
    }
}

// Reads the installed Minecraft APK as a zip and reports where the vanilla pack sits in it.
inline void probeApk(Report& r) {
    const std::string maps = readWholeFile("/proc/self/maps");
    const auto apk = pickGameApk(maps);
    if (!apk) {
        r.add("[apk] no Minecraft APK in /proc/self/maps");
        return;
    }
    r.add("[apk] " + *apk);
    r.add("  siblings: " + join(dirNames(fs::path(*apk).parent_path().string(), 30)));
    const auto t0 = std::chrono::steady_clock::now();
    ZipArchive z;
    if (!z.open(*apk)) {
        r.add("  cannot open as zip (read permission? zip64?)");
        return;
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    r.add("  opened as zip: " + std::to_string(z.entryCount()) + " entries in " + std::to_string(ms) + " ms");
    std::set<std::string> dirs;
    for (const auto& n : z.list("assets/")) {
        size_t a = n.find('/', 7);
        size_t b = a == std::string::npos ? a : n.find('/', a + 1);
        dirs.insert(n.substr(0, b == std::string::npos ? n.size() : b));
        if (dirs.size() >= 40) break;
    }
    r.add("  assets/ sub-folders (first 40):");
    for (const auto& d : dirs) r.add("    " + d);
    for (const char* suf : {"textures/ui/book_back.png", "font/minecraft-ten.ttf", "ui/book_screen.json",
                            "ui/_global_variables.json", "sounds/sound_definitions.json", "texts/en_US.lang",
                            "sounds/item/book/open_flip1.fsb", "sounds/random/click.fsb"}) {
        const auto hits = z.findSuffix(suf, 4);
        std::string line = std::string("  find *") + suf + ": ";
        if (hits.empty()) line += "NOT FOUND";
        for (const auto& h : hits) line += h + " (" + std::to_string(z.sizeOf(h)) + " B)  ";
        r.add(line);
    }
    // The game's built-in resources: loose files and .brarchive files (see BrArchive.hpp).
    {
        r.add("  .brarchive files in the APK: " + std::to_string(z.findSuffix(".brarchive", 100000).size()));
        ApkArchives all;
        if (all.open(*apk, "assets/assets/resource_packs/vanilla/")) {
            r.add("  vanilla resource pack archives: " + std::to_string(all.archiveCount()));
            for (size_t i = 0; i < all.archiveCount() && i < 80; ++i) {
                std::string line = "    " + all.dirOf(i) + ": " + std::to_string(all.archive(i).entryCount()) + " entries";
                for (size_t k = 0; k < all.archive(i).names().size() && k < 3; ++k) line += "  " + all.archive(i).names()[k];
                r.add(line);
            }
            for (const char* rel : {"textures/ui/book_back.png", "textures/ui/book_back.json", "textures/ui/book_edit_default.png",
                                    "ui/book_screen.json", "ui/_global_variables.json", "font/default8.png", "sounds/sound_definitions.json",
                                    "sounds/item/book/open_flip1.fsb", "sounds/random/click.fsb", "texts/en_US.lang"}) {
                const auto bytes = all.read(rel);
                r.add(std::string("  vanilla pack read ") + rel + ": " + (bytes ? std::to_string(bytes->size()) + " B" : "NOT FOUND"));
            }
        } else {
            r.add("  APK could not be opened as a zip");
        }
    }
    VanillaPack pack;
    if (!pack.open(*apk)) {
        r.add("  VanillaPack::open failed");
        return;
    }
    r.add("  vanilla pack prefix: " + pack.prefix());
    if (auto tex = pack.texture("textures/ui/book_back"))
        r.add("  book_back decoded: " + std::to_string(tex->image.w) + "x" + std::to_string(tex->image.h) +
              (tex->slice ? "  9-slice " + std::to_string(tex->slice->b.left) : "  (no 9-slice json)"));
    else
        r.add("  book_back decode FAILED");
}

inline void probeMaps(Report& r) {
    std::ifstream f("/proc/self/maps");
    std::set<std::string> paths;
    std::string line;
    while (std::getline(f, line)) {
        const size_t slash = line.find('/');
        if (slash == std::string::npos) continue;
        const std::string p = line.substr(slash);
        if (p.find(".apk") != std::string::npos || p.find("libminecraftpe") != std::string::npos) paths.insert(p);
    }
    r.add("[maps] mapped apk / game library paths:");
    for (const auto& p : paths) r.add("  " + p);
    if (paths.empty()) r.add("  (none)");
}

inline void run(JavaVM* vm, const std::string& outPath, bool append, const char* title) {
    Report r;
    r.add(std::string(append ? "\n" : "") + "Vanilla Notebook resource probe, " + title);
    JNIEnv* env = nullptr;
    bool attached = false;
    if (vm) {
        jint rc = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
        if (rc == JNI_EDETACHED) {
            attached = attachThread(vm, &env, 0) == JNI_OK;
        }
    }
    std::set<std::string> filesDirs;
    if (!env) {
        r.add("no JNIEnv (vm=" + std::string(vm ? "set" : "null") + ")");
    } else {
        env->PushLocalFrame(512);
        Jni j{env, r};
        if (jclass ver = j.find("android/os/Build$VERSION")) {
            if (jfieldID sdk = env->GetStaticFieldID(ver, "SDK_INT", "I"); !j.pending("SDK_INT") && sdk)
                r.add("Android SDK_INT=" + std::to_string(env->GetStaticIntField(ver, sdk)));
        }
        std::vector<Candidate> cands;
        if (jclass at = j.find("android/app/ActivityThread")) {
            jmethodID capp = env->GetStaticMethodID(at, "currentApplication", "()Landroid/app/Application;");
            if (!j.pending("currentApplication") && capp) {
                jobject app = env->CallStaticObjectMethod(at, capp);
                if (!j.pending("call currentApplication") && app) cands.push_back(describe(j, app, "application " + j.className(app)));
                else r.add("[application] none");
            }
            jmethodID cat = env->GetStaticMethodID(at, "currentActivityThread", "()Landroid/app/ActivityThread;");
            jobject thread = (!j.pending("currentActivityThread") && cat) ? env->CallStaticObjectMethod(at, cat) : nullptr;
            j.pending("call currentActivityThread");
            if (!thread) {
                r.add("[activities] no ActivityThread");
            } else {
                jfieldID fa = env->GetFieldID(at, "mActivities", "Landroid/util/ArrayMap;");
                if (j.pending("mActivities (hidden field)") || !fa) {
                    r.add("[activities] mActivities not reachable");
                } else if (jobject map = env->GetObjectField(thread, fa)) {
                    jclass mc = env->GetObjectClass(map);
                    jmethodID msize = env->GetMethodID(mc, "size", "()I");
                    jmethodID mvalue = env->GetMethodID(mc, "valueAt", "(I)Ljava/lang/Object;");
                    if (!j.pending("ArrayMap methods") && msize && mvalue) {
                        const jint n = env->CallIntMethod(map, msize);
                        r.add("[activities] " + std::to_string(n) + " activity record(s)");
                        for (jint i = 0; i < n && i < 8; ++i) {
                            jobject rec = env->CallObjectMethod(map, mvalue, i);
                            if (j.pending("valueAt") || !rec) continue;
                            jclass rc = env->GetObjectClass(rec);
                            jfieldID fact = env->GetFieldID(rc, "activity", "Landroid/app/Activity;");
                            if (j.pending("record.activity") || !fact) continue;
                            if (jobject act = env->GetObjectField(rec, fact))
                                cands.push_back(describe(j, act, "activity " + j.className(act)));
                        }
                    }
                }
            }
        }
        for (const auto& c : cands) {
            filesDirs.insert(c.filesDir);
            r.add("-- assets of [" + c.label + "]");
            probeAssets(j, c);
        }
        env->PopLocalFrame(nullptr);
    }
    probeApk(r);
    probeFiles(r, filesDirs);
    if (attached && vm) vm->DetachCurrentThread();
    std::ofstream out(outPath, append ? std::ios::app : std::ios::trunc);
    out << r.text();
}

}  // namespace nb::probe
