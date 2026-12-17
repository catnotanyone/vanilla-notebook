// Small JNI helpers shared by KeyboardMode.hpp, LauncherOverlay.hpp and SoundPlayer.hpp. The mod lives inside the
// launcher's process, so it can call Android and launcher classes directly. Everything here is best effort: on any
// failure the pending Java exception is cleared and the caller gets an empty / false result with a reason.
#pragma once
#include <jni.h>

#include <string>

namespace nb::jni {

inline bool pending(JNIEnv* e) {
    if (!e->ExceptionCheck()) return false;
    e->ExceptionClear();
    return true;
}

inline std::string className(JNIEnv* e, jobject o) {
    jclass oc = e->FindClass("java/lang/Object");
    jclass cc = e->FindClass("java/lang/Class");
    if (pending(e) || !oc || !cc) return {};
    jmethodID getClass = e->GetMethodID(oc, "getClass", "()Ljava/lang/Class;");
    jmethodID getName = e->GetMethodID(cc, "getName", "()Ljava/lang/String;");
    if (pending(e) || !getClass || !getName) return {};
    jobject cls = e->CallObjectMethod(o, getClass);
    if (pending(e) || !cls) return {};
    auto name = static_cast<jstring>(e->CallObjectMethod(cls, getName));
    if (pending(e) || !name) return {};
    const char* c = e->GetStringUTFChars(name, nullptr);
    std::string out = c ? c : "";
    if (c) e->ReleaseStringUTFChars(name, c);
    return out;
}

inline bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// This thread's JNIEnv if it is a Java thread (the touch and key callbacks run on the UI thread).
inline JNIEnv* env(JavaVM* vm) {
    JNIEnv* e = nullptr;
    if (!vm || vm->GetEnv(reinterpret_cast<void**>(&e), JNI_VERSION_1_6) != JNI_OK) return nullptr;
    return e;
}

// A JNIEnv for the current thread: the thread's own if it is a Java thread, else the thread is attached to the VM
// for the lifetime of this object (the mod's worker thread plays sounds this way).
class ScopedEnv {
public:
    explicit ScopedEnv(JavaVM* vm) : mVm(vm) {
        if (!vm) return;
        if (vm->GetEnv(reinterpret_cast<void**>(&mEnv), JNI_VERSION_1_6) == JNI_OK) return;
        mEnv = nullptr;
#ifdef __ANDROID__
        if (vm->AttachCurrentThread(&mEnv, nullptr) == JNI_OK) mAttached = true;
#else
        if (vm->AttachCurrentThread(reinterpret_cast<void**>(&mEnv), nullptr) == JNI_OK) mAttached = true;
#endif
        else mEnv = nullptr;
    }
    ~ScopedEnv() {
        if (mAttached) mVm->DetachCurrentThread();
    }
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;
    JNIEnv* get() const { return mEnv; }

private:
    JavaVM* mVm = nullptr;
    JNIEnv* mEnv = nullptr;
    bool mAttached = false;
};

// Looper.myLooper() == Looper.getMainLooper()
inline bool onUiThread(JNIEnv* e) {
    jclass looper = e->FindClass("android/os/Looper");
    if (pending(e) || !looper) return false;
    jmethodID mainLooper = e->GetStaticMethodID(looper, "getMainLooper", "()Landroid/os/Looper;");
    jmethodID myLooper = e->GetStaticMethodID(looper, "myLooper", "()Landroid/os/Looper;");
    if (pending(e) || !mainLooper || !myLooper) return false;
    jobject mainObj = e->CallStaticObjectMethod(looper, mainLooper);
    jobject myObj = e->CallStaticObjectMethod(looper, myLooper);
    return !pending(e) && mainObj && myObj && e->IsSameObject(mainObj, myObj);
}

// Calls pick(activity) for every activity the process knows (ActivityThread.mActivities) until it returns true,
// and returns that activity (a local reference), or nullptr.
template <class Pick>
jobject findActivity(JNIEnv* e, Pick pick) {
    jclass at = e->FindClass("android/app/ActivityThread");
    if (pending(e) || !at) return nullptr;
    jmethodID cat = e->GetStaticMethodID(at, "currentActivityThread", "()Landroid/app/ActivityThread;");
    if (pending(e) || !cat) return nullptr;
    jobject thread = e->CallStaticObjectMethod(at, cat);
    if (pending(e) || !thread) return nullptr;
    jfieldID fa = e->GetFieldID(at, "mActivities", "Landroid/util/ArrayMap;");
    if (pending(e) || !fa) return nullptr;
    jobject map = e->GetObjectField(thread, fa);
    if (!map) return nullptr;
    jclass mc = e->GetObjectClass(map);
    jmethodID msize = e->GetMethodID(mc, "size", "()I");
    jmethodID mvalue = e->GetMethodID(mc, "valueAt", "(I)Ljava/lang/Object;");
    if (pending(e) || !msize || !mvalue) return nullptr;
    const jint n = e->CallIntMethod(map, msize);
    for (jint i = 0; i < n && i < 8; ++i) {
        jobject rec = e->CallObjectMethod(map, mvalue, i);
        if (pending(e) || !rec) continue;
        jclass rc = e->GetObjectClass(rec);
        jfieldID fact = e->GetFieldID(rc, "activity", "Landroid/app/Activity;");
        if (pending(e) || !fact) continue;
        jobject act = e->GetObjectField(rec, fact);
        if (act && pick(act)) return act;
    }
    return nullptr;
}

// Loads a class of the launcher through the activity's class loader (FindClass only sees framework classes from
// native threads that are not inside a launcher method).
inline jclass loadAppClass(JNIEnv* e, jobject activity, const char* dottedName) {
    jclass ac = e->FindClass("android/app/Activity");
    jclass cl = e->FindClass("java/lang/ClassLoader");
    if (pending(e) || !ac || !cl) return nullptr;
    jmethodID getLoader = e->GetMethodID(ac, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jmethodID loadClass = e->GetMethodID(cl, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    if (pending(e) || !getLoader || !loadClass) return nullptr;
    jobject loader = e->CallObjectMethod(activity, getLoader);
    if (pending(e) || !loader) return nullptr;
    jstring name = e->NewStringUTF(dottedName);
    auto cls = static_cast<jclass>(e->CallObjectMethod(loader, loadClass, name));
    if (pending(e)) return nullptr;
    return cls;
}

}  // namespace nb::jni
