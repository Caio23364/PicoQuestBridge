# PicoQuestBridge [EXPERIMENTAL!!]

**PicoQuestBridge** (by **caiow**) is a runtime compatibility layer designed to run unmodified **Meta Quest 1 / 2** APKs natively on the **Pico Neo 3** (Snapdragon XR2, `arm64-v8a`, Android 10/12, PICO OS 5.12.2) **without decompiling, patching, or re-signing the APKs**.

---

## Key Features

- **Hybrid 3-Layer Architecture:**
  1. **Java / ART Layer (Vector / LSPosed Xposed Module):** Embedded directly inside `PicoQuestBridge.apk` (`xposedmodule=true`, `xposedminversion=93`).
  2. **Native C++20 Layer (Zygisk v4 Module):** Injects only into enabled game processes (immediately unloads via `DLCLOSE_MODULE_LIBRARY` everywhere else, and always skips `uid < 10000` system processes).
  3. **Manager App (Kotlin + Jetpack Compose / Material 3):** Compact 2D PICO OS dashboard for per-game configuration, system status badges (**Root**, **Zygisk**, **Vector**), VR launching, and live log diagnostics.
- **PICO OS Immersive VR Launch Override:** Hooks `system_server` (`android`), `com.picovr.systemext`, `com.picoxr.xrshell`, `com.pvr.vrshell`, and `com.pvr.appmanager` to inject `pvr.app.type=vr`, `pvr.display.orientation=180`, and `enable_cpt=1`, preventing PICO OS from opening Quest apps inside a 2D virtual window.
- **Device Spoofing & VR Metadata Injection:** Spoofs `android.os.Build` and `android.os.SystemProperties` (`Quest 2 / hollywood` or `Quest 1 / monterey`) and injects `com.oculus.supportedDevices` and `com.oculus.vr.focusaware` into `PackageManager`.
- **Offline Meta OS Services Simulation:**
  - `MetaServicesSimulator`, `MetaServiceBinders`, and `MetaOsCatalog` simulate Horizon OS v210 packages (`com.oculus.horizon`, `horizon.platform.service`, `horizon.platform.providers`, `com.oculus.ocms`, `com.oculus.guardian`, etc.), AIDL `Binder` transactions (`OVRServiceInterface`, `IHzPlatformService`), `ContentResolver` queries, and system permissions.
  - `pico_quest_helpers.dex` provides `com.oculus.os.*` stubs (`DeviceAuth`, `PreferencesManager`, `SettingsManager`, `VrApiManager`, etc.), PICO OpenXR IPC helpers, and `InputBridge`, plus Java `OculusPlatformSDK` entitlement bypass.
- **Native ELF64 PLT/GOT `dlopen` Hooking & `RTLD_LOCAL` Isolation:**
  - Hooks `dlopen` and `android_dlopen_ext` via Zygisk PLT hooks and a custom ELF64 PLT/GOT patcher (`dl_iterate_phdr`) with `__loader_dlopen` / `__loader_android_dlopen_ext` caller-namespace forwarding.
  - Redirects `libopenxr_loader.so`, `libovrplatformloader*.so`, `libOVRPlugin.so`, `libpxrplatformloader.so`, and `libvrapi.so` to isolated `libpqb_*.so` shims in `/system/lib64/` loaded with `RTLD_LOCAL`.
- **OpenXR Runtime Hooks & Input Remapping:**
  - Intercepts `dlsym` and `xrGetInstanceProcAddr` to wrap OpenXR calls on top of OVRPort's interaction profile translation (`/interaction_profiles/oculus/touch_controller` -> `/interaction_profiles/bytedance/pico_neo3_controller`).
  - Supports Grip/Trigger swap, full per-button remapping (`InputRemapConfig`), thumbstick swap/Y-inversion, trigger-to-touch bridging, and controller pitch/yaw/position offsets.
- **In-VR 6DoF Vulkan Controller Overlay & `XR_FB_render_model`:**
  - `vk_overlay.cpp` and `controller_mesh.cpp` render 6DoF controller meshes in `xrEndFrame` using native PICO system `.obj` controller models (with a procedural fallback mesh), alongside optional `XR_FB_render_model` support.
- **Legacy Oculus Mobile SDK (`VrApi`) Support:** Translates legacy `libvrapi.so` calls to PICO's native `PxrApi` via `libpico_vrapi_shim.so` -> `libpqb_pxr_api.so` (isolated from `com.pvr.vrshell` so system apps never crash).
- **Reversible Global Kill-Switch:** Instantly disable or re-enable the entire bridge from the UI or ADB without uninstalling or rebooting.
- **Native Controller Haptics & Unified Debug Log Viewer:** Optional PICO controller haptic feedback in the Manager UI (`OSUIHelper`) and a real-time unified log viewer (Zygisk + Xposed) with continuous file logging to `/sdcard/Download/PicoQuestBridge_log.txt`.

---

## Prerequisites

- **Headset:** Pico Neo 3 (`arm64-v8a`, Snapdragon XR2, PICO OS / Android 10 or 12) with an **unlocked bootloader**.
- **Root + Zygisk:**
  - **Magisk** (with **Zygisk** enabled), **or**
  - **KernelSU** + **ZygiskNext**.
- **Xposed Framework:** **LSPosed** or **Vector** (API 93+).

---

## Installation & Setup Guide

### Step 1: Flash the Module
1. Download or build `PicoQuestBridge-v<version>.zip` (and optionally `PicoQuestBridge-v<version>.apk`).
2. Open **Magisk** (or **KernelSU Manager**), go to **Modules -> Install from storage**, and select `PicoQuestBridge-v<version>.zip`.
3. **Reboot** the headset.
4. After rebooting, confirm the **PicoQuestBridge** app appears in your app drawer. If it does not appear automatically, install `PicoQuestBridge-v<version>.apk` manually via ADB:
   ```bash
   adb install -r PicoQuestBridge-v<version>.apk
   ```

### Step 2: Configure LSPosed / Vector Scope (Required for VR Mode)
1. Open **LSPosed** or **Vector** Manager.
2. Go to **Modules** and enable **PicoQuestBridge**.
3. Open the module **Scope** and make sure **all** of the following system packages are checked:
   - **`android`** (*System Framework / `system_server`*) — Decides whether an activity launches in VR Display 0 or a 2D virtual display.
   - **`com.picovr.systemext`** — PICO system extension service that enforces 2D vs VR launch policy (`handleStartActivityInner`, `handleNewA2DTask`).
   - **`com.picoxr.xrshell`** — PICO XR Shell package metadata queries.
   - **`com.pvr.vrshell`** — PICO VR Shell launcher and environment.
   - **`com.pvr.appmanager`** — PICO App Manager service.
   - **`com.picoquest.bridge`** — Required so the Manager app detects and displays the **Vector ON** status badge.
4. Also check **every Meta Quest game package** you want to run through the bridge.

### Step 3: Enable & Launch a Game
1. Open **PicoQuestBridge** on your headset.
2. Verify the top status badges show **Root**, **Zygisk**, and **Vector** as active.
3. Ensure the global **"Bridge ACTIVE"** switch is turned **ON**.
4. Find your installed Meta Quest APK in the app list and toggle its switch **ON**.
5. Tap the game card (or settings icon) to customize per-game options:
   - **Spoof Profile:** `Quest 2 (hollywood)`, `Quest 1 (monterey)`, or `Disabled`.
   - **Meta OS Services Simulation:** Keep enabled for games requiring Horizon OS / Entitlement / `com.oculus.os.*` APIs.
   - **OpenXR & Controller Options:** Grip/Trigger swap, button remapping, thumbstick options, pitch/yaw/Y/Z pose offsets, target refresh rate, foveation emulation, and **Controller Render Mode** (`Native Only`, `XR_FB_render_model`, `3D System Overlay`, or `Both`).
6. Tap **Launch in VR** to start the game directly on the native VR display.

---

## Global Reversible Toggle (ON / OFF)

You can turn the entire bridge off and back on at any time **without rebooting or uninstalling the module**:

- **From the UI:** Toggle the global **Bridge ACTIVE** switch on the main screen.
- **Via ADB:**
  ```bash
  # Disable the entire bridge immediately
  adb shell su -c "touch /data/local/tmp/pico_quest_bridge/disable"

  # Re-enable the bridge immediately
  adb shell su -c "rm -f /data/local/tmp/pico_quest_bridge/disable"
  ```
When disabled, the Zygisk companion rejects the config and unloads the module (`DLCLOSE_MODULE_LIBRARY`), and `PicoQuestXposedEntry` exits immediately without hooking `system_server`, PICO shell services, or any game.

---

## Controller Remapping, Pose Offsets & 6DoF Overlay

- **Input Remapping:** Per-game profiles support swapping hands, swapping thumbsticks, inverting thumbstick Y, bridging Trigger to Touch, and remapping Trigger, Grip, A/X, B/Y, Thumbstick Click, and Menu buttons.
- **Pose Offsets:** Adjust **Pitch (deg)**, **Yaw (deg)**, **Y Offset (m)**, and **Z Offset (m)** in the game's configuration sheet to align Touch controller grip/aim poses to the Pico Neo 3 controller ergonomics.
- **6DoF Vulkan Controller Overlay:** Set **Controller Render Mode** to **Overlay 3D** or **Both** to render native PICO controller meshes directly into `xrEndFrame` using Vulkan (automatically falls back to a procedural 3D mesh if system `.obj` files are unavailable).

---

## Debugging & Log Collection

- **In-App Debug Tab:** Open the **Debug** tab inside **PicoQuestBridge** to view unified **Zygisk + Xposed** logs in real time and toggle continuous file logging.
- **Log File on Device:**
  - `/sdcard/Download/PicoQuestBridge_log.txt` (also `/data/local/tmp/pico_quest_bridge/logs/pico_quest_bridge_live.txt` and per-package logs under `/data/local/tmp/pico_quest_bridge/logs/<package>.log`).
- **ADB Logcat:**
  ```bash
  adb logcat -c
  adb logcat Default:S Stationservice:S TeaLog:S *:I | grep -iE "PicoQuestBridge|zygisk|xposed|lsposed|openxr|vrapi|ovr|fatal|sigsegv|dlopen"
  ```

---

## Building from Source

### Prerequisites
- **JDK 17**
- **Android SDK** (Platform 35 / Build-Tools) & **Android NDK 26+** (`ANDROID_NDK_HOME` or installed under `$ANDROID_SDK_ROOT/ndk/`)
- **CMake 3.22.1** & **Ninja**
- **Python 3** with **`lief`** (`pip install lief`) for `tools/patch_soname.py`
- **Gradle 9.2.0** (cached in `~/.gradle/wrapper/dists` on Windows or `gradle` on PATH for Linux)

### OVRPort Runtime Libraries
Third-party **OVRPort** runtime shims (`libopenxr_loader.so`, `libopenxr_loader_pico.so`, `libovrplatformloader*.so`, `libpxrplatformloader.so`, `libOVRPlugin.so`) are **not vendored** in this repository.
- On **Linux / WSL (`build.sh`)**, the script automatically downloads `libraries.zip` (default `OVRPORT_VERSION=3.4.3-aa54c3f`) from the official OVRPort release index (`https://ovrp.crx.moe/api/v1/releases/index`) into `.ovrport-cache/`.
- On **Windows (`build.ps1`)** or offline builds, place extracted `arm64-v8a` OVRPort libraries in `refs/ovrport-libs/<version>/lib/arm64-v8a` or set the `OVRPORT_LIBS` environment variable:
  ```powershell
  $env:OVRPORT_LIBS = "D:\path\to\libraries\lib\arm64-v8a"
  .\build.ps1
  ```
  ```bash
  OVRPORT_LIBS=/path/to/libraries/lib/arm64-v8a ./build.sh
  ```

### Build Commands
- **Windows (PowerShell):**
  ```powershell
  .\build.ps1
  ```
- **Linux / WSL:**
  ```bash
  ./build.sh
  ```
Both produce `PicoQuestBridge-v<version>.zip` and `PicoQuestBridge-v<version>.apk` in the repository root.

### Running Unit Tests
```bash
gradle testDebugUnitTest
```

---

## Troubleshooting FAQ

- **Game opens as a 2D window instead of immersive VR:**
  - Confirm `android`, `com.picovr.systemext`, `com.picoxr.xrshell`, `com.pvr.vrshell`, `com.pvr.appmanager`, and the game package are **all** checked in LSPosed/Vector scope.
  - Ensure **Bridge ACTIVE** is ON and the game's switch is ON, then force-stop the game before relaunching.
- **Controllers are invisible or misaligned:**
  - Switch **Controller Render Mode** to **Overlay 3D** or **Both** in the game's config sheet.
  - Tune **Pitch**, **Yaw**, **Y**, and **Z** offsets to match the game's expected grip angle.
- **Game crashes or hangs checking Meta services / entitlement:**
  - Enable **Simulate Meta Services** in the game's config sheet and verify `com.oculus.os.*` helper injection logs (`[Xposed][DexInject]` and `[Xposed][MetaSvc]`) in the Debug tab.
- **Bootloop after flashing or updating:**
  - Boot into **Magisk Safe Mode** (or disable modules via TWRP/recovery by touching `/data/adb/modules/pico_quest_bridge/disable` or removing `/data/adb/modules/pico_quest_bridge`).
  - Note: `customize.sh` and `post-fs-data.sh` include an anti-bootloop guard that removes `public.libraries.txt` from the module overlay if `libc.so` is ever missing.

---

## Disclaimer

PicoQuestBridge is a runtime compatibility layer intended solely for running **legally obtained** Meta Quest applications you own on your own Pico Neo 3 hardware. This repository does not include any copyrighted Meta Quest firmware, APKs, or proprietary Oculus system images. Third-party OVRPort runtime binaries are licensed under **GPLv3** and are fetched/staged at build time rather than vendored in source control.

---

## Credits & Acknowledgments

PicoQuestBridge builds on the shoulders of many open-source projects, references, and SDKs:

- **[OVRPort (`ovrport/app`)](https://github.com/ovrport/app)** ([Release Index](https://ovrp.crx.moe/api/v1/releases/index)) — Primary compatibility reference and runtime shims (`libopenxr_loader`, `libovrplatformloader`, `libOVRPlugin`, `libpxrplatformloader`, OpenXR/controller profile translation).
- **[pico-resfix (`hhhbwc/pico-resfix`)](https://github.com/hhhbwc/pico-resfix)** — Reference for PICO OS Xposed/LSPosed hooking patterns, display/resolution handling, and PICO system internals.
- **[Pico2DockAndroid (`chaixshot/Pico2DockAndroid`)](https://github.com/chaixshot/Pico2DockAndroid)** — Reference for PICO OS 2D dock/window metadata (`pvr.2dtovr.mode`, `pico.vr.position`, `isPUI`, `pvr.vrshell.mode`) and native PICO controller haptics (`OSUIHelper` / `libvibration.so`).
- **[Magisk & Zygisk (`topjohnwu/Magisk`)](https://github.com/topjohnwu/Magisk)** — Root framework, Magic Mount overlay, and Zygisk v4 API (`zygisk.hpp`, John "topjohnwu" Wu).
- **[KernelSU (`tiann/KernelSU`)](https://github.com/tiann/KernelSU)** & **[ZygiskNext (`Dr-TSNG/ZygiskNext`)](https://github.com/Dr-TSNG/ZygiskNext)** — Kernel-based root and standalone Zygisk runtime support.
- **[LSPosed (`LSPosed/LSPosed`)](https://github.com/LSPosed/LSPosed)** / **Vector** & **[Xposed Framework (`rovo89/XposedBridge`)](https://github.com/rovo89/XposedBridge)** — ART/Java hooking framework.
- **[ByteDance ShadowHook (`bytedance/android-inline-hook`)](https://github.com/bytedance/android-inline-hook)** — Reference and prior inline hooking architecture for Android ART/Zygisk processes.
- **[Khronos OpenXR](https://www.khronos.org/openxr/) & [Vulkan](https://www.vulkan.org/)** ([`KhronosGroup/OpenXR-SDK`](https://github.com/KhronosGroup/OpenXR-SDK), [`KhronosGroup/Vulkan-Docs`](https://github.com/KhronosGroup/Vulkan-Docs)) — OpenXR specification, interaction profiles, and Vulkan graphics API used for the in-VR overlay.
- **PICO Native XR SDK (`PxrApi`)** — ByteDance / PICO — Native PXR SDK headers used for the legacy `VrApi` shim.
- **Oculus Mobile SDK (`VrApi`)** — Meta / Facebook Technologies, LLC — `VrApi_Config.h` reference definitions and Quest OS service interface study.
- **[LIEF (`lief-project/LIEF`)](https://github.com/lief-project/LIEF)** — ELF `DT_SONAME` / `DT_NEEDED` patching in `tools/patch_soname.py`.
- **Android Jetpack Compose, Material 3 & Kotlinx** — Google / JetBrains — Manager app UI and serialization stack.
- **Author:** **[caiow](https://github.com/Caio23364/PicoQuestBridge)**
