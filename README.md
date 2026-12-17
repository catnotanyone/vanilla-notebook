<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/logo-stroke-dark.png">
    <img src="docs/logo-stroke-light.png" alt="Vanilla Notebook" width="600">
  </picture>
</p>

# Vanilla Notebook (Bedrock, Android)

A small, vanilla-styled notebook for Minecraft Bedrock on Android. Note down
coordinates, write notes, and keep your books in the game's own style.

It is a native mod for [LeviLauncher](https://github.com/LiteLDev/LeviLauncher-Android)
and a port of the Fabric mod
[Minecraft-Vanilla-Notebook](https://forgejo.sillyjune.xyz/juniper/Minecraft-Vanilla-Notebook)
by Juniper (MIT, see `THIRD_PARTY_LICENSE_Vanilla-Notebook.txt`).

> Not an official Minecraft product. Not approved by or associated with Mojang
> or Microsoft.

## Install

1. Install [LeviLauncher](https://github.com/LiteLDev/LeviLauncher-Android).
2. Download the latest build from the Releases page.
3. Import it in LeviLauncher and enable it for your game version.

## Usage

Tap the notebook button on screen to open it, or press `;` if you are using a
keyboard.

<p align="center">
  <img src="docs/showcase/screenshot.jpg" alt="The notebook screen" width="600">
</p>

## Development

### Layout

| Path | What is in it |
| --- | --- |
| `mod/src/` | The mod itself, header-only apart from `Mod.cpp` (entry point). See the breakdown below. |
| `mod/third_party/` | `stb_image.h` (public domain / MIT, Sean Barrett). |
| `mod/tests/` | `host_test.cpp` and `TestData.hpp`: logic tests that run on any machine, no Android needed. |
| `mod/resources/` | Resource pack that LeviLauncher installs with the mod: book art in `textures/notebook/` and the bitmap font in `textures/notebook/font/`. They are copies of the vanilla files in their own folder, so nothing in the game is overridden. A re-textured pack at the vanilla paths wins over them. |
| `mod/stub/` | Link stub for `libpreloader.so`. |
| `mod/assets/` | Mod icon. |
| `mod/build.sh`, `mod/package.py` | Build `libNotebook.so` and package it for LeviLauncher. |
| `tools/` | Checks, UI preview and asset generation scripts. See [`tools/README.md`](tools/README.md). |
| `.github/workflows/` | CI build. |
| `lip.toml` | Package manifest. |

#### `mod/src/` at a glance

| Area | Files |
| --- | --- |
| Core logic | `Utf`, `Json`, `Book`, `Library`, `Notebook`, `Lang`, `LangData` |
| UI | `BookUi`, `TextBox`, `BitmapFont`, `ButtonIcon`, `ScreenHook`, `KeyboardMode`, `LauncherOverlay`, `UiTaskDex`, `UiThread` |
| Files and media | `Zip`, `BrArchive`, `Image`, `Resources`, `ResProbe`, `Fsb5`, `SoundPlayer` |
| Android glue | `JniUtil` |

#### `tools/` at a glance

Everything here runs on a normal computer or in Termux, without the NDK or a
phone. Full details are in [`tools/README.md`](tools/README.md).

| Tool | What it does |
| --- | --- |
| `fetch_deps.sh` | Downloads what the checks need into `.deps` (preloader headers, `jni.h`). Run once before `check.sh`. |
| `check.sh` | The whole check: host tests, the same under ASan + UBSan, a syntax check of `Mod.cpp` against the real preloader headers, and a packaging dry run. `--quick` runs only the host tests. |
| `preview.sh` | Renders the notebook screen to PNG with the pack's real art and font. Scenarios: `book`, `editing`, `empty`, `books`, `name`. |
| `gen_lang.py` | Generates `LangData.hpp` from the Java mod's language files. |
| `bundle_art.py`, `bundle_java_sprites.py` | Copy the vanilla book art and font, and the Java mod's scroll arrows, into the resource pack. |
| `sounds/` | `make_sounds.py` synthesises the notebook's own sounds. `fsb5_decode.py` decodes the game's `.fsb` sounds to WAV and is the reference for `Fsb5.hpp`. |
| `dex/make_dex.py` | Generates `UiTaskDex.hpp`, the tiny Java class that lets native code run things on the UI thread. |
| `fake_android/` | Stand-in NDK headers, only used by the syntax check. |

### Test

Any machine with a C++20 compiler:

```sh
g++ -std=c++20 -O2 -Wall -Wextra -Imod/src mod/tests/host_test.cpp -o /tmp/host_test -lz && /tmp/host_test
```

For the full check (sanitizers, syntax check against the real headers, packaging
dry run), fetch the dependencies once and run:

```sh
tools/fetch_deps.sh
tools/check.sh          # or: tools/check.sh --quick
```

The checks cannot run the game, so touch input, the launcher keyboard and the
overlay still need a test on a device.

### Build

Termux or Linux, NDK r28c:

```sh
git clone https://github.com/carnotanyone/vanilla-notebook
cd vanilla-notebook
git clone --depth 1 https://github.com/LiteLDev/preloader-android .deps/preloader-android
cd mod && NDK=/path/to/ndk sh build.sh && python3 package.py
# -> mod/build/Notebook.mcmod
```

## Contributing

If there is anything you would like to change or add, feel free to open a pull
request.

## License

See [`LICENSE`](LICENSE). Third-party code and assets are listed under Credits.

## Credits and licences

- Java mod Minecraft-Vanilla-Notebook by Juniper: MIT
  (`THIRD_PARTY_LICENSE_Vanilla-Notebook.txt`). Behaviour, layout numbers and
  translations.
- BedrockTools by RadiantByte (github.com/QYCottage/BedrockTools): the on-screen
  button recipe (SVG icon pair, accent preset, launcher overlay handling in
  `LauncherOverlay.hpp`) and the layout of the tiny `notebook.UiTask` dex
  (`UiTaskDex.hpp`) follow its `OverlayBridge` / zoom module.
- vgmstream (ISC): `Fsb5.hpp` is a port of its FADPCM decoder.
- stb_image: public domain / MIT.
