# NarutoStormRevolutioniOS

**Naruto Shippuden: Ultimate Ninja Storm Revolution for Xbox 360, statically recompiled to native ARM64 for iOS with direct Metal rendering.**

ReXGlue translates the game's executable. The app reads stages, movies and sound from the player's own disc image. This repository contains the build scripts, host code and patches. Keep the image, generated sources, compiled app, signing material and shader recordings private.

The game is also in [Xenith](https://github.com/ibuhs/Xenith), one app for all of these ports.

## Contents

[Status](#status) · [How it works](#how-it-works) · [What you need](#what-you-need) · [Build](#build) · [Install and run](#install-and-run) · [Controls](#controls-hud-and-settings) · [Performance](#performance) · [Technical notes](#technical-notes) · [Repository layout](#repository-layout) · [License](#license)

## Status

| Area | Observed behavior |
| --- | --- |
| macOS | Intro movie, title, save data created at the first start and loaded after a restart, the game mode menu, Free Battle (VS Battle, Team Match, 1P VS COM and COM VS COM), character and stage select, and Ninja World Tournament from its opening film into free roaming on the island. COM VS COM Team Matches with random teams were played on all 39 stages, about 3 to 4 minutes each. The renderer paused and resumed |
| Online Battle and parts of Ninja World Tournament | Not available: the game says they need Xbox Live |
| iPhone Duo | First launch, 3.5 minutes on a warm phone (heat 2 throughout): recorded shaders built, then 30 FPS in 15 of 19 windows and at least 28.7 in all; no crash |
| Disc | The executable's hash verified |

### Known issues

- Two COM VS COM matches crashed on the Mac, one as a match ended and one as the next began, with a model drawn while one of its textures was not in the game's texture table. The app now skips such a draw for one frame (see [Missing textures](#missing-textures)); the rest of the 39 stages played without a crash, and the skip was not needed in them.
- Ninja Escapades and Survival, Tournament and League in Free Battle were not opened.

## How it works

```mermaid
flowchart LR
  ISO[Game disc] --> V[Verify and stage]
  V --> X[Default.xex]
  X --> R[ReXGlue] --> C[C++] --> A[ARM64 app]
  ISO --> A
  A --> M[XeniOS Metal renderer]
```

| Component | Role |
| --- | --- |
| CPU | ReXGlue 0.13.1 translates PowerPC functions ahead of time |
| GPU | The Metal driver translates Xbox 360 shaders and records pipelines |
| System | The patched runtime handles guest memory, files and input. RemoteIO plays sound on iOS |

## What you need

Use an Apple Silicon Mac with Xcode, the iPhoneOS SDK, CMake 3.25 or later, Ninja, Python 3, the ReXGlue 0.13.1 ARM64 SDK, MoltenVK and a Release Ninja build of XeniOS. The Metal driver requires iOS 26 or later. Use your own development signing identity and provisioning profile.

### Verified disc revision

| Title ID | Media ID | Version | Executable |
| --- | --- | --- | --- |
| 4E4D0868 | 29E320A9 | 0.0.0.4 | `Default.xex` |

[disc-manifest.json](disc-manifest.json) pins the executable's SHA-256.

## Build

Run from the project root. Use a private working directory under `local/`.

### 1. Translate the game code

```sh
rexglue_sdk='/path/to/extracted/rexglue-sdk'
iso='/path/to/Naruto Shippuden Ultimate Ninja Storm Revolution.iso'
python3 stage.py "$iso"
(cd local && "$rexglue_sdk/bin/rexglue" codegen nunsr_manifest.toml)
```

`stage.py` verifies the disc and extracts `Default.xex`. Codegen translates it into 256 C++ files with 41,066 functions.

### 2. Build the iOS runtime

The released ReXGlue 0.13.1 libraries target macOS, so the runtime is built from source with the [runtime patches](runtime-patches) applied. Set `moltenvk_ios` to the full path of `static/MoltenVK.xcframework/ios-arm64/libMoltenVK.a` in the MoltenVK package.

```sh
git clone --branch v0.13.1 --recurse-submodules \
  https://github.com/rexglue/rexglue-sdk.git local/rexglue-source
for patch in runtime-patches/*.patch; do
  git -C local/rexglue-source apply "$PWD/$patch" || exit 1
done
moltenvk_ios='/path/to/ios-arm64/libMoltenVK.a'
ios_sdk=$(xcrun --sdk iphoneos --show-sdk-path)
cmake -S local/rexglue-source -B local/rexglue-source/out/build/ios-arm64 -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
  -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DCMAKE_MACOSX_BUNDLE=OFF \
  -DCMAKE_BUILD_TYPE=Release -DREXGLUE_BUILD_TESTS=OFF -DREXGLUE_ENABLE_TRACY=OFF \
  -DIconv_IS_BUILT_IN=OFF -DIconv_LIBRARY="$ios_sdk/usr/lib/libiconv.tbd" \
  -DREXGLUE_IOS_MOLTENVK_LIBRARY="$moltenvk_ios"
cmake --build local/rexglue-source/out/build/ios-arm64 --parallel 8 --target \
  rexapp rexxam rexxbdm rexfilesystem rexapu rexhid rexui rexgpu-xenos-vulkan \
  rexapu-sdl3 rexhid-sdl3 rexui-sdl3
```

The app expects the finished `.dylib` files in `local/rexglue-source/out/ios-arm64`.

### 3. Build the Metal driver

Build XeniOS for iOS first. The driver applies the [renderer patches](metal-driver/patches) to local copies of the affected source files.

```sh
XENIOS_SOURCE='/path/to/XeniOS' \
XENIOS_BUILD='/path/to/XeniOS/ios-release-build' \
REXGLUE_SDK="$rexglue_sdk" \
  metal-driver/build-ios.sh
```

The result is `local/xenios-gpu/ios/librexgpu-xenos-metal.dylib`.

### 4. Build the app

```sh
cmake -S ios-app -B local/build-ios -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
  -DCMAKE_BUILD_TYPE=Release -DREXGLUE_RECOMP_OPTIMIZATION=O1 \
  -DREXGLUE_SDK="$rexglue_sdk" -DREXGLUE_IOS_SOURCE="$PWD/local/rexglue-source" \
  -DNUNSR_METAL_DRIVER="$PWD/local/xenios-gpu/ios/librexgpu-xenos-metal.dylib"
cmake --build local/build-ios --parallel 8
```

Place your own recorded `4E4D0868.xsh` and `4E4D0868.metal.xpso` in `local/shader-store/` before configuring to bundle them. Without recordings the app builds each pipeline on first use. See [Shader compilation](#shader-compilation).

### Windowed macOS build for testing

Build XeniOS for macOS with Ninja and LTO disabled. Set `XENIOS_SOURCE` and `XENIOS_BUILD` to the source and Mac build directories, respectively.

```sh
REXGLUE_SDK="$rexglue_sdk" sh metal-driver/build-mac.sh
cmake -S local -B local/build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DREXGLUE_RECOMP_OPTIMIZATION=O1 \
  -Drexglue_DIR="$rexglue_sdk/lib/cmake/rexglue"
cmake --build local/build-mac --parallel 8
cp local/xenios-gpu/librexgpu-xenos-metal.dylib local/build-mac/
mkdir -p local/mac-run
local/build-mac/nunsr --app.root="$PWD/local/mac-run" --title.game_root="$iso" \
  --gpu.driver=metal --apu.mute=true --ui.fullscreen=false --hid.shared_pads=true \
  --kernel.headless=true
```

`NUNSR_INPUT=<file>` attaches a scripted gamepad that plays the commands written to that file ([input_script.cpp](mac-app/input_script.cpp)).

## Install and run

Sign the libraries in `local/build-ios/nunsr.app/Frameworks` first. Embed a development profile for `org.nunsrrecomp.ios` and sign the app with matching entitlements. Install the signed app on the provisioned device. Use Finder file sharing to put the disc in the app's Documents folder as `Naruto Shippuden Ultimate Ninja Storm Revolution.iso` (keep the spaces).

## Controls, HUD and settings

Use a gamepad or the touch controls. Press Start at the title. The first start asks whether to create save data; answer Yes. The overlay includes a movable control layout, Fit and Fill modes, frame rate, memory and thermal status.

In Settings, **Background shader compilation** takes effect after fully closing and reopening the game. It defaults to off. Turning it on can reduce pauses when new effects appear, but some draws still have to wait and effects can briefly look wrong. Both modes prebuild recorded pipelines at launch.

## Performance

The game caps itself at 30 frames per second in fights and menus.

On an iPhone Duo, the app's first launch lasted 3.5 minutes on a warm phone (heat 2 from start to end). The 610 recorded pipelines were built in 8.6 seconds behind **Preparing shaders**. Of the 19 windows of 300 frames after that, 15 measured 29.9 FPS or more and the lowest two 28.7; the mean was 29.8. The longest frame was 482 ms, the GPU at most 39% busy, about one processor core in use (0.8 to 1.3), and Metal used at most 774 MB with 2.6 GB left. The session drew 8 pipelines the Mac had not recorded. No frame was skipped for a missing texture.

On an Apple Silicon Mac, muted, a 100-minute session played COM VS COM Team Matches with random teams on the last 25 of the 39 stages, one after another. Of 592 windows of 300 frames, 503 measured 29.9 FPS or more and 576 measured 28 or more; the mean was 29.74 FPS. The slowest windows held stage loads and the first use of new shaders. The GPU was at most 17% busy, and the process used at most 2.0 GB. When other programs loaded the Mac heavily, fights fell to 14–26 FPS with the GPU still 5% busy.

## Technical notes

The [manifest](nunsr_manifest.toml) maps the C runtime's register save and restore (`setjmp` at `0x828F89C0`, `longjmp` at `0x828F8C90`, found by their `r13` store and load) and translates `vexptefp` exactly. [game_fixes.cpp](game_fixes.cpp) holds the hooks below. The hosts start the game with `--kernel.headless=true`.

### Waiting for the GPU

The XDK Direct3D library waits for the GPU in loops that call `sub_827822E0`, which pauses with `db16cyc` instructions. Those translate to nothing, so a waiting thread would spin a core. The hook yields during the first millisecond of a wait and then sleeps 0.1 ms per check, as in the Devil May Cry 4 and Naruto Storm 3 ports.

### Missing textures

`sub_8283D7B0` and `sub_8283D4F0` each set up one model draw. They walk the draw's texture bindings, look each texture up by its key in a locked global table (`sub_8282B0B0`), and call a method of the result without checking it. Two COM VS COM matches on the Mac crashed there with a null read, once in each function: once as a match ended and once as the next began. A texture had already left the table, or not yet entered it, while a model was still drawn with it. The threads run with other timings than on the console. The hooks resolve the textures first, as the functions themselves do first, and skip a draw with a missing texture for that frame, with a `Draw skipped` line in the log.

### Thread names

The game names threads from outside, through the `SetThreadName` exception (`sub_8290E7C8`). In the runtime a new thread stores its own first name before it enters guest code; when both happen at the same moment, the same string is freed twice. A name that arrives before the thread has reached its XAPI entry (`sub_8290E8D0`) is dropped, as in the Naruto Storm 3 port.

### Shader compilation

The app merges bundled recordings into its cache and displays **Preparing shaders** while Metal builds stored pipelines. A previously unseen shader can pause the game on first use. On macOS the store is under `~/Library/Caches/rexgpu-xenos-metal/shaders/shareable/`. Use [the merge tool](tools/merge_shader_store.py) with only this title's recordings. Keep the files private because they contain game code. The recordings of the Mac session above hold 166 shaders and 610 pipelines; the phone's first session added 8 pipelines.

### Leaving the app

On iOS the app asks the Metal driver to finish its work and stop (`RexMetalSetPaused`) when it loses the foreground, and resumes it on return. On the Mac the scripted gamepad makes the same call: pauses of 5 s, 0.2 s, 0.1 s and 45 s each reported the GPU idle, and play went on at 30.0 FPS afterwards.

### Runtime patches

| Patch | Purpose |
| --- | --- |
| [0001](runtime-patches/0001-darwin-vm-region.patch) | Memory region queries on Darwin |
| [0002](runtime-patches/0002-ios-runtime-build.patch) | Build the runtime libraries for iPhoneOS |
| [0003](runtime-patches/0003-ios-metal-presentation.patch) | Present through the UIKit window's Metal layer |
| [0004](runtime-patches/0004-ios-guest-memory.patch) | Guest memory backing on iOS |
| [0005](runtime-patches/0005-stream-large-disc-images.patch) | Read large disc images in chunks when a whole-file mapping fails |
| [0006](runtime-patches/0006-ios-gpu-timing.patch) | GPU timing for the HUD |
| [0007](runtime-patches/0007-sdl-display-pixel-density.patch) | Selectable output pixel density |
| [0008](runtime-patches/0008-integer-resolve-destinations.patch) | Correct integer-format render-target copies |
| [0009](runtime-patches/0009-readback-size-limit.patch) | `gpu.xenos.readback_resolve_max_kb` |
| [0010](runtime-patches/0010-idle-yield-sleep.patch) | Idle workers sleep instead of spinning |
| [0011](runtime-patches/0011-guest-memory-uploads-at-submission-start.patch) | `gpu.vulkan.upload_guest_memory_at_submission_start` |
| [0012](runtime-patches/0012-pause-gpu-while-inactive.patch) | Stop GPU work while the app is not active |
| [0013](runtime-patches/0013-resolve-to-texture.patch) | `gpu.xenos.resolve_to_texture` |
| [0014](runtime-patches/0014-no-placeholder-pipelines.patch) | No render-thread stalls for shader compilation |
| [0015](runtime-patches/0015-reset-gpu-ring-on-initialization.patch) | Reset both GPU ring positions when a ring is initialized again |
| [0016](runtime-patches/0016-memexport-readback-changed-words.patch) | Copy back only the words a shader export changed |
| [0017](runtime-patches/0017-stream-large-packages.patch) | Read large STFS packages in chunks when a whole-file mapping fails |

Patches 0008, 0009 and 0011–0016 apply to the Vulkan fallback. On Metal, the app calls `RexMetalSetPaused` when it loses foreground access.

## Repository layout

| Path | Contents |
| --- | --- |
| `ios-app/`, `ios-cpu/` | UIKit host, controls, audio and CPU build |
| `mac-app/` | Windowed test host and scripted SDL gamepad |
| `metal-driver/` | Renderer adapter, patches and build scripts |
| `tools/`, `templates/` | Disc verification, shader merging and registration template |
| `game_fixes.cpp` | Hooks into the translated code |
| `local/` | Ignored private build files |

## License

The runtime patches and registration template retain the [ReXGlue license](third-party/ReXGlue-LICENSE). The driver headers mirror XeniOS and Xenia interfaces and retain their [license notice](third-party/XeniOS-LICENSE). The game and its assets belong to their respective owners.
