// Makes the launcher's hidden keyboard field multi-line.
//
// The launcher owns one invisible EditText (MinecraftActivity.PreloaderTextInput) that receives what the soft
// keyboard types. It is single-line with IME_ACTION_DONE, so the Enter key only closes the keyboard and no event
// reaches a mod. With a multi-line input type and IME_FLAG_NO_ENTER_ACTION the Enter key sends a line break instead
// (as a text event or as key 66, both of which the notebook handles).
//
// This reaches the view through JNI and must run on the UI thread right after pl::input::showKeyboard() (which runs
// inline when called from the UI thread, as the touch and key callbacks are). The view is found by asking the
// activities for their focused view, so no private field name is needed; it is accepted only if its class name
// ends in "PreloaderTextInput". Everything is best effort: on any failure nothing changes and a short reason comes
// back (the notebook keeps its on-screen new line button).
#pragma once
#include <string>

#include "JniUtil.hpp"

namespace nb::keyboard {

// android.text.InputType / android.view.inputmethod.EditorInfo values
constexpr jint kMultilineInputType = 0x00000001 | 0x00020000 | 0x00080000;  // TEXT | MULTI_LINE | NO_SUGGESTIONS
constexpr jint kMultilineImeOptions = 0x40000000 | 0x10000000 | 0x02000000 | 0x01000000;  // NO_ENTER_ACTION | NO_EXTRACT_UI | NO_FULLSCREEN | NO_PERSONALIZED_LEARNING
// what the launcher sets itself: TEXT | VISIBLE_PASSWORD | NO_SUGGESTIONS, IME_ACTION_DONE | the three flags
constexpr jint kSingleInputType = 0x00000001 | 0x00000090 | 0x00080000;
constexpr jint kSingleImeOptions = 0x00000006 | 0x10000000 | 0x02000000 | 0x01000000;

// Switches the launcher's text field to multi-line (true) or back to its own single-line setup (false).
// Returns "ok" or the reason it did nothing.
inline std::string configure(JavaVM* vm, bool multiline) {
    JNIEnv* e = jni::env(vm);
    if (!e) return "not a Java thread";
    e->PushLocalFrame(64);
    auto done = [&](const std::string& result) {
        e->PopLocalFrame(nullptr);
        return result;
    };
    if (!jni::onUiThread(e)) return done("not the UI thread");

    // The activity whose focused view is the launcher's text field.
    jclass activityCls = e->FindClass("android/app/Activity");
    if (jni::pending(e) || !activityCls) return done("no Activity class");
    jmethodID getFocus = e->GetMethodID(activityCls, "getCurrentFocus", "()Landroid/view/View;");
    if (jni::pending(e) || !getFocus) return done("no getCurrentFocus");
    jobject view = nullptr;
    jobject activity = jni::findActivity(e, [&](jobject act) {
        jobject focus = e->CallObjectMethod(act, getFocus);
        if (jni::pending(e) || !focus) return false;
        if (!jni::endsWith(jni::className(e, focus), "PreloaderTextInput")) return false;
        view = focus;
        return true;
    });
    if (!activity || !view) return done("text field not focused");

    jclass textView = e->FindClass("android/widget/TextView");
    jclass imm = e->FindClass("android/view/inputmethod/InputMethodManager");
    if (jni::pending(e) || !textView || !imm) return done("no TextView");
    jmethodID setInputType = e->GetMethodID(textView, "setInputType", "(I)V");
    jmethodID setImeOptions = e->GetMethodID(textView, "setImeOptions", "(I)V");
    jmethodID getService = e->GetMethodID(activityCls, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    jmethodID restart = e->GetMethodID(imm, "restartInput", "(Landroid/view/View;)V");
    if (jni::pending(e) || !setInputType || !setImeOptions || !getService || !restart) return done("no TextView methods");

    e->CallVoidMethod(view, setInputType, multiline ? kMultilineInputType : kSingleInputType);
    e->CallVoidMethod(view, setImeOptions, multiline ? kMultilineImeOptions : kSingleImeOptions);
    if (jni::pending(e)) return done("setting the input type failed");
    jstring svc = e->NewStringUTF("input_method");
    jobject manager = svc ? e->CallObjectMethod(activity, getService, svc) : nullptr;
    if (!jni::pending(e) && manager) e->CallVoidMethod(manager, restart, view);
    if (jni::pending(e)) return done("restartInput failed");
    return done("ok");
}

}  // namespace nb::keyboard
