// Shows or hides the launcher's on-screen button of this mod, and finishes its look the way BedrockTools does.
//
// A button registered through pl::modmenu::registerButton becomes an Android overlay view in the launcher
// (InbuiltOverlayManager). Unregistering the button natively does NOT remove that view, and the view eats the touches
// under it. The views of a module are removed / re-created by the launcher's own
//     InbuiltOverlayManager.getInstance().handleExternalModuleToggle(moduleId, enabled)   (what its Mod Menu calls)
// followed by refreshRuntimeVisibility() when showing. BedrockTools (MIT, github.com/QYCottage/BedrockTools,
// launcher/OverlayBridge) does it this way, on the UI thread and repeatedly (the launcher re-creates overlays by
// itself now and then), looking in the manager's `externalButtonOverlayMap` to see whether the view exists. This
// does the same: apply() is idempotent, runs on the UI thread, and is called by the worker whenever the wanted state
// may have changed. Two more things taken from that bridge, both "best effort" (the button still works without them):
//   - a first-run position: the launcher has none for a button it has not seen, BedrockTools stores one near the
//     screen centre in the launcher's own preferences (key "external_button:<buttonId>") before the view is created;
//   - the view's padding is set to 0, so the SVG icon fills the whole button instead of sitting inside a margin.
#pragma once
#include <algorithm>
#include <limits>
#include <string>

#include "JniUtil.hpp"

namespace nb::launcher {

namespace detail {
// Everything looked up by name, resolved once (global class reference, method and field ids stay valid with it).
struct Handles {
    jclass mgr = nullptr, prefs = nullptr;
    jmethodID getInstance = nullptr, toggle = nullptr, refresh = nullptr, mapGet = nullptr;
    jfieldID overlays = nullptr, activityField = nullptr;
    bool ok = false;
    // the extras (position, padding): all or nothing; `extrasReason` says why they are off
    bool extras = false;
    std::string extrasReason;
    jmethodID prefsInstance = nullptr, getX = nullptr, getY = nullptr, setPos = nullptr;
    jmethodID finishing = nullptr, destroyed = nullptr, resources = nullptr, metrics = nullptr, setPadding = nullptr;
    jfieldID overlayView = nullptr, widthPx = nullptr, heightPx = nullptr, density = nullptr;
};
inline Handles& handles() {
    static Handles h;
    return h;
}
inline std::string resolveExtras(JNIEnv* e, jobject activity, jclass mgr, Handles& h) {
    jclass prefs = jni::loadAppClass(e, activity, "org.levimc.launcher.core.mods.inbuilt.manager.InbuiltModManager");
    jclass overlay = jni::loadAppClass(e, activity, "org.levimc.launcher.core.mods.inbuilt.overlay.ExternalButtonOverlay");
    jclass act = e->FindClass("android/app/Activity");
    jclass res = e->FindClass("android/content/res/Resources");
    jclass dm = e->FindClass("android/util/DisplayMetrics");
    jclass view = e->FindClass("android/view/View");
    if (jni::pending(e) || !prefs || !overlay || !act || !res || !dm || !view) return "launcher classes not found";
    h.activityField = e->GetFieldID(mgr, "activity", "Landroid/app/Activity;");
    h.prefsInstance = e->GetStaticMethodID(prefs, "getInstance", "(Landroid/content/Context;)Lorg/levimc/launcher/core/mods/inbuilt/manager/InbuiltModManager;");
    h.getX = e->GetMethodID(prefs, "getOverlayPositionX", "(Ljava/lang/String;I)I");
    h.getY = e->GetMethodID(prefs, "getOverlayPositionY", "(Ljava/lang/String;I)I");
    h.setPos = e->GetMethodID(prefs, "setOverlayPosition", "(Ljava/lang/String;II)V");
    h.overlayView = e->GetFieldID(overlay, "overlayView", "Landroid/view/View;");
    h.finishing = e->GetMethodID(act, "isFinishing", "()Z");
    h.destroyed = e->GetMethodID(act, "isDestroyed", "()Z");
    h.resources = e->GetMethodID(act, "getResources", "()Landroid/content/res/Resources;");
    h.metrics = e->GetMethodID(res, "getDisplayMetrics", "()Landroid/util/DisplayMetrics;");
    h.widthPx = e->GetFieldID(dm, "widthPixels", "I");
    h.heightPx = e->GetFieldID(dm, "heightPixels", "I");
    h.density = e->GetFieldID(dm, "density", "F");
    h.setPadding = e->GetMethodID(view, "setPadding", "(IIII)V");
    if (jni::pending(e) || !h.activityField || !h.prefsInstance || !h.getX || !h.getY || !h.setPos || !h.overlayView || !h.finishing ||
        !h.destroyed || !h.resources || !h.metrics || !h.widthPx || !h.heightPx || !h.density || !h.setPadding)
        return "launcher members not found";
    h.prefs = static_cast<jclass>(e->NewGlobalRef(prefs));
    return "ok";
}
inline std::string resolve(JNIEnv* e, Handles& h) {
    jobject activity = jni::findActivity(e, [&](jobject a) { return jni::endsWith(jni::className(e, a), "MinecraftActivity"); });
    if (!activity) return "no MinecraftActivity";
    jclass mgr = jni::loadAppClass(e, activity, "org.levimc.launcher.core.mods.inbuilt.overlay.InbuiltOverlayManager");
    if (!mgr) return "overlay manager class not found";
    jclass mapC = e->FindClass("java/util/Map");
    Handles n;
    n.getInstance = e->GetStaticMethodID(mgr, "getInstance", "()Lorg/levimc/launcher/core/mods/inbuilt/overlay/InbuiltOverlayManager;");
    n.toggle = e->GetMethodID(mgr, "handleExternalModuleToggle", "(Ljava/lang/String;Z)V");
    n.refresh = e->GetMethodID(mgr, "refreshRuntimeVisibility", "()V");
    n.overlays = e->GetFieldID(mgr, "externalButtonOverlayMap", "Ljava/util/Map;");
    n.mapGet = mapC ? e->GetMethodID(mapC, "get", "(Ljava/lang/Object;)Ljava/lang/Object;") : nullptr;
    if (jni::pending(e) || !n.getInstance || !n.toggle || !n.refresh || !n.overlays || !n.mapGet) return "overlay manager members not found";
    n.mgr = static_cast<jclass>(e->NewGlobalRef(mgr));
    n.extrasReason = resolveExtras(e, activity, mgr, n);
    n.extras = n.extrasReason == "ok";
    n.ok = true;
    h = n;
    return "ok";
}

// First-run position, as BedrockTools places its buttons: a little right of the screen centre (dx, dy in dp from the
// centre, the button is 52 dp). Returns true when a position had to be stored (an existing view must then be
// re-created to pick it up). Every failure just means "leave the launcher's own default".
inline bool ensurePosition(JNIEnv* e, const Handles& h, jobject manager, const std::string& buttonId, int dxDp, int dyDp) {
    if (!h.extras) return false;
    jobject activity = e->GetObjectField(manager, h.activityField);
    if (!activity) return false;
    if (e->CallBooleanMethod(activity, h.finishing) || e->CallBooleanMethod(activity, h.destroyed) || jni::pending(e)) return false;
    jobject prefs = e->CallStaticObjectMethod(h.prefs, h.prefsInstance, activity);
    if (jni::pending(e) || !prefs) return false;
    const std::string keyText = "external_button:" + buttonId;
    jstring key = e->NewStringUTF(keyText.c_str());
    const jint missing = std::numeric_limits<jint>::min();
    const jint x = e->CallIntMethod(prefs, h.getX, key, missing);
    const jint y = e->CallIntMethod(prefs, h.getY, key, missing);
    if (jni::pending(e) || (x != missing && y != missing)) return false;
    jobject res = e->CallObjectMethod(activity, h.resources);
    jobject dm = res ? e->CallObjectMethod(res, h.metrics) : nullptr;
    if (jni::pending(e) || !dm) return false;
    const jint w = e->GetIntField(dm, h.widthPx), ht = e->GetIntField(dm, h.heightPx);
    const jfloat d = e->GetFloatField(dm, h.density);
    const int size = static_cast<int>(52 * d);
    const int px = std::clamp(w / 2 + static_cast<int>(dxDp * d), 0, std::max(0, w - size));
    const int py = std::clamp(ht / 2 + static_cast<int>(dyDp * d), 0, std::max(0, ht - size));
    e->CallVoidMethod(prefs, h.setPos, key, x == missing ? px : x, y == missing ? py : y);
    return !jni::pending(e);
}
}  // namespace detail

// Why the optional extras (first-run position, zero padding) are off, "ok" if they are on; empty before the first apply.
inline std::string extrasStatus() {
    const detail::Handles& h = detail::handles();
    return h.ok ? h.extrasReason : std::string();
}

// Must run on the UI thread. Makes the overlay view of `buttonId` (module `moduleId`) exist iff `visible`.
// The first call looks the launcher's classes up (a few dozen JNI calls); every later one is a map lookup and, only
// when the view's presence differs from the wanted state, a toggle. While the button is shown it also keeps the view's
// padding at 0 (the launcher re-creates views now and then) and gives a button without a saved position one (dx, dy:
// dp from the screen centre). Returns "ok", or the reason it could not.
inline std::string apply(JNIEnv* e, const std::string& moduleId, const std::string& buttonId, bool visible, int dxDp = 38, int dyDp = 34) {
    detail::Handles& h = detail::handles();
    if (!h.ok) {
        const std::string r = detail::resolve(e, h);
        if (r != "ok") return r;
    }
    e->PushLocalFrame(48);
    auto done = [&](const std::string& r) {
        if (r != "ok") h.ok = false;  // look everything up again next time
        e->PopLocalFrame(nullptr);
        return r;
    };
    jobject manager = e->CallStaticObjectMethod(h.mgr, h.getInstance);
    if (jni::pending(e) || !manager) return done("no overlay manager instance");
    jobject map = e->GetObjectField(manager, h.overlays);
    if (!map) return done("overlay map not reachable");
    jstring key = e->NewStringUTF(buttonId.c_str());
    jstring module = e->NewStringUTF(moduleId.c_str());
    jobject overlay = e->CallObjectMethod(map, h.mapGet, key);
    if (jni::pending(e)) return done("overlay map lookup failed");
    if (!visible) {
        if (overlay) {
            e->CallVoidMethod(manager, h.toggle, module, static_cast<jboolean>(JNI_FALSE));
            if (jni::pending(e)) return done("toggle failed");
        }
        return done("ok");
    }
    // shown: a stored position first (an existing view is re-created to pick a new one up), then the view itself
    if (detail::ensurePosition(e, h, manager, buttonId, dxDp, dyDp) && overlay) {
        e->CallVoidMethod(manager, h.toggle, module, static_cast<jboolean>(JNI_FALSE));
        overlay = nullptr;
    }
    if (!overlay) {
        e->CallVoidMethod(manager, h.toggle, module, static_cast<jboolean>(JNI_TRUE));
        e->CallVoidMethod(manager, h.refresh);
        if (jni::pending(e)) return done("toggle failed");
        overlay = e->CallObjectMethod(map, h.mapGet, key);
        if (jni::pending(e)) overlay = nullptr;
    }
    if (overlay && h.extras) {  // the SVG icon should fill the whole button
        jobject view = e->GetObjectField(overlay, h.overlayView);
        if (view) e->CallVoidMethod(view, h.setPadding, 0, 0, 0, 0);
        jni::pending(e);
    }
    return done("ok");
}

}  // namespace nb::launcher
