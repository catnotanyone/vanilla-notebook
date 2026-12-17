// Catches presses of our own JSON UI buttons (added by the resource pack) by hooking
// ScreenController::handleEvent. The function is found through RTTI (the vtable of "16ScreenController", slot 4)
// with the preloader's resolver, so no byte signature is needed. The event layout (type at +0, FNV-1a hash of the
// button id at +8, state at +0x11) is what BedrockReplay (MIT) uses; the optional event log shows if it still holds.
#pragma once
#include <cstdint>
#include <cstring>
#include <string_view>

namespace nb::screen {

constexpr uint32_t fnv1a(std::string_view s) {
    uint32_t h = 2166136261u;
    for (char c : s) {
        h ^= static_cast<uint8_t>(c);
        h *= 16777619u;
    }
    return h;
}

constexpr uint32_t kOpenButton = fnv1a("button.notebook_open");
constexpr uint32_t kConsumeAndRefreshFocus = (1u << 5) | (1u << 3);

struct ButtonEvent {
    uint32_t id;
    int8_t state;
};

// Reads the button part of a ScreenEvent. Returns false for events that are not button events.
inline bool parseButtonEvent(const void* ev, ButtonEvent& out) {
    if (!ev) return false;
    const auto* p = static_cast<const uint8_t*>(ev);
    int32_t type;
    std::memcpy(&type, p, sizeof(type));
    if (type != 1) return false;
    std::memcpy(&out.id, p + 0x8, sizeof(out.id));
    out.state = static_cast<int8_t>(p[0x11]);
    return true;
}

}  // namespace nb::screen
