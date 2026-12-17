// Link-time stand-in for LeviLauncher's libpreloader.so. Only the symbols the mod imports are defined;
// the real library provides them at runtime.
#include "pl/Input.hpp"
#include "pl/ModMenu.hpp"
#include "pl/memory/Hook.hpp"
#include "pl/memory/Vtable.hpp"
namespace pl::modmenu {
bool registerModule(const ModuleInfo&) { return false; }
void unregisterModule(std::string_view) {}
void submitDrawCommands(std::string_view, std::span<const DrawCommand>) {}
HudSurfaceSize getHudSurfaceSize() { return {}; }
bool registerFont(std::string_view, std::span<const unsigned char>) { return false; }
bool registerImage(std::string_view, std::span<const unsigned char>, int, int) { return false; }
bool registerButton(const ButtonInfo&) { return false; }
void unregisterButton(std::string_view) {}
}
namespace pl::input {
void registerTouchCallback(TouchCallback) {}
void registerKeyCallback(KeyCallback) {}
void registerTextInputCallback(TextInputCallback) {}
void showKeyboard() {}
void hideKeyboard() {}
}
namespace pl::memory {
int hook(FuncPtr, FuncPtr, FuncPtr*, HookPriority) { return -1; }
bool unhook(FuncPtr, FuncPtr) { return false; }
uintptr_t resolveVtableFunction(std::string_view, size_t, std::string_view) { return 0; }
}
