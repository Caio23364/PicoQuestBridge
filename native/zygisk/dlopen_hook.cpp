#include "dlopen_hook.hpp"
#include "logger.hpp"
#include "config.hpp"
#include "zygisk.hpp"

#include <android/dlext.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <mutex>
#include <set>
#include <unordered_map>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <vector>

namespace pqb {

namespace {

constexpr const char* TAG = "NativeHooks";

PackageConfig g_config;
std::string g_native_lib_dir;
std::mutex g_cache_mutex;
std::mutex g_preload_mutex;
std::unordered_map<std::string, void*> g_handle_cache;
std::atomic<bool> g_ovrport_preloaded{false};
std::atomic<bool> g_pxr_loaded{false};
thread_local bool g_in_redirect = false;
bool g_hooks_installed = false;

void* orig_dlopen = nullptr;
void* orig_android_dlopen_ext = nullptr;

bool is_system_library(const char* filename) {
    if (!filename) return true;
    static const char* kPrefixes[] = {"/system/", "/apex/", "/vendor/", "/product/", "/odm/", "/data/adb/"};
    for (const char* p : kPrefixes) {
        if (std::strncmp(filename, p, std::strlen(p)) == 0) return true;
    }
    static const char* kSonameHints[] = {
        "libzygisk.so", "liblsposed.so", "liblspd.so", "libart.so", "libartbase.so",
        "libc.so", "libdl.so", "linker", "linker64", "libm.so", "liblog.so",
        "libandroid_runtime.so", "libbinder.so", "libutils.so", "libbase.so",
        "libc++.so", "libnativehelper.so", "libnativeloader.so",
    };
    for (const char* hint : kSonameHints) {
        if (std::strstr(filename, hint) != nullptr) return true;
    }
    return false;
}

bool ends_with(const char* str, const char* suffix) {
    if (!str || !suffix) return false;
    size_t ls = std::strlen(str);
    size_t lu = std::strlen(suffix);
    if (lu > ls) return false;
    return std::strcmp(str + ls - lu, suffix) == 0;
}

bool match_library_name(const char* filename, const char* target_soname) {
    if (!filename || !target_soname) return false;
    if (std::strcmp(filename, target_soname) == 0) return true;
    std::string slash = std::string("/") + target_soname;
    return ends_with(filename, slash.c_str());
}

struct RedirectTarget {
    std::string shim_basename;
    const char* soname = nullptr;
    bool preload_pxr = false;
    bool preload_ovrplugin_deps = false;
};

bool resolve_redirect(const char* filename, RedirectTarget& out) {
    if (!filename) return false;
    if (match_library_name(filename, "libopenxr_loader.so")) { out.shim_basename = "libpqb_ovrport_openxr.so"; out.soname = "libopenxr_loader.so"; return true; }
    if (match_library_name(filename, "libopenxr_loader_pico.so")) { out.shim_basename = "libpqb_openxr_pico.so"; out.soname = "libopenxr_loader_pico.so"; return true; }
    if (match_library_name(filename, "libovrplatformloader.so")) { out.shim_basename = "libpqb_ovrplatform.so"; out.soname = "libovrplatformloader.so"; return true; }
    if (match_library_name(filename, "libovrplatformloader_meta.so")) { out.shim_basename = "libpqb_ovrplatform_meta.so"; out.soname = "libovrplatformloader_meta.so"; return true; }
    if (match_library_name(filename, "libovrplatformloader_meta_q1.so")) { out.shim_basename = "libpqb_ovrplatform_meta_q1.so"; out.soname = "libovrplatformloader_meta_q1.so"; return true; }
    if (match_library_name(filename, "libpxrplatformloader.so")) { out.shim_basename = "libpqb_pxrplatform.so"; out.soname = "libpxrplatformloader.so"; return true; }
    if (match_library_name(filename, "libOVRPlugin.so")) { out.shim_basename = "libpqb_ovrplugin.so"; out.soname = "libOVRPlugin.so"; out.preload_ovrplugin_deps = true; return true; }
    if (match_library_name(filename, "libvrapi.so")) { out.shim_basename = "libpico_vrapi_shim.so"; out.soname = "libvrapi.so"; out.preload_pxr = true; return true; }
    return false;
}

std::string resolve_shim_path(const std::string& basename) {
    std::string system_path = std::string("/system/lib64/") + basename;
    if (access(system_path.c_str(), R_OK) == 0) return system_path;
    if (!g_native_lib_dir.empty()) {
        std::string native_path = g_native_lib_dir + "/" + basename;
        if (access(native_path.c_str(), R_OK) == 0) return native_path;
    }
    return system_path;
}

void* dlopen_from_fd(const std::string& path, const char* soname, int flags, const android_dlextinfo* orig_ext) {
    std::lock_guard<std::mutex> lock(g_cache_mutex);
    auto it = g_handle_cache.find(soname);
    if (it != g_handle_cache.end() && it->second != nullptr) return it->second;

    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        PQB_ERROR(TAG, "open(%s) failed: errno=%d (%s)", path.c_str(), errno, std::strerror(errno));
        return nullptr;
    }
    android_dlextinfo ext{};
    if (orig_ext) {
        ext = *orig_ext;
        ext.flags &= ~(ANDROID_DLEXT_USE_LIBRARY_FD_OFFSET | ANDROID_DLEXT_RESERVED_ADDRESS | ANDROID_DLEXT_RESERVED_ADDRESS_HINT);
    }
    ext.flags |= ANDROID_DLEXT_USE_LIBRARY_FD;
    ext.library_fd = fd;
    int load_flags = flags | RTLD_GLOBAL;
    void* handle = android_dlopen_ext(soname, load_flags, &ext);
    close(fd);
    if (!handle) {
        PQB_ERROR(TAG, "android_dlopen_ext(%s -> %s) failed: %s", soname, path.c_str(), dlerror());
    } else {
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
    struct Preload { const char* basename; const char* soname; };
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
        if (!dlopen_from_fd(resolve_shim_path(p.basename), p.soname, RTLD_NOW | RTLD_GLOBAL, extinfo)) {
            all_loaded = false;
        }
    }
    if (all_loaded) g_ovrport_preloaded.store(true, std::memory_order_release);
}

void* hook_dlopen(const char* filename, int flags) {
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
    if (orig_dlopen) return ((void*(*)(const char*, int))orig_dlopen)(filename, flags);
    return dlopen(filename, flags);
}

void* hook_android_dlopen_ext(const char* filename, int flags, const android_dlextinfo* extinfo) {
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
    if (orig_android_dlopen_ext) return ((void*(*)(const char*, int, const android_dlextinfo*))orig_android_dlopen_ext)(filename, flags, extinfo);
    return android_dlopen_ext(filename, flags, extinfo);
}

// ELF64 PLT/GOT patcher (direcionado)
void patch_elf_plt(const char* lib_path) {
    // placeholder: implementacao simplificada, apenas log
    PQB_INFO(TAG, "patch_elf_plt called for %s (stub)", lib_path);
}

} // namespace

void install_plt_hooks(void* api_ptr, const PackageConfig& config, const std::string& shim_lib_dir) {
    if (g_hooks_installed) return;
    g_config = config;
    g_native_lib_dir = shim_lib_dir;

    zygisk::Api* api = static_cast<zygisk::Api*>(api_ptr);
    if (!api) {
        PQB_ERROR(TAG, "install_plt_hooks: api is null");
        return;
    }

    // Collect (dev,inode) from /proc/self/maps for loader libs
    std::set<std::pair<dev_t, ino_t>> targets;
    FILE* f = fopen("/proc/self/maps", "r");
    if (f) {
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            // parse: addr perms offset dev inode pathname
            char perms[8]; unsigned long offset; unsigned int maj, min; ino_t inode; char path[256];
            path[0] = '\0';
            if (sscanf(line, "%*s %7s %lx %x:%x %lu %255s", perms, &offset, &maj, &min, &inode, path) >= 5) {
                if (inode == 0) continue;
                std::string p(path);
                if (p.find("libnativeloader.so") != std::string::npos ||
                    p.find("libart.so") != std::string::npos ||
                    p.find("libopenjdk.so") != std::string::npos ||
                    p.find("libandroid_runtime.so") != std::string::npos ||
                    p.find("libunity.so") != std::string::npos ||
                    p.find("libmain.so") != std::string::npos ||
                    p.find("libil2cpp.so") != std::string::npos ||
                    p.find("libUnityOpenXR.so") != std::string::npos ||
                    p.find("libUE4.so") != std::string::npos ||
                    p.find("libUnreal.so") != std::string::npos) {
                    targets.insert({makedev(maj, min), inode});
                }
            }
        }
        fclose(f);
    }

    int registered = 0;
    for (const auto& t : targets) {
        void* old1 = nullptr;
        void* old2 = nullptr;
        api->pltHookRegister(t.first, t.second, "dlopen", (void*)hook_dlopen, &old1);
        api->pltHookRegister(t.first, t.second, "android_dlopen_ext", (void*)hook_android_dlopen_ext, &old2);
        if (old1) orig_dlopen = old1;
        if (old2) orig_android_dlopen_ext = old2;
        registered++;
    }

    bool commit = api->pltHookCommit();
    g_hooks_installed = commit;
    PQB_INFO(TAG, "pltHookCommit=%d targets=%d", commit ? 1 : 0, registered);
}

} // namespace pqb