# AGENTS.md — PicoQuestBridge

## 1. Project Goal

**PicoQuestBridge** (by **caiow**) is a runtime compatibility layer designed to run unmodified **Meta Quest 1 / 2** APKs natively on the **Pico Neo 3** (Snapdragon XR2, `arm64-v8a`, Android 10/12, PICO OS) **without decompiling, patching, or re-signing the APKs**.

The project combines Java/ART interception (via **Vector / LSPosed** Xposed API) with C++20 native interception (via **Zygisk v4**), managed by a **Kotlin + Jetpack Compose** Android application and packaged as a flashable **Magisk / KernelSU** module (`PicoQuestBridge-v<version>.zip`).

---

## 2. High-Level Architecture

Responsibilities are strictly split across three layers:

1. **Java / ART Layer (Xposed Module via Vector / LSPosed):**
   - Injects PICO OS VR metadata (`pvr.app.type = "vr"`, `pvr.display.orientation = 180`, `enable_cpt = 1`) into system services (`android`, `com.picovr.systemext`, `com.picoxr.xrshell`, `com.pvr.vrshell`, `com.pvr.appmanager`) so PICO OS launches Quest games on native VR Display 0 instead of a 2D virtual display.
   - Spoofs `android.os.Build` (`Quest 2 / hollywood` or `Quest 1 / monterey`), `android.os.SystemProperties`, and `PackageManager` metadata.
   - Simulates offline Meta Horizon OS v210 services (`MetaServicesSimulator`, `MetaServiceBinders`, `MetaOsCatalog`), injects `pico_quest_helpers.dex` (`com.oculus.os.*` stubs, PICO OpenXR IPC, `InputBridge`), and bypasses Java `OculusPlatformSDK` entitlement checks.
2. **Native Layer (Zygisk v4 C++20 / NDK):**
   - Active only in enabled game processes (`uid >= 10000` and enabled in config; immediately calls `DLCLOSE_MODULE_LIBRARY` everywhere else).
   - Hooks `dlopen`, `android_dlopen_ext`, `dlsym`, and `__system_property_get` via Zygisk PLT hooks (`pltHookRegister`/`pltHookCommit`) on `kZygiskInitTargets` plus a custom ELF64 PLT/GOT patcher (`dl_iterate_phdr`) on `kElfPatchTargets`, `kEngineOpenxrPatchTargets`, and dynamically discovered app-owned `.so` libraries whose `DT_NEEDED` references Quest XR/OVR/VrApi libs, with `__loader_dlopen` / `__loader_android_dlopen_ext` / `__loader_dlsym` caller-namespace forwarding.
   - Redirects proprietary Meta libraries (`libopenxr_loader.so`, `libovrplatformloader*.so`, `libOVRPlugin.so`, `libpxrplatformloader.so`, `libvrapi.so`) and statically linked `xr*`/`ovr*`/`ovrp*`/`vrapi_*` PLT/GOT slots to isolated `libpqb_*.so` / `libpico_vrapi_shim.so` shims in `/system/lib64/` loaded with `RTLD_LOCAL`, automatically invoking `JNI_OnLoad(JavaVM*, nullptr)` on platform shims and guarding `libpqb_ovrplatform.so`'s `strcasestr` vendor check.
   - Wraps OpenXR loader exports (`openxr_wrap_proc_addr`, `openxr_on_loader_loaded`) to support input remapping, grip/trigger swap, pose offsets, `XR_FB_render_model`, and an in-VR 6DoF Vulkan controller overlay (`vk_overlay.cpp`, `controller_mesh.cpp`), plus an opt-in Vulkan `vkCreateRenderPass` / `vkCreateRenderPass2` hook (`fixVulkanLoadOp`) to rewrite color `VK_ATTACHMENT_LOAD_OP_DONT_CARE` to `LOAD` on Adreno 650.
3. **Manager App (Kotlin + Jetpack Compose / Material 3):**
   - Detects installed Quest APKs, manages per-game profiles, synchronizes configuration via root (`su -c`) and `Settings.Global` / `XSharedPreferences`, provides optional PICO controller haptics (`PicoHaptics` / `OSUIHelper`), and displays unified real-time Zygisk + Xposed diagnostic logs.

---

## 3. Repository Structure

### Root & Build
- `build.version`: Single source of truth for the current `MAJOR.MINOR.PATCH` version (auto-incremented by `build.ps1`).
- `build.ps1`: Windows PowerShell build script (no WSL). Compiles native libs via CMake/Ninja/NDK, patches ELF `DT_SONAME`/`DT_NEEDED` with `tools/patch_soname.py` (LIEF), builds `dist/pico_helpers.dex` via `tools/build_helpers.py`, runs Gradle `assembleRelease`, and packages `PicoQuestBridge-v<version>.zip` via `tools/make_zip.py`.
- `build.sh`: Linux/WSL equivalent. Downloads OVRPort runtime libraries if needed (`OVRPORT_VERSION` / `OVRPORT_LIBS`), compiles native libs, patches SONAMEs, builds helper DEX, runs Gradle `assembleRelease`, and packages the Magisk/KernelSU ZIP.
- `build.gradle.kts`, `settings.gradle.kts`, `gradle.properties`: Root Gradle configuration.

### Native Layer (`native/`)
- `native/CMakeLists.txt`: CMake build definition (`arm64-v8a`, C++20). Builds `pqb_common` (static), `zygisk_pico_quest` (shared, 16KB page-size aligned, links `pqb_common`, `log`, `dl`), and `pico_vrapi_shim` (shared, links imported `pxr_api`, `GLESv3`, `EGL`, `android`, `log`, `m`). The `BUILD_HOST_TESTS` option configures a host-only `pqb_config` target plus dependency-free executables under `native/tests/`. **Note:** No ShadowHook dependency.
- `native/zygisk/`:
  - `main.cpp` & `zygisk.hpp`: Zygisk v4 module entry (`preAppSpecialize` / `postAppSpecialize`) and Zygisk companion handler (serves config from `/data/local/tmp/pico_quest_bridge/`, checks `disable` flag, writes unified live/per-package/public logs).
  - `dlopen_hook.cpp` & `dlopen_hook.hpp`: Zygisk PLT hooks (`pltHookRegister`/`pltHookCommit`), custom ELF64 PLT/GOT patcher (`patch_loaded_target_elfs` via `dl_iterate_phdr`) with dynamic `DT_NEEDED` scanning for app-owned libraries (`xr*`, `ovr*`, `ovrp*`, `vrapi_*`), `__loader_dlopen` / `__loader_android_dlopen_ext` / `__loader_dlsym` caller-namespace forwarding, `RTLD_LOCAL` shim preloading with `JNI_OnLoad` (`set_dlopen_java_vm`), scoped `hook_ovrplatform_strcasestr` vendor guard, `dlsym` OpenXR wrapping (`openxr_wrap_proc_addr`), opt-in Vulkan `vkCreateRenderPass`/`vkCreateRenderPass2` `DONT_CARE -> LOAD` hook (`fixVulkanLoadOp`), and `__system_property_get` spoofing.
- `native/openxr_layer/`:
  - `openxr_layer.cpp` & `openxr_hooks.hpp`: Wraps OpenXR exports (`xrGetInstanceProcAddr`, `xrCreateInstance`, `xrCreateSession`, `xrEndFrame`, `xrSuggestInteractionProfileBindings`, `xrLocateSpace`, `xrSyncActions`, `xrGetActionState*`, `xrEnumerateRenderModelPathsFB`, `xrGetRenderModelPropertiesFB`, `xrLoadRenderModelFB`, etc.) for input remapping, pose offsets, and controller rendering.
  - `vk_overlay.cpp`, `vk_overlay.hpp`, `vk_overlay_shaders.hpp`: Vulkan 6DoF controller overlay renderer injected into `xrEndFrame`.
  - `controller_mesh.cpp` & `controller_mesh.hpp`: Parses native PICO system `.obj` controller meshes (converted from cm to meters) with a procedural fallback mesh.
  - `openxr_defs.hpp`, `xr_event_queue.{hpp,cpp}`, `xr_passthrough.{hpp,cpp}`, `xr_spatial_scene.{hpp,cpp}`, `xr_composition.{hpp,cpp}`, `xr_upscaler.{hpp,cpp}`, `vk_upscaler.{hpp,cpp}`, `gles_upscaler.{hpp,cpp}`, `xr_hand_tracking.{hpp,cpp}`, `xr_haptics_touch.{hpp,cpp}`, `xr_social_tracking.{hpp,cpp}`: ABI-exact OpenXR definitions and emulated/forwarded subsystems wired through `openxr_layer.cpp`; `shaders/` and `tools/compile_shaders.py` generate the validated SPIR-V upscaler shaders.
- `native/ovr_platform_shim/`:
  - `ovr_platform_types.hpp`, `ovr_platform_internal.hpp`, `ovr_platform_runtime.cpp`: Typed OVR message/payload handles and the thread-safe local request queue.
  - `ovr_platform_store.{hpp,cpp}`: Atomic per-app key/value persistence with validated path components and size limits.
  - `ovr_platform_hooks.hpp`, `ovr_platform_shim.cpp`: Non-entitlement Platform SDK routing (Cloud Storage, achievements, and their message getters) backed by the local store; all other symbols, including every `ovr_Entitlement_*`, remain pass-through to OVRPort.
- `native/vrapi_shim/`:
  - `vrapi_shim.c`, `libpxr_api.so`, `Headers/`: Translates legacy Oculus Mobile SDK (`libvrapi.so`) calls to PICO's native `pxr_*` API.
- `native/common/`:
  - `config.cpp` / `config.hpp`: Per-package JSON config parser and `InputRemapConfig` / `PackageConfig` structs.
  - `logger.cpp` / `logger.hpp`: Structured logging to `logcat` (`PicoQuestBridge`) and the Zygisk companion log stream.

### Android App, Xposed Module & Tests (`app/`)
- `app/build.gradle.kts`: Jetpack Compose, Material 3, Kotlinx Serialization, JUnit 4, and `compileOnly("de.robv.android.xposed:api:82")`.
- `app/src/main/AndroidManifest.xml` & `app/src/main/res/values/arrays.xml`: App declaration, Xposed metadata (`xposedmodule`, `xposedminversion`, `xposedscope`), and default scope (`com.picoquest.bridge`, `android`, `com.picovr.systemext`, `com.picoxr.xrshell`, `com.pvr.vrshell`, `com.pvr.appmanager`).
- `app/src/main/assets/xposed_init`: Registers `com.picoquest.bridge.xposed.PicoQuestXposedEntry`.
- `app/src/main/jniLibs/arm64-v8a/`: Gitignored build-staged `libpqb_*.so` OVRPort shims, `libpico_vrapi_shim.so`, and `libpqb_pxr_api.so` (generated by `build.ps1` / `build.sh`).
- `app/src/main/java/com/bytedance/osui/utils/OSUIHelper.java`: Optional PICO OS `libvibration.so` JNI wrapper for controller haptics.
- `app/src/main/java/com/picoquest/bridge/`:
  - `MainActivity.kt`: Compose UI entry point and navigation.
  - `data/Models.kt`: Serializable models (`SpoofProfile`, `ControllerRenderMode`, `ControllerInputSource`, `InputRemapConfig`, `PackageConfig`, `AppEntry`, `LogEntry`, `SystemStatus`).
  - `data/ConfigContract.kt`: Shared JSON serialization, size/count/package-name validation, and `Settings.Global` keys.
  - `data/RootBridge.kt`: Root (`su -c`) persistence, SELinux/permission setup, log reading, global toggle, and VR intent launching.
  - `ui/PicoHaptics.kt`: Safe Compose UI wrapper around `OSUIHelper`.
  - `ui/screens/AppListScreen.kt`, `GameConfigSheet.kt`, `DiagnosticsScreen.kt`: Manager UI screens.
  - `ui/components/Scrollbar.kt` & `ui/theme/Theme.kt`: Shared UI components and dark theme.
  - `xposed/PicoQuestXposedEntry.kt`: `IXposedHookLoadPackage` entry point (VR launch hooks in `android` and PICO shell packages, DEX injection, `Build` spoofing, Unity/Unreal hooks, `OculusPlatformSDK` bypass).
  - `xposed/MetaOsCatalog.kt`: Pure-Kotlin catalog of Meta Quest 2 Horizon OS v210 packages, exported services, ContentProvider authorities, system features, permissions, and system properties.
  - `xposed/MetaServiceBinders.kt`: In-process AIDL `Binder` stubs for `com.oculus.aidl.OVRServiceInterface`, `horizon.platform.service.aidl.IHzPlatformService`, and secondary Meta services.
  - `xposed/MetaServicesSimulator.kt`: Runtime Horizon OS simulator (`PackageManager`, `Context.bindService`/`startService`, `ContentResolver`, permissions, `SystemProperties`).
  - `xposed/ConfigSnapshotResolver.kt` & `XposedConfigReader.kt`: SELinux-safe config resolution cascade (`Settings.Global` -> `XSharedPreferences` -> `/data/local/tmp/pico_quest_bridge/enabled_packages.json` -> `/data/adb/pico_quest_bridge/enabled_packages.json`) with 400 ms caching and stale-snapshot retention.
  - `xposed/LaunchPackageStack.kt`: Thread-local / recent launch package tracker for resolving PICO OS VR launch decisions.
  - `xposed/XposedStatus.kt`: Hooked by `PicoQuestXposedEntry` to report **Vector ON** in the Manager UI.
- `app/src/test/java/com/picoquest/bridge/`:
  - `data/ConfigContractTest.kt`
  - `data/DiagnosticBundleTest.kt`
  - `xposed/ConfigSnapshotResolverTest.kt`
  - `xposed/LaunchPackageStackTest.kt`
  - `xposed/MetaOsCatalogTest.kt`
  - `ui/screens/ComposeScreensTest.kt`
- `native/tests/`: Host-only dependency-free C++ harness (`test_config.cpp`, `test_openxr_modules.cpp`, `test_ovr_platform_shim.cpp`, `test_logger.cpp`) configured by `BUILD_HOST_TESTS`.

### Tools & Helper DEX (`tools/`)
- `tools/patch_soname.py`: Uses LIEF to rewrite `DT_SONAME` and `DT_NEEDED` entries on staged `.so` shims.
- `tools/build_helpers.py`: Compiles `tools/helpers_src/` (`javac` + `d8`) into `pico_quest_helpers.dex`.
- `tools/make_zip.py`: Cross-platform flashable Magisk/KernelSU ZIP packager.
- `tools/helpers_src/`:
  - `com/oculus/os/*`: Java stubs (`AnalyticsEvent`, `DeviceAuth`, `DeviceAuthToken`, `PlatformIntegrityAttestation`, `PreferencesManager`, `SettingsManager`, `SettingsObserverCallback`, `UnifiedTelemetryLogger`, `Version`, `VrApiManager`).
  - `com/pico/xr/openxr_runtime/DriverLoader.java` & `com/pico/picoopenxr/ipc/Client.java`: PICO OpenXR runtime delegation helpers.
  - `com/picoquest/bridge/InputBridge.java`: Helper bridge for controller/input state.

### Magisk / KernelSU Packaging (`magisk/`)
- `module.prop`, `customize.sh`, `post-fs-data.sh`, `service.sh`, `META-INF/com/google/android/*`.

---

## 4. Critical Invariants & Constraints (DO NOT BREAK)

- **NEVER use ByteHook (`bytehook_hook_all`) in Zygisk:** Modifying PLT/GOT tables via ByteHook during `postAppSpecialize` conflicts with `lsplt::v2::CommitHook()` inside `/system/lib64/libzygisk.so`, causing an immediate `SIGSEGV` before app attachment. Use Zygisk's `pltHookRegister`/`pltHookCommit` on `kZygiskInitTargets` combined with the custom ELF64 PLT/GOT patcher (`patch_loaded_target_elfs`) in `native/zygisk/dlopen_hook.cpp`.
- **NEVER rely on `/data/adb/` for non-root process access:** `/data/adb/` has `0700` permissions and `u:object_r:adb_data_file:s0`. `untrusted_app` processes and Xposed hooks inside games receive `Permission denied` when traversing it.
  - Runtime configs and logs accessible to games/Xposed MUST live in `/data/local/tmp/pico_quest_bridge/` (`1777`/`0777` and `u:object_r:system_file:s0`, applied in `customize.sh`, `post-fs-data.sh`, `service.sh`, and `RootBridge.kt`).
  - Redirected `.so` libraries MUST come from a path readable and executable by the app's linker namespace (`/system/lib64/` via Magisk overlay or the APK's `nativeLibraryDir`).
- **`/system/etc/public.libraries.txt` (Android 10 `classloader-namespace`, `libpqb_*` isolation, and 32-bit anti-bootloop guard):**
  - The Bionic linker blocks loading `.so` files from `/system/lib64/` inside `classloader-namespace` unless both basename and `DT_SONAME` are listed in `/system/etc/public.libraries.txt`.
  - **CRITICAL 1 (32-bit Zygote & upgrades):** `libnativeloader.so` runs in both `zygote64` and 32-bit `zygote` (`app_process32`), preloads every entry without a bitness suffix, and on Android 10 supports **only** ` 64` or ` 32` (`nopreload` does NOT exist). Every 64-bit-only shim MUST use `<lib>.so 64`. `customize.sh` MUST prefer Magisk's mirror (`/sbin/.magisk/mirror/...`), strip old PQB entries via `grep -vE` (NEVER `awk`), add only `.so` files present in `$MODPATH/system/lib64/`, and abort if `libc.so` is missing. `post-fs-data.sh` also removes `public.libraries.txt` from the overlay if `libc.so` is ever missing.
  - **CRITICAL 2 (NEVER expose `libpxr_api.so` in `/system/lib64/` or `public.libraries.txt`):** PICO system apps (`com.pvr.vrshell`, `com.pico.developerhubservice`) bundle their own `libpxr_api.so`. Exposing `libpxr_api.so` in the public namespace hijacks their `dlopen` and causes `com.pvr.vrshell` to crash-loop (`m_UnityInterfaces` / `Pxr_getMainClientInfo`). Our copy MUST be named `libpqb_pxr_api.so` (`DT_SONAME = libpqb_pxr_api.so`), and `libpico_vrapi_shim.so` MUST have `DT_NEEDED = libpqb_pxr_api.so`. Permissions: `0644` + `u:object_r:system_file:s0` on `public.libraries.txt`, `0644` + `u:object_r:system_lib_file:s0` on `.so` files.
- **Linker Namespace Isolation & `RTLD_LOCAL` in `native/zygisk/dlopen_hook.cpp`:**
  - Preloading runs once per process (`std::once_flag`) and loads each shim with `(flags & ~RTLD_GLOBAL) | RTLD_LOCAL` by public name (`libpqb_*.so`, with fallback to `/system/lib64/` and `native_lib_dir`). NEVER use `RTLD_GLOBAL`, as shims export `JNI_OnLoad` and `xr*` symbols that pollute the global symbol table.
  - **CRITICAL (caller namespace forwarding):** For all non-redirected pass-through calls (e.g., `libunity.so` calling `dlopen(".../libUnityOpenXR.so")`), `hook_dlopen` and `hook_android_dlopen_ext` MUST capture `const void* caller = __builtin_return_address(0)` and forward to `__loader_dlopen` / `__loader_android_dlopen_ext` (resolved via `dlsym(RTLD_DEFAULT, ...)`). Without caller forwarding, Bionic uses the Zygisk module's `(default)` namespace and loads a duplicate `libUnityOpenXR.so` without `JNI_OnLoad` (`g_jniEnv == NULL`, `SIGSEGV` in `XRSDKPreInit`).
- **Mandatory PICO OS VR Mode (`system_server` + `systemext.apk` hooks):**
  - Without injecting `pvr.app.type = "vr"` and hooking `ExtActivityStartControllerImpl.calculateDisplayId` / `SystemExt.requestCreateVirtualDisplay` in `android` (`system_server`) and `ActivityStarterControl.handleStartActivityInner` / `AppManagerInternal.handleNewA2DTask` / `AppUtils.getStartMode` / `PvrDisplayUntil.is2DVrMode` in `com.picovr.systemext`, PICO OS treats Quest APKs as 2D apps (`createVirtualDisplay 1922x1082`).
- **Quest Intent Launching:** Not all Quest APKs declare `android.intent.category.LAUNCHER`; also resolve `com.oculus.intent.category.VR` and fall back to `UnityPlayerActivity` or the first exported `Activity`.
- **Reversible Global Kill-Switch:** Toggling **Bridge ACTIVE** writes/removes `/data/local/tmp/pico_quest_bridge/disable` (and updates `Settings.Global` / `XSharedPreferences`). When disabled, the Zygisk companion rejects the config (`DLCLOSE_MODULE_LIBRARY`), and `PicoQuestXposedEntry` returns immediately without hooking.
- **No OpenXR API Layer:** OVRPort's loader replaces the Khronos loader and does not export `xrCreateApiLayerInstance`. All OpenXR extensions, remapping, pose offsets, and overlay rendering MUST be implemented by wrapping loader exports via `openxr_wrap_proc_addr` / `openxr_on_loader_loaded` (`native/openxr_layer/`).
- **SELinux-Safe Config Cascade in `system_server`:** `XposedConfigReader` delegates to `ConfigSnapshotResolver`, resolving `Settings.Global` -> `XSharedPreferences("com.picoquest.bridge", "pqb_prefs")` -> `/data/local/tmp/pico_quest_bridge/enabled_packages.json` -> `/data/adb/pico_quest_bridge/enabled_packages.json` with 400 ms caching and stale-snapshot retention.
- **Helper DEX Injection (`pico_quest_helpers.dex`):** `tools/build_helpers.py` compiles `tools/helpers_src` into `/system/framework/pico_quest_helpers.dex` (`0644`, `u:object_r:system_file:s0`), which `PicoQuestXposedEntry.injectHelperDex` loads into enabled game `ClassLoader`s before `UnityPlayerActivity.onCreate`.
- **Preloaded Platform Shim `JNI_OnLoad` & Scoped `strcasestr` Guard:** `set_dlopen_java_vm(vm)` MUST be called from `postAppSpecialize` before `install_plt_hooks`, and `load_shim` MUST invoke `JNI_OnLoad(vm, nullptr)` once on newly loaded `libpqb_ovrplatform.so` and `libpqb_pxrplatform.so` (otherwise OVR platform calls crash with a null `JavaVM*`). `hook_ovrplatform_strcasestr` MUST remain scoped exclusively to `libpqb_ovrplatform.so`'s PLT so Quest spoofing does not misroute it to `libovrplatformloader_meta.so`.
- **Opt-In Vulkan RenderPass `loadOp` Hook (`fixVulkanLoadOp`):** MUST default to `false` in both Kotlin (`Models.kt`) and C++ (`config.hpp`/`config.cpp`), only intercept `vk*` symbols in `hook_dlsym` when enabled, and only rewrite `VK_ATTACHMENT_LOAD_OP_DONT_CARE` to `VK_ATTACHMENT_LOAD_OP_LOAD` on non-depth/stencil (color) attachments so unrelated games suffer zero overhead or regressions.
- **GPLv3 Compliance:** Never vendor GPLv3-licensed OVRPort binaries in Git source control; keep them build-time fetched/staged (`build.sh`/`build.ps1`) with complete upstream source links (`https://github.com/ovrport/app`), transparent SONAME patching (`tools/patch_soname.py`), and explicit GPLv3 attribution in `README.md`.
- **No Entitlement Interception in the Platform Shim:** `native/ovr_platform_shim` MUST never declare, export, or replace any `ovr_Entitlement_*` or authentication/credential symbol. Only non-entitlement platform APIs with verified ABI may be routed; everything else passes through to OVRPort. Platform data persists under the app-private `files/pqb_platform/` directory, never `/data/adb`.

---

## 5. Build, Test & Debug Commands

- **Build (Windows):**
  ```powershell
  .\build.ps1
  ```
- **Build (Linux / WSL):**
  ```bash
  ./build.sh
  ```
- **Run Unit Tests:**
  ```bash
  gradle testDebugUnitTest
  ```
- **Run Native Host Tests:**
  ```bash
  cmake -S native -B native/build-host -DBUILD_HOST_TESTS=ON
  cmake --build native/build-host
  ctest --test-dir native/build-host --output-on-failure
  ```
- **Check Undefined Symbols in Native Libraries:**
  ```bash
  $ANDROID_NDK_HOME/toolchains/llvm/prebuilt/*/bin/llvm-nm -D -u <file.so>
  ```
- **Monitor Device Logs (filtering PICO system spam):**
  ```bash
  adb logcat -c
  adb logcat Default:S Stationservice:S TeaLog:S *:I | grep -iE "PicoQuestBridge|zygisk|xposed|lsposed|openxr|vrapi|ovr|fatal|sigsegv|dlopen"
  ```

---

## 6. Development Conventions for Agents

- **100% English:** All source code, comments, UI strings, logs, documentation, and commit messages MUST be in English.
- **Zero Sensitive Data:** Never commit secrets, tokens, personal paths, or internal credentials. Keep module author attribution as **`caiow`**.
- **Complete, Compilable Code:** Never leave `TODO`s, placeholders, or stubbed-out functions in production paths.
- **Unified Log Tag:** Prefix all diagnostic `logcat` output with `PicoQuestBridge`.
- **Verify After Edits:** Whenever modifying native C++ or Kotlin/Java code, run unit tests (`testDebugUnitTest`) and the full build (`build.ps1` or `build.sh`) and fix all compiler/linker errors before finishing.
- **Reference Repos:** Any cloned reference repositories under `refs/` or `_refs/` are for technical study and build-time shim sourcing only—never package raw reference repos into the final `.zip`.
