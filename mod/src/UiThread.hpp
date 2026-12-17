// Runs native functions on the Android UI thread from any thread.
//
// The launcher's overlay views may only be touched on the UI thread, and a native thread has no Runnable to hand to
// Activity.runOnUiThread. So the mod defines a tiny Java class at run time, `notebook.UiTask implements Runnable`
// whose `run()` is a native method (the DEX in UiTaskDex.hpp, built by tools/dex/make_dex.py), loads it through an
// InMemoryDexClassLoader, registers `run` as a C++ function and posts instances of it. The technique is from
// BedrockTools' launcher/OverlayBridge (MIT, github.com/QYCottage/BedrockTools).
#pragma once
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <utility>

#include "JniUtil.hpp"
#include "UiTaskDex.hpp"

namespace nb::jni {

class UiThread {
public:
    static UiThread& instance() {
        static UiThread t;
        return t;
    }

    // Defines the Java class and registers its native method. Safe to call again until it succeeds (the activity
    // may not exist yet when the mod starts). Returns "ok" or the reason.
    std::string init(JavaVM* vm) {
        if (mTask) return "ok";
        ScopedEnv scoped(vm);
        JNIEnv* e = scoped.get();
        if (!e) return "no JNI environment";
        e->PushLocalFrame(32);
        auto done = [&](const std::string& r) {
            e->PopLocalFrame(nullptr);
            return r;
        };
        jobject activity = findActivity(e, [&](jobject a) { return endsWith(className(e, a), "MinecraftActivity"); });
        if (!activity) return done("no MinecraftActivity yet");
        mActivity = e->NewWeakGlobalRef(activity);
        jclass ac = e->FindClass("android/app/Activity");
        jclass cl = e->FindClass("java/lang/ClassLoader");
        jclass imLoader = e->FindClass("dalvik/system/InMemoryDexClassLoader");
        if (pending(e) || !ac || !cl || !imLoader) return done("no class loader classes");
        jmethodID getLoader = e->GetMethodID(ac, "getClassLoader", "()Ljava/lang/ClassLoader;");
        jmethodID ctor = e->GetMethodID(imLoader, "<init>", "(Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;)V");
        jmethodID loadClass = e->GetMethodID(cl, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
        mRunOnUi = e->GetMethodID(ac, "runOnUiThread", "(Ljava/lang/Runnable;)V");
        if (pending(e) || !getLoader || !ctor || !loadClass || !mRunOnUi) return done("no class loader methods");
        jobject parent = e->CallObjectMethod(activity, getLoader);
        jobject buffer = e->NewDirectByteBuffer(const_cast<unsigned char*>(kUiTaskDex), sizeof(kUiTaskDex));
        jobject loader = e->NewObject(imLoader, ctor, buffer, parent);
        if (pending(e) || !loader) return done("InMemoryDexClassLoader failed");
        auto cls = static_cast<jclass>(e->CallObjectMethod(loader, loadClass, e->NewStringUTF("notebook.UiTask")));
        if (pending(e) || !cls) return done("UiTask class not loaded");
        JNINativeMethod native{const_cast<char*>("run"), const_cast<char*>("()V"), reinterpret_cast<void*>(&UiThread::runNative)};
        if (e->RegisterNatives(cls, &native, 1) != JNI_OK) {
            pending(e);
            return done("RegisterNatives failed");
        }
        mCtor = e->GetMethodID(cls, "<init>", "()V");
        if (pending(e) || !mCtor) return done("UiTask constructor missing");
        mTask = static_cast<jclass>(e->NewGlobalRef(cls));
        mVm = vm;
        return done("ok");
    }
    bool ready() const { return mTask != nullptr; }

    // Queues `fn` and asks the UI thread to run it (right away when already on it). Returns false if not ready.
    bool post(std::function<void()> fn) {
        if (!mTask) return false;
        {
            std::lock_guard lock(mMutex);
            mQueue.push_back(std::move(fn));
        }
        ScopedEnv scoped(mVm);
        JNIEnv* e = scoped.get();
        if (!e) return false;
        e->PushLocalFrame(16);
        bool ok = false;
        // the activity was remembered at init (weakly); only if it is gone is it searched for again
        jobject activity = mActivity ? e->NewLocalRef(mActivity) : nullptr;
        if (!activity) {
            activity = findActivity(e, [&](jobject a) { return endsWith(className(e, a), "MinecraftActivity"); });
            if (activity) {
                if (mActivity) e->DeleteWeakGlobalRef(mActivity);
                mActivity = e->NewWeakGlobalRef(activity);
            }
        }
        jobject task = e->NewObject(mTask, mCtor);
        if (activity && task && !pending(e)) {
            e->CallVoidMethod(activity, mRunOnUi, task);
            ok = !pending(e);
        }
        e->PopLocalFrame(nullptr);
        return ok;
    }

private:
    // the native `run()` of notebook.UiTask: runs everything queued so far, on the UI thread
    static void runNative(JNIEnv*, jobject) {
        UiThread& self = instance();
        std::deque<std::function<void()>> todo;
        {
            std::lock_guard lock(self.mMutex);
            todo.swap(self.mQueue);
        }
        for (auto& f : todo) f();
    }

    JavaVM* mVm = nullptr;
    jclass mTask = nullptr;
    jweak mActivity = nullptr;
    jmethodID mCtor = nullptr, mRunOnUi = nullptr;
    std::mutex mMutex;
    std::deque<std::function<void()>> mQueue;
};

}  // namespace nb::jni
