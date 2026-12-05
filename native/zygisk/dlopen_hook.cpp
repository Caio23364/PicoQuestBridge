#include "dlopen_hook.hpp"
#include "logger.hpp"

#include <android/dlext.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <mutex>
#include <shadowhook.h>
#include <string>
#include <sys/stat.h>
#include <unordered_map>
#include <unistd.h>
#include <vector>

namespace pqb {

namespace {

constexpr const char* TAG = "NativeHooks";

PackageConfig g_config;
// nativeLibraryDir of the manager APK (from the companion). Only used when the
// /system/lib64 overlay copy is absent.
std::string g_native_lib_dir;
std::mutex g_cache_mutex;
std::mutex g_preload_mutex;
std::unordered_map<std::string, void*> g_handle_cache;
std::atomic<bool> g_ovrport_preloaded{false};
std::atomic<bool> g_pxr_loaded{false};
thread_local bool g_in_redirect = false;
bool g_hooks_installed = false;

bool ends_with(const char* str, const char* suffix) {
    if (!str || !suffix) return false;
    size_t len_str = std::strlen(str);
    size_t len_suf = std::strlen(suffix);
    if (len_suf > len_str) return false;
    return std::strcmp(str + len_str - len_suf, suffix) == 0;
}

bool match_library_name(const char* filename, const char* target_soname) {
    if (!filename || !target_soname) return false;
    if (std::strcmp(filename, target_soname) == 0) return true;
    std::string slash_name = std::string("/") + target_soname;
    return ends_with(filename, slash_name.c_str());
}

// Libraries that must NEVER be touched: system, linker, ART, Zygisk and Xposed
// frameworks. Passing them straight through avoids reentrancy and, crucially,
// any interaction with Zygisk's own hook bookkeeping.
bool is_system_library(const char* filename) {
    if (!filename) return true;
    static const char* kPrefixes[] = {
        "/system/", "/apex/", "/vendor/", "/product/", "/odm/", "/data/adb/",
    };
    for (const char* p : kPrefixes) {
        if (std::strncmp(filename, p, std::strlen(p)) == 0) return true;
    }
    static const char* kSonameHints[] = {
        "libzygisk.so", "liblsposed.so", "liblspd.so", "libart.so", "libartbase.so",
        "libc.so", "libdl.so", "linker", "linker64", "libm.so", "liblog.so",
        "libandroid_runtime.so", "libbinder.so", "libutils.so", "libbase.so",
        "libshadowhook.so", "libc++.so", "libnativehelper.so", "libnativeloader.so",
    };
    for (const char* hint : kSonameHints) {
        if (ends_with(filename, hint)) return true;
    }
    return false;
}

struct RedirectTarget {
    std::string shim_basename;  // e.g. libpqb_openxr_pico.so
    const char* soname = nullptr;
    bool preload_pxr = false;
    bool preload_ovrplugin_deps = false;
};

bool resolve_redirect(const char* filename, RedirectTarget& out) {
    if (!filename) return false;

    if (match_library_name(filename, "libopenxr_loader.so")) {
        out.shim_basename = "libpqb_ovrport_openxr.so";
        out.soname = "libopenxr_loader.so";
        return true;
    }
    if (match_library_name(filename, "libopenxr_loader_pico.so")) {
        out.shim_basename = "libpqb_openxr_pico.so";
        out.soname = "libopenxr_loader_pico.so";
        return true;
    }
    if (match_library_name(filename, "libovrplatformloader.so")) {
        out.shim_basename = "libpqb_ovrplatform.so";
        out.soname = "libovrplatformloader.so";
        return true;
    }
    if (match_library_name(filename, "libovrplatformloader_meta.so")) {
        out.shim_basename = "libpqb_ovrplatform_meta.so";
        out.soname = "libovrplatformloader_meta.so";
        return true;
    }
    if (match_library_name(filename, "libovrplatformloader_meta_q1.so")) {
        out.shim_basename = "libpqb_ovrplatform_meta_q1.so";
        out.soname = "libovrplatformloader_meta_q1.so";
        return true;
    }
    if (match_library_name(filename, "libpxrplatformloader.so")) {
        out.shim_basename = "libpqb_pxrplatform.so";
        out.soname = "libpxrplatformloader.so";
        return true;
    }
    if (match_library_name(filename, "libOVRPlugin.so")) {
        out.shim_basename = "libpqb_ovrplugin.so";
        out.soname = "libOVRPlugin.so";
        out.preload_ovrplugin_deps = true;
        return true;
    }
    if (match_library_name(filename, "libvrapi.so")) {
        out.shim_basename = "libpico_vrapi_shim.so";
        out.soname = "libvrapi.so";
        out.preload_pxr = true;
        return true;
    }
    return false;
}

// Prefer the public linker namespace at /system/lib64 (Magisk overlay,
// u:object_r:system_lib_file:s0, 0644). Only if that copy is missing fall back
// to the APK's nativeLibraryDir.
std::string resolve_shim_path(const std::string& basename) {
    std::string system_path = std::string(kSystemLibDir) + "/" + basename;
    if (access(system_path.c_str(), R_OK) == 0) return system_path;
    if (!g_native_lib_dir.empty()) {
        std::string native_path = g_native_lib_dir + "/" + basename;
        if (access(native_path.c_str(), R_OK) == 0) return native_path;
    }
    // Return the system path anyway so the open() failure is explicit and logged.
    return system_path;
}

void* dlopen_from_fd(const std::string& path, const char* soname, int flags,
                     const android_dlextinfo* orig_ext) {
    {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        auto it = g_handle_cache.find(soname);
        if (it != g_handle_cache.end() && it->second != nullptr) {
            return it->second;
        }
    }

    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        PQB_ERROR(TAG, "open(%s) failed: errno=%d (%s)", path.c_str(), errno, std::strerror(errno));
        return nullptr;
    }

    android_dlextinfo ext{};
    if (orig_ext) {
        ext = *orig_ext;
        ext.flags &= ~(ANDROID_DLEXT_USE_LIBRARY_FD_OFFSET |
                       ANDROID_DLEXT_RESERVED_ADDRESS |
                       ANDROID_DLEXT_RESERVED_ADDRESS_HINT);
    }
    ext.flags |= ANDROID_DLEXT_USE_LIBRARY_FD;
    ext.library_fd = fd;

    int load_flags = flags | RTLD_GLOBAL;
    g_in_redirect = true;
    void* handle = android_dlopen_ext(soname, load_flags, &ext);
    g_in_redirect = false;

    close(fd);
    if (!handle) {
        PQB_ERROR(TAG, "android_dlopen_ext(%s -> %s) failed: %s", soname, path.c_str(), dlerror());
    } else {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        g_handle_cache[soname] = handle;
        PQB_HOOK(TAG, "Loaded %s via FD (%s) -> %p", soname, path.c_str(), handle);
    }
    return handle;
}

void ensure_pxr_preloaded(const android_dlextinfo* orig_ext) {
    if (g_pxr_loaded.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lock(g_preload_mutex);
    if (g_pxr_loaded.load(std::memory_order_relaxed)) return;
    std::string pxr_path = resolve_shim_path("libpxr_api.so");
    if (dlopen_from_fd(pxr_path, "libpxr_api.so", RTLD_NOW | RTLD_GLOBAL, orig_ext)) {
        g_pxr_loaded.store(true, std::memory_order_release);
    }
}

void preload_ovrport_into_namespace(const android_dlextinfo* extinfo) {
    if (g_ovrport_preloaded.load(std::memory_order_acquire)) return;
    if (extinfo && (extinfo->flags & ANDROID_DLEXT_USE_NAMESPACE) == 0) return;

    std::lock_guard<std::mutex> lock(g_preload_mutex);
    if (g_ovrport_preloaded.load(std::memory_order_relaxed)) return;

    PQB_INFO(TAG, "Preloading OVRPort 3.3.0 + PicoXR runtime libraries into namespace");

    struct Preload {
        const char* basename;
        const char* soname;
    };
    static const Preload kPreloads[] = {
        {"libpqb_openxr_pico.so", "libopenxr_loader_pico.so"},
        {"libpqb_ovrport_openxr.so", "libopenxr_loader.so"},
        {"libpqb_pxrplatform.so", "libpxrplatformloader.so"},
        {"libpqb_ovrplatform_meta.so", "libovrplatformloader_meta.so"},
        {"libpqb_ovrplatform_meta_q1.so", "libovrplatformloader_meta_q1.so"},
        {"libpqb_ovrplatform.so", "libovrplatformloader.so"},
    };
    bool all_loaded = true;
    for (const auto& p : kPreloads) {
        if (!dlopen_from_fd(resolve_shim_path(p.basename), p.soname,
                            RTLD_NOW | RTLD_GLOBAL, extinfo)) {
            all_loaded = false;
        }
    }
    if (all_loaded) {
        g_ovrport_preloaded.store(true, std::memory_order_release);
    }
}

void* hooked_dlopen(const char* filename, int flags) {
    SHADOWHOOK_STACK_SCOPE();
    if (!g_in_redirect && !is_system_library(filename)) {
        RedirectTarget target;
        if (resolve_redirect(filename, target)) {
            std::string path = resolve_shim_path(target.shim_basename);
            PQB_INFO(TAG, "dlopen intercepted: %s -> %s", filename, path.c_str());
            if (target.preload_pxr) ensure_pxr_preloaded(nullptr);
            if (target.preload_ovrplugin_deps) preload_ovrport_into_namespace(nullptr);
            void* handle = dlopen_from_fd(path, target.soname, flags, nullptr);
            if (handle) return handle;
        }
    }
    return SHADOWHOOK_CALL_PREV(hooked_dlopen, filename, flags);
}

void* hooked_android_dlopen_ext(const char* filename, int flags, const android_dlextinfo* extinfo) {
    SHADOWHOOK_STACK_SCOPE();
    if (!g_in_redirect && !is_system_library(filename)) {
        if (extinfo && filename && std::strstr(filename, "/data/app/")) {
            preload_ovrport_into_namespace(extinfo);
        }
        RedirectTarget target;
        if (resolve_redirect(filename, target)) {
            std::string path = resolve_shim_path(target.shim_basename);
            PQB_INFO(TAG, "android_dlopen_ext intercepted: %s -> %s", filename, path.c_str());
            if (target.preload_pxr) ensure_pxr_preloaded(extinfo);
            if (target.preload_ovrplugin_deps) preload_ovrport_into_namespace(extinfo);
            void* handle = dlopen_from_fd(path, target.soname, flags, extinfo);
            if (handle) return handle;
        }
    }
    return SHADOWHOOK_CALL_PREV(hooked_android_dlopen_ext, filename, flags, extinfo);
}

struct SymbolHook {
    const char* lib;
    const char* sym;
    void* new_func;
};

void* install_first_available(const std::vector<SymbolHook>& candidates) {
    for (const auto& c : candidates) {
        void* stub = shadowhook_hook_sym_name(c.lib, c.sym, c.new_func, nullptr);
        if (stub != nullptr) {
            PQB_INFO(TAG, "shadowhook hooked %s!%s", c.lib, c.sym);
            return stub;
        }
        PQB_HOOK(TAG, "shadowhook miss %s!%s (errno=%d %s)", c.lib, c.sym,
                 shadowhook_get_errno(), shadowhook_to_errmsg(shadowhook_get_errno()));
    }
    return nullptr;
}

} // namespace

void shadowhook_init_only() {
    int init_ret = shadowhook_init(SHADOWHOOK_MODE_SHARED, true);
    PQB_INFO(TAG, "shadowhook_init=%d (0=ok, errno=%d)", init_ret, shadowhook_get_init_errno());
}

void install_dlopen_hooks(const PackageConfig& config, const std::string& shim_lib_dir) {
    if (g_hooks_installed) return;
    g_config = config;
    g_native_lib_dir = shim_lib_dir;
    PQB_INFO(TAG, "Runtime shim dir (fallback): %s", shim_lib_dir.empty() ? "(empty)" : shim_lib_dir.c_str());
    PQB_INFO(TAG, "Public shim dir: %s", kSystemLibDir);

    g_in_redirect = true;
    void* s1 = install_first_available({
        {"libdl.so", "dlopen", reinterpret_cast<void*>(hooked_dlopen)},
        {"libc.so", "dlopen", reinterpret_cast<void*>(hooked_dlopen)},
    });
    void* s2 = install_first_available({
        {"libdl.so", "android_dlopen_ext", reinterpret_cast<void*>(hooked_android_dlopen_ext)},
    });
    g_in_redirect = false;

    g_hooks_installed = (s1 != nullptr && s2 != nullptr);
    PQB_INFO(TAG, "inline hooks dlopen=%d android_dlopen_ext=%d", s1 != nullptr, s2 != nullptr);
}

} // namespace pqb
