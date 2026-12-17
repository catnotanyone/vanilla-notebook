// The notebook's own sounds (open, close, page flip, click): small WAV files in the resource pack
// (sounds/notebook/*.wav), played through Android's SoundPool over JNI. The preloader has no audio call and the
// game's sounds are FMOD banks we cannot decode, so this is a tiny sound system of its own.
//
// SoundPool is thread safe, so sounds can be played from any thread: ScopedEnv attaches the thread when needed.
// Loading is asynchronous: play() right after load() may find the sound not ready (it then does nothing), so the mod
// loads once at start and plays later. Everything is best effort; every call returns a short result string.
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "JniUtil.hpp"

namespace nb::sound {

class Player {
public:
    // Creates the SoundPool and loads the files {name, absolute path}. Returns "ok" or the reason.
    std::string load(JavaVM* vm, const std::vector<std::pair<std::string, std::string>>& files) {
        if (mPool) return "already loaded";
        jni::ScopedEnv scoped(vm);
        JNIEnv* e = scoped.get();
        if (!e) return "no JNI environment";
        e->PushLocalFrame(32);
        auto done = [&](const std::string& r) {
            e->PopLocalFrame(nullptr);
            return r;
        };
        jclass attrB = e->FindClass("android/media/AudioAttributes$Builder");
        jclass poolB = e->FindClass("android/media/SoundPool$Builder");
        if (jni::pending(e) || !attrB || !poolB) return done("no SoundPool classes");
        jmethodID attrInit = e->GetMethodID(attrB, "<init>", "()V");
        jmethodID setUsage = e->GetMethodID(attrB, "setUsage", "(I)Landroid/media/AudioAttributes$Builder;");
        jmethodID setType = e->GetMethodID(attrB, "setContentType", "(I)Landroid/media/AudioAttributes$Builder;");
        jmethodID attrBuild = e->GetMethodID(attrB, "build", "()Landroid/media/AudioAttributes;");
        jmethodID poolInit = e->GetMethodID(poolB, "<init>", "()V");
        jmethodID setStreams = e->GetMethodID(poolB, "setMaxStreams", "(I)Landroid/media/SoundPool$Builder;");
        jmethodID setAttrs = e->GetMethodID(poolB, "setAudioAttributes", "(Landroid/media/AudioAttributes;)Landroid/media/SoundPool$Builder;");
        jmethodID poolBuild = e->GetMethodID(poolB, "build", "()Landroid/media/SoundPool;");
        if (jni::pending(e) || !attrInit || !setUsage || !setType || !attrBuild || !poolInit || !setStreams || !setAttrs || !poolBuild)
            return done("no SoundPool methods");
        jobject ab = e->NewObject(attrB, attrInit);
        e->CallObjectMethod(ab, setUsage, 14);  // USAGE_GAME
        e->CallObjectMethod(ab, setType, 4);    // CONTENT_TYPE_SONIFICATION
        jobject attrs = e->CallObjectMethod(ab, attrBuild);
        jobject pb = e->NewObject(poolB, poolInit);
        e->CallObjectMethod(pb, setStreams, 4);
        e->CallObjectMethod(pb, setAttrs, attrs);
        jobject pool = e->CallObjectMethod(pb, poolBuild);
        if (jni::pending(e) || !pool) return done("SoundPool could not be created");
        jclass poolC = e->GetObjectClass(pool);
        jmethodID loadFile = e->GetMethodID(poolC, "load", "(Ljava/lang/String;I)I");
        if (jni::pending(e) || !loadFile) return done("no SoundPool.load");
        std::string failed;
        for (const auto& [name, path] : files) {
            jstring p = e->NewStringUTF(path.c_str());
            const jint id = e->CallIntMethod(pool, loadFile, p, 1);
            if (jni::pending(e) || id <= 0) failed += " " + name;
            else mIds[name] = id;
        }
        mPool = e->NewGlobalRef(pool);
        mVm = vm;
        return done(failed.empty() ? "ok" : "ok, not loaded:" + failed);
    }

    bool loaded() const { return mPool != nullptr; }

    // Plays one loaded sound. Returns "ok", or why not (including "not ready" while it is still being decoded).
    std::string play(const std::string& name, float volume = 0.6f, float rate = 1.0f) const {
        if (!mPool) return "not loaded";
        const auto it = mIds.find(name);
        if (it == mIds.end()) return "unknown sound";
        jni::ScopedEnv scoped(mVm);
        JNIEnv* e = scoped.get();
        if (!e) return "no JNI environment";
        e->PushLocalFrame(8);
        jclass poolC = e->GetObjectClass(mPool);
        jmethodID play = e->GetMethodID(poolC, "play", "(IFFIIF)I");
        std::string result = "no SoundPool.play";
        if (!jni::pending(e) && play) {
            const jint stream = e->CallIntMethod(mPool, play, it->second, volume, volume, 1, 0, rate);
            result = jni::pending(e) ? "play failed" : stream == 0 ? "not ready" : "ok";
        }
        e->PopLocalFrame(nullptr);
        return result;
    }

    void release() {
        if (!mPool) return;
        jni::ScopedEnv scoped(mVm);
        if (JNIEnv* e = scoped.get()) {
            jclass poolC = e->GetObjectClass(mPool);
            jmethodID rel = e->GetMethodID(poolC, "release", "()V");
            if (!jni::pending(e) && rel) e->CallVoidMethod(mPool, rel);
            jni::pending(e);
            e->DeleteGlobalRef(mPool);
        }
        mPool = nullptr;
        mIds.clear();
    }

private:
    JavaVM* mVm = nullptr;
    jobject mPool = nullptr;
    std::map<std::string, int> mIds;
};

}  // namespace nb::sound
