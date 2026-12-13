#include "dlopen_hook.hpp"
#include "logger.hpp"
#include "config.hpp"
#include "openxr_hooks.hpp"
#include "ovr_platform_hooks.hpp"
#include "zygisk.hpp"

#include <algorithm>
#include <android/dlext.h>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <jni.h>
#include <link.h>
#include <mutex>
#include <set>
#include <string>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <vulkan/vulkan.h>

namespace pqb {

namespace {

constexpr const char* TAG = "NativeHooks";

PackageConfig g_config;
std::string g_native_lib_dir;
std::mutex g_cache_mutex;
std::mutex g_patch_mutex;
std::mutex g_seen_handles_mutex;
std::once_flag g_preload_once;
std::unordered_map<std::string, void*> g_handle_cache;
std::unordered_set<std::string> g_patched_elfs;
std::unordered_set<void*> g_seen_dlopen_handles;
thread_local bool g_in_redirect = false;
thread_local bool g_in_preload = false;
std::atomic<bool> g_hooks_installed{false};

std::atomic<void*> g_old_dlopen{nullptr};
std::atomic<void*> g_old_android_dlopen_ext{nullptr};
std::atomic<void*> g_old_dlsym{nullptr};
std::atomic<void*> g_old_system_property_get{nullptr};
std::atomic<void*> g_old_strcasestr{nullptr};
std::atomic<void*> g_old_lemonloader_get_data_dir{nullptr};
std::atomic<void*> g_bootstrap_handle{nullptr};
std::atomic<void*> g_ovrport_openxr_handle{nullptr};
std::atomic<void*> g_ovrplatform_handle{nullptr};
std::atomic<void*> g_ovrplugin_handle{nullptr};
std::atomic<void*> g_vrapi_handle{nullptr};
std::atomic<JavaVM*> g_dlopen_java_vm{nullptr};

std::mutex g_vk_mutex;
std::atomic<PFN_vkGetInstanceProcAddr> g_orig_vkGetInstanceProcAddr{nullptr};
std::atomic<PFN_vkGetDeviceProcAddr> g_orig_vkGetDeviceProcAddr{nullptr};
std::atomic<PFN_vkCreateRenderPass> g_orig_vkCreateRenderPass{nullptr};
std::atomic<PFN_vkCreateRenderPass2> g_orig_vkCreateRenderPass2{nullptr};
std::atomic<PFN_vkDestroyDevice> g_orig_vkDestroyDevice{nullptr};
std::unordered_map<VkDevice, PFN_vkCreateRenderPass> g_vk_device_create_rp;
std::unordered_map<VkDevice, PFN_vkCreateRenderPass2> g_vk_device_create_rp2;
std::unordered_map<VkDevice, PFN_vkDestroyDevice> g_vk_device_destroy;
std::atomic<uint32_t> g_vk_rp_patched_count{0};

bool is_vk_depth_stencil_format(VkFormat fmt) {
    return fmt == VK_FORMAT_D16_UNORM ||
           fmt == VK_FORMAT_X8_D24_UNORM_PACK32 ||
           fmt == VK_FORMAT_D32_SFLOAT ||
           fmt == VK_FORMAT_S8_UINT ||
           fmt == VK_FORMAT_D16_UNORM_S8_UINT ||
           fmt == VK_FORMAT_D24_UNORM_S8_UINT ||
           fmt == VK_FORMAT_D32_SFLOAT_S8_UINT;
}

VKAPI_ATTR VkResult VKAPI_CALL hook_vkCreateRenderPass(
    VkDevice device,
    const VkRenderPassCreateInfo* pCreateInfo,
    const VkAllocationCallbacks* pAllocator,
    VkRenderPass* pRenderPass
) {
    PFN_vkCreateRenderPass orig = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_vk_mutex);
        auto it = g_vk_device_create_rp.find(device);
        if (it != g_vk_device_create_rp.end()) orig = it->second;
    }
    if (!orig) orig = g_orig_vkCreateRenderPass.load(std::memory_order_acquire);
    if (!orig) return VK_ERROR_INITIALIZATION_FAILED;

    if (pCreateInfo && pCreateInfo->attachmentCount > 0 && pCreateInfo->pAttachments) {
        bool needs_patch = false;
        for (uint32_t i = 0; i < pCreateInfo->attachmentCount; ++i) {
            const auto& att = pCreateInfo->pAttachments[i];
            if (!is_vk_depth_stencil_format(att.format) &&
                att.loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE) {
                needs_patch = true;
                break;
            }
        }
        if (needs_patch) {
            VkRenderPassCreateInfo info = *pCreateInfo;
            std::vector<VkAttachmentDescription> atts(
                pCreateInfo->pAttachments,
                pCreateInfo->pAttachments + pCreateInfo->attachmentCount
            );
            for (auto& att : atts) {
                if (!is_vk_depth_stencil_format(att.format) &&
                    att.loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE) {
                    att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                }
            }
            info.pAttachments = atts.data();
            uint32_t count = g_vk_rp_patched_count.fetch_add(1, std::memory_order_relaxed) + 1;
            if (count == 1 || count == 10 || count == 50) {
                PQB_HOOK(TAG, "vkCreateRenderPass: patched color loadOp DONT_CARE -> LOAD (count=%u)", count);
            }
            return orig(device, &info, pAllocator, pRenderPass);
        }
    }
    return orig(device, pCreateInfo, pAllocator, pRenderPass);
}

VKAPI_ATTR VkResult VKAPI_CALL hook_vkCreateRenderPass2(
    VkDevice device,
    const VkRenderPassCreateInfo2* pCreateInfo,
    const VkAllocationCallbacks* pAllocator,
    VkRenderPass* pRenderPass
) {
    PFN_vkCreateRenderPass2 orig = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_vk_mutex);
        auto it = g_vk_device_create_rp2.find(device);
        if (it != g_vk_device_create_rp2.end()) orig = it->second;
    }
    if (!orig) orig = g_orig_vkCreateRenderPass2.load(std::memory_order_acquire);
    if (!orig) return VK_ERROR_INITIALIZATION_FAILED;

    if (pCreateInfo && pCreateInfo->attachmentCount > 0 && pCreateInfo->pAttachments) {
        bool needs_patch = false;
        for (uint32_t i = 0; i < pCreateInfo->attachmentCount; ++i) {
            const auto& att = pCreateInfo->pAttachments[i];
            if (!is_vk_depth_stencil_format(att.format) &&
                att.loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE) {
                needs_patch = true;
                break;
            }
        }
        if (needs_patch) {
            VkRenderPassCreateInfo2 info = *pCreateInfo;
            std::vector<VkAttachmentDescription2> atts(
                pCreateInfo->pAttachments,
                pCreateInfo->pAttachments + pCreateInfo->attachmentCount
            );
            for (auto& att : atts) {
                if (!is_vk_depth_stencil_format(att.format) &&
                    att.loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE) {
                    att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                }
            }
            info.pAttachments = atts.data();
            uint32_t count = g_vk_rp_patched_count.fetch_add(1, std::memory_order_relaxed) + 1;
            if (count == 1 || count == 10 || count == 50) {
                PQB_HOOK(TAG, "vkCreateRenderPass2: patched color loadOp DONT_CARE -> LOAD (count=%u)", count);
            }
            return orig(device, &info, pAllocator, pRenderPass);
        }
    }
    return orig(device, pCreateInfo, pAllocator, pRenderPass);
}

VKAPI_ATTR void VKAPI_CALL hook_vkDestroyDevice(
    VkDevice device,
    const VkAllocationCallbacks* pAllocator
) {
    PFN_vkDestroyDevice orig = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_vk_mutex);
        auto it = g_vk_device_destroy.find(device);
        if (it != g_vk_device_destroy.end()) {
            orig = it->second;
            g_vk_device_destroy.erase(it);
        }
        g_vk_device_create_rp.erase(device);
        g_vk_device_create_rp2.erase(device);
    }
    if (!orig) orig = g_orig_vkDestroyDevice.load(std::memory_order_acquire);
    if (orig) orig(device, pAllocator);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL hook_vkGetDeviceProcAddr(VkDevice device, const char* pName) {
    PFN_vkGetDeviceProcAddr orig = g_orig_vkGetDeviceProcAddr.load(std::memory_order_acquire);
    if (!orig) return nullptr;
    PFN_vkVoidFunction fn = orig(device, pName);
    if (!fn || !pName) return fn;
    if (std::strcmp(pName, "vkCreateRenderPass") == 0) {
        auto typed = reinterpret_cast<PFN_vkCreateRenderPass>(fn);
        {
            std::lock_guard<std::mutex> lock(g_vk_mutex);
            g_vk_device_create_rp[device] = typed;
        }
        g_orig_vkCreateRenderPass.store(typed, std::memory_order_release);
        return reinterpret_cast<PFN_vkVoidFunction>(hook_vkCreateRenderPass);
    }
    if (std::strcmp(pName, "vkCreateRenderPass2") == 0 ||
        std::strcmp(pName, "vkCreateRenderPass2KHR") == 0) {
        auto typed = reinterpret_cast<PFN_vkCreateRenderPass2>(fn);
        {
            std::lock_guard<std::mutex> lock(g_vk_mutex);
            g_vk_device_create_rp2[device] = typed;
        }
        g_orig_vkCreateRenderPass2.store(typed, std::memory_order_release);
        return reinterpret_cast<PFN_vkVoidFunction>(hook_vkCreateRenderPass2);
    }
    if (std::strcmp(pName, "vkDestroyDevice") == 0) {
        auto typed = reinterpret_cast<PFN_vkDestroyDevice>(fn);
        {
            std::lock_guard<std::mutex> lock(g_vk_mutex);
            g_vk_device_destroy[device] = typed;
        }
        g_orig_vkDestroyDevice.store(typed, std::memory_order_release);
        return reinterpret_cast<PFN_vkVoidFunction>(hook_vkDestroyDevice);
    }
    return fn;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL hook_vkGetInstanceProcAddr(VkInstance instance, const char* pName) {
    PFN_vkGetInstanceProcAddr orig = g_orig_vkGetInstanceProcAddr.load(std::memory_order_acquire);
    if (!orig) return nullptr;
    PFN_vkVoidFunction fn = orig(instance, pName);
    if (!fn || !pName) return fn;
    if (std::strcmp(pName, "vkGetDeviceProcAddr") == 0) {
        g_orig_vkGetDeviceProcAddr.store(reinterpret_cast<PFN_vkGetDeviceProcAddr>(fn), std::memory_order_release);
        return reinterpret_cast<PFN_vkVoidFunction>(hook_vkGetDeviceProcAddr);
    }
    if (std::strcmp(pName, "vkCreateRenderPass") == 0) {
        g_orig_vkCreateRenderPass.store(reinterpret_cast<PFN_vkCreateRenderPass>(fn), std::memory_order_release);
        return reinterpret_cast<PFN_vkVoidFunction>(hook_vkCreateRenderPass);
    }
    if (std::strcmp(pName, "vkCreateRenderPass2") == 0 ||
        std::strcmp(pName, "vkCreateRenderPass2KHR") == 0) {
        g_orig_vkCreateRenderPass2.store(reinterpret_cast<PFN_vkCreateRenderPass2>(fn), std::memory_order_release);
        return reinterpret_cast<PFN_vkVoidFunction>(hook_vkCreateRenderPass2);
    }
    if (std::strcmp(pName, "vkDestroyDevice") == 0) {
        g_orig_vkDestroyDevice.store(reinterpret_cast<PFN_vkDestroyDevice>(fn), std::memory_order_release);
        return reinterpret_cast<PFN_vkVoidFunction>(hook_vkDestroyDevice);
    }
    return fn;
}

using LoaderDlopenFn = void* (*)(const char*, int, const void*);
using LoaderAndroidDlopenExtFn = void* (*)(const char*, int, const android_dlextinfo*, const void*);
using LoaderDlsymFn = void* (*)(void*, const char*, const void*);
LoaderDlopenFn g_loader_dlopen = nullptr;
LoaderAndroidDlopenExtFn g_loader_android_dlopen_ext = nullptr;
LoaderDlsymFn g_loader_dlsym = nullptr;

const char* const kZygiskInitTargets[] = {
    "libnativeloader.so", "libart.so", "libopenjdk.so", "libandroid_runtime.so",
    "libunity.so", "libmain.so", "libil2cpp.so", "libUnityOpenXR.so",
    "libOculusXRPlugin.so", "libOVRPlugin.so", "libBootstrap.so",
    "libUE4.so", "libUnreal.so",
    "libgodot_android.so", "libgodotopenxrvendors.so",
};

const char* const kElfPatchTargets[] = {
    "libunity.so", "libmain.so", "libil2cpp.so", "libUnityOpenXR.so",
    "libOculusXRPlugin.so", "libOVRPlugin.so", "libBootstrap.so",
    "libUE4.so", "libUnreal.so",
    "libgodot_android.so", "libgodotopenxrvendors.so",
    "libpqb_ovrport_openxr.so", "libpqb_ovrplatform.so", "libpqb_ovrplugin.so",
    "libpico_vrapi_shim.so",
};

const char* const kEngineOpenxrPatchTargets[] = {
    "libunity.so", "libmain.so", "libil2cpp.so", "libUnityOpenXR.so",
    "libOculusXRPlugin.so", "libOVRPlugin.so", "libpqb_ovrplugin.so",
    "libUE4.so", "libUnreal.so",
    "libgodot_android.so", "libgodotopenxrvendors.so",
};

const char* const kOculusAudioPatchTargets[] = {
    "libovraudio64.so",
    "libAudioPluginOculusSpatializer.so",
    "libovraudio.so",
};

bool match_library_name(const char* filename, const char* target_soname) {
    if (!filename || !target_soname) return false;
    if (std::strcmp(filename, target_soname) == 0) return true;
    size_t lf = std::strlen(filename);
    size_t lt = std::strlen(target_soname);
    if (lf > lt && filename[lf - lt - 1] == '/') {
        return std::strcmp(filename + lf - lt, target_soname) == 0;
    }
    return false;
}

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
        if (match_library_name(filename, hint)) return true;
    }
    return false;
}

bool matches_list(const char* path, const char* const* list, size_t count) {
    if (!path || path[0] == '\0') return false;
    for (size_t i = 0; i < count; ++i) {
        if (match_library_name(path, list[i])) return true;
    }
    return false;
}

bool is_zygisk_init_target(const char* path) {
    return matches_list(path, kZygiskInitTargets, sizeof(kZygiskInitTargets) / sizeof(kZygiskInitTargets[0]));
}

bool is_elf_patch_target(const char* path) {
    return matches_list(path, kElfPatchTargets, sizeof(kElfPatchTargets) / sizeof(kElfPatchTargets[0]));
}

bool is_engine_openxr_patch_target(const char* path) {
    return matches_list(path, kEngineOpenxrPatchTargets,
                        sizeof(kEngineOpenxrPatchTargets) / sizeof(kEngineOpenxrPatchTargets[0]));
}

bool is_oculus_audio_patch_target(const char* path) {
    return matches_list(path, kOculusAudioPatchTargets,
                        sizeof(kOculusAudioPatchTargets) / sizeof(kOculusAudioPatchTargets[0]));
}

struct RedirectTarget {
    std::string shim_basename;
    bool preload_pxr = false;
};

bool resolve_redirect(const char* filename, RedirectTarget& out) {
    if (!filename) return false;
    struct Entry { const char* orig; const char* shim; bool pxr; };
    static const Entry kEntries[] = {
        {"libopenxr_loader.so", "libpqb_ovrport_openxr.so", false},
        {"libopenxr_loader_pico.so", "libpqb_openxr_pico.so", false},
        {"libovrplatformloader.so", "libpqb_ovrplatform.so", false},
        {"libovrplatform.so", "libpqb_ovrplatform.so", false},
        {"libOVRPlatform.so", "libpqb_ovrplatform.so", false},
        {"libovrplatformloader_meta.so", "libpqb_ovrplatform_meta.so", false},
        {"libovrplatformloader_meta_q1.so", "libpqb_ovrplatform_meta_q1.so", false},
        {"libpxrplatformloader.so", "libpqb_pxrplatform.so", false},
        {"libOVRPlugin.so", "libpqb_ovrplugin.so", false},
        {"libvrapi.so", "libpico_vrapi_shim.so", true},
    };
    for (const auto& e : kEntries) {
        if (match_library_name(filename, e.orig)) {
            out.shim_basename = e.shim;
            out.preload_pxr = e.pxr;
            return true;
        }
    }
    return false;
}

bool is_redirected_quest_lib(const char* filename) {
    RedirectTarget dummy;
    return resolve_redirect(filename, dummy);
}

bool is_pqb_shim_library(const char* path) {
    if (!path || path[0] == '\0') return false;
    return std::strstr(path, "libpqb_") != nullptr ||
           match_library_name(path, "libpico_vrapi_shim.so") ||
           std::strstr(path, "com.picoquest.bridge") != nullptr;
}

bool is_app_dlopen_candidate(const char* filename) {
    if (!filename || filename[0] == '\0') return false;
    if (is_system_library(filename)) return false;
    if (is_pqb_shim_library(filename)) return false;
    if (is_redirected_quest_lib(filename)) return false;
    return true;
}

bool is_dynamic_app_elf_candidate(const char* path) {
    if (!is_app_dlopen_candidate(path)) return false;
    return std::strncmp(path, "/data/app/", 10) == 0 ||
           std::strncmp(path, "/data/user/", 11) == 0 ||
           std::strncmp(path, "/data/data/", 11) == 0;
}

struct ElfNeededFlags {
    bool openxr = false;
    bool ovrplatform = false;
    bool ovrplugin = false;
    bool vrapi = false;

    bool any() const { return openxr || ovrplatform || ovrplugin || vrapi; }
};

struct ElfPatchPolicy {
    bool patch_openxr_dlsym = false;
    bool patch_openxr_syms = false;
    bool patch_ovrplatform_syms = false;
    bool patch_ovrplugin_syms = false;
    bool patch_vrapi_syms = false;
    bool patch_ovrplatform_brand = false;
    bool patch_lemonloader = false;
    bool patch_sysprop_only = false;
};

void* call_orig_dlopen(const char* filename, int flags) {
    void* fn = g_old_dlopen.load(std::memory_order_acquire);
    if (fn) return reinterpret_cast<void* (*)(const char*, int)>(fn)(filename, flags);
    return dlopen(filename, flags);
}

void* call_orig_android_dlopen_ext(const char* filename, int flags, const android_dlextinfo* extinfo) {
    void* fn = g_old_android_dlopen_ext.load(std::memory_order_acquire);
    if (fn) {
        return reinterpret_cast<void* (*)(const char*, int, const android_dlextinfo*)>(fn)(filename, flags, extinfo);
    }
    return android_dlopen_ext(filename, flags, extinfo);
}

void* call_orig_dlopen_with_caller(const char* filename, int flags, const void* caller_addr) {
    if (g_loader_dlopen && caller_addr) return g_loader_dlopen(filename, flags, caller_addr);
    return call_orig_dlopen(filename, flags);
}

void* call_orig_android_dlopen_ext_with_caller(const char* filename, int flags, const android_dlextinfo* extinfo, const void* caller_addr) {
    if (g_loader_android_dlopen_ext && caller_addr) return g_loader_android_dlopen_ext(filename, flags, extinfo, caller_addr);
    return call_orig_android_dlopen_ext(filename, flags, extinfo);
}

void* hook_dlopen(const char* filename, int flags);
void* hook_android_dlopen_ext(const char* filename, int flags, const android_dlextinfo* extinfo);
void* hook_dlsym(void* handle, const char* symbol);
int hook_system_property_get(const char* name, char* value);
char* hook_ovrplatform_strcasestr(const char* haystack, const char* needle);
void hook_lemonloader_get_data_dir();

uintptr_t resolve_dyn_ptr(uintptr_t base, uintptr_t raw, uintptr_t min_addr, uintptr_t max_addr) {
    if (raw == 0) return 0;
    if (raw >= min_addr && raw < max_addr) return raw;
    return base + raw;
}

struct VmaRegion {
    uintptr_t start;
    uintptr_t end;
    int perms;
};

std::vector<VmaRegion> snapshot_proc_maps() {
    std::vector<VmaRegion> regions;
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return regions;
    regions.reserve(512);
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        unsigned long start = 0;
        unsigned long end = 0;
        char p[8] = {};
        if (sscanf(line, "%lx-%lx %7s", &start, &end, p) == 3 && start < end) {
            int perms = 0;
            if (p[0] == 'r') perms |= PROT_READ;
            if (p[1] == 'w') perms |= PROT_WRITE;
            if (p[2] == 'x') perms |= PROT_EXEC;
            regions.push_back({static_cast<uintptr_t>(start), static_cast<uintptr_t>(end), perms});
        }
    }
    fclose(f);
    std::sort(regions.begin(), regions.end(),
              [](const VmaRegion& a, const VmaRegion& b) { return a.start < b.start; });
    return regions;
}

int lookup_vma_perms(const std::vector<VmaRegion>& regions, uintptr_t addr) {
    auto it = std::upper_bound(
        regions.begin(), regions.end(), addr,
        [](uintptr_t a, const VmaRegion& r) { return a < r.start; });
    if (it != regions.begin()) {
        --it;
        if (addr >= it->start && addr < it->end) {
            return it->perms;
        }
    }
    return PROT_READ | PROT_WRITE;
}

// Deduplicates mprotect calls per memory page across an entire ELF relocation pass,
// restoring original page permissions once when destroyed.
class PageWriteBatch {
public:
    explicit PageWriteBatch(const std::vector<VmaRegion>& regions) : regions_(regions) {
        long ps = sysconf(_SC_PAGESIZE);
        page_size_ = static_cast<size_t>(ps > 0 ? ps : 4096);
    }

    ~PageWriteBatch() {
        for (const auto& kv : modified_pages_) {
            if (kv.second != (PROT_READ | PROT_WRITE)) {
                mprotect(reinterpret_cast<void*>(kv.first), page_size_, kv.second);
            }
        }
    }

    bool write_slot(void** slot, void* replacement, std::atomic<void*>* saved_orig) {
        if (!slot || *slot == replacement) return false;
        uintptr_t addr = reinterpret_cast<uintptr_t>(slot);
        uintptr_t page_start = addr & ~(static_cast<uintptr_t>(page_size_) - 1);

        if (modified_pages_.find(page_start) == modified_pages_.end()) {
            int orig_perms = lookup_vma_perms(regions_, addr);
            if ((orig_perms & PROT_WRITE) == 0) {
                if (mprotect(reinterpret_cast<void*>(page_start), page_size_,
                             orig_perms | PROT_READ | PROT_WRITE) != 0) {
                    return false;
                }
            }
            modified_pages_.emplace(page_start, orig_perms);
        }

        if (saved_orig && *slot) {
            void* expected = nullptr;
            saved_orig->compare_exchange_strong(expected, *slot, std::memory_order_acq_rel);
        }
        *slot = replacement;
        return true;
    }

private:
    const std::vector<VmaRegion>& regions_;
    size_t page_size_ = 4096;
    std::unordered_map<uintptr_t, int> modified_pages_;
};

struct ResolvedSlotPatch {
    void** slot = nullptr;
    void* replacement = nullptr;
    std::atomic<void*>* saved_orig = nullptr;
};

void collect_rela_patches(uintptr_t base, const Elf64_Rela* table, size_t count,
                          const Elf64_Sym* symtab, const char* strtab,
                          const ElfPatchPolicy& policy,
                          std::vector<ResolvedSlotPatch>& out_patches) {
    if (!table || !symtab || !strtab || count == 0) return;
    void* oxr_handle = g_ovrport_openxr_handle.load(std::memory_order_acquire);
    void* ovr_handle = g_ovrplatform_handle.load(std::memory_order_acquire);
    void* ovrp_handle = g_ovrplugin_handle.load(std::memory_order_acquire);
    void* vrapi_handle = g_vrapi_handle.load(std::memory_order_acquire);

    for (size_t i = 0; i < count; ++i) {
        uint32_t r_type = static_cast<uint32_t>(ELF64_R_TYPE(table[i].r_info));
        if (r_type != R_AARCH64_JUMP_SLOT && r_type != R_AARCH64_GLOB_DAT) continue;
        uint32_t sym_idx = static_cast<uint32_t>(ELF64_R_SYM(table[i].r_info));
        const char* sym_name = strtab + symtab[sym_idx].st_name;
        if (!sym_name) continue;
        void** slot = reinterpret_cast<void**>(base + table[i].r_offset);

        if (policy.patch_sysprop_only) {
            if (g_config.spoof_profile != SpoofProfile::DISABLED &&
                std::strcmp(sym_name, "__system_property_get") == 0) {
                void* repl = reinterpret_cast<void*>(hook_system_property_get);
                if (slot && *slot != repl) {
                    out_patches.push_back({slot, repl, &g_old_system_property_get});
                }
            }
            continue;
        }
        if (std::strcmp(sym_name, "dlopen") == 0) {
            void* repl = reinterpret_cast<void*>(hook_dlopen);
            if (slot && *slot != repl) out_patches.push_back({slot, repl, &g_old_dlopen});
        } else if (std::strcmp(sym_name, "android_dlopen_ext") == 0) {
            void* repl = reinterpret_cast<void*>(hook_android_dlopen_ext);
            if (slot && *slot != repl) out_patches.push_back({slot, repl, &g_old_android_dlopen_ext});
        } else if (policy.patch_ovrplatform_brand && std::strcmp(sym_name, "strcasestr") == 0) {
            void* repl = reinterpret_cast<void*>(hook_ovrplatform_strcasestr);
            if (slot && *slot != repl) out_patches.push_back({slot, repl, &g_old_strcasestr});
        } else if (policy.patch_openxr_dlsym && std::strcmp(sym_name, "dlsym") == 0) {
            void* repl = reinterpret_cast<void*>(hook_dlsym);
            if (slot && *slot != repl) out_patches.push_back({slot, repl, &g_old_dlsym});
        } else if (policy.patch_openxr_dlsym &&
                   g_config.spoof_profile != SpoofProfile::DISABLED &&
                   std::strcmp(sym_name, "__system_property_get") == 0) {
            void* repl = reinterpret_cast<void*>(hook_system_property_get);
            if (slot && *slot != repl) out_patches.push_back({slot, repl, &g_old_system_property_get});
        } else if (policy.patch_openxr_syms && std::strncmp(sym_name, "xr", 2) == 0) {
            if (slot && *slot) {
                void* target_fn = *slot;
                if (oxr_handle) {
                    void* shim_fn = dlsym(oxr_handle, sym_name);
                    if (shim_fn) {
                        target_fn = shim_fn;
                    }
                }
                void* wrapped = pqb::openxr_wrap_proc_addr(sym_name, target_fn);
                void* final_fn = wrapped ? wrapped : target_fn;
                if (final_fn && final_fn != *slot) {
                    out_patches.push_back({slot, final_fn, nullptr});
                }
            }
        } else if (policy.patch_ovrplatform_syms && ovr_handle &&
                   std::strncmp(sym_name, "ovr", 3) == 0 &&
                   std::strncmp(sym_name, "ovrp", 4) != 0) {
            if (slot && *slot) {
                void* target_fn = *slot;
                void* shim_fn = dlsym(ovr_handle, sym_name);
                if (shim_fn) {
                    target_fn = shim_fn;
                }
                if (g_config.enable_ovr_platform_shim && std::strncmp(sym_name, "ovr_", 4) == 0) {
                    void* shimmed = pqb::ovr_platform::get_verified_proc(sym_name, target_fn);
                    if (shimmed) {
                        target_fn = shimmed;
                    }
                }
                if (target_fn && target_fn != *slot) {
                    out_patches.push_back({slot, target_fn, nullptr});
                }
            }
        } else if (policy.patch_ovrplugin_syms && ovrp_handle &&
                   std::strncmp(sym_name, "ovrp", 4) == 0) {
            if (slot && *slot) {
                void* shim_fn = dlsym(ovrp_handle, sym_name);
                if (shim_fn && shim_fn != *slot) {
                    out_patches.push_back({slot, shim_fn, nullptr});
                }
            }
        } else if (policy.patch_vrapi_syms && vrapi_handle &&
                   std::strncmp(sym_name, "vrapi_", 6) == 0) {
            if (slot && *slot) {
                void* shim_fn = dlsym(vrapi_handle, sym_name);
                if (shim_fn && shim_fn != *slot) {
                    out_patches.push_back({slot, shim_fn, nullptr});
                }
            }
        } else if (policy.patch_lemonloader && std::strcmp(sym_name, "_ZN11AndroidData10GetDataDirEv") == 0) {
            void* repl = reinterpret_cast<void*>(hook_lemonloader_get_data_dir);
            if (slot && *slot != repl) {
                out_patches.push_back({slot, repl, &g_old_lemonloader_get_data_dir});
            }
        }
    }
}

struct ParsedElfDynamic {
    uintptr_t base = 0;
    const char* strtab = nullptr;
    const Elf64_Sym* symtab = nullptr;
    const Elf64_Rela* jmprel = nullptr;
    size_t jmprel_count = 0;
    const Elf64_Rela* rela = nullptr;
    size_t rela_count = 0;
    ElfNeededFlags needed;
};

bool parse_elf_dynamic(dl_phdr_info* info, ParsedElfDynamic& out) {
    if (!info || !info->dlpi_name || !info->dlpi_phdr || info->dlpi_phnum == 0) return false;
    uintptr_t base = static_cast<uintptr_t>(info->dlpi_addr);
    uintptr_t min_addr = UINTPTR_MAX;
    uintptr_t max_addr = 0;
    const Elf64_Dyn* dyn = nullptr;

    for (Elf64_Half i = 0; i < info->dlpi_phnum; ++i) {
        const Elf64_Phdr& ph = info->dlpi_phdr[i];
        if (ph.p_type == PT_LOAD) {
            uintptr_t seg_start = base + ph.p_vaddr;
            uintptr_t seg_end = seg_start + ph.p_memsz;
            if (seg_start < min_addr) min_addr = seg_start;
            if (seg_end > max_addr) max_addr = seg_end;
        } else if (ph.p_type == PT_DYNAMIC) {
            dyn = reinterpret_cast<const Elf64_Dyn*>(base + ph.p_vaddr);
        }
    }
    if (!dyn || min_addr >= max_addr) return false;

    uintptr_t strtab_raw = 0;
    uintptr_t symtab_raw = 0;
    uintptr_t jmprel_raw = 0;
    size_t pltrelsz = 0;
    Elf64_Sxword pltrel_type = 0;
    uintptr_t rela_raw = 0;
    size_t relasz = 0;

    for (const Elf64_Dyn* d = dyn; d->d_tag != DT_NULL; ++d) {
        switch (d->d_tag) {
            case DT_STRTAB: strtab_raw = d->d_un.d_ptr; break;
            case DT_SYMTAB: symtab_raw = d->d_un.d_ptr; break;
            case DT_JMPREL: jmprel_raw = d->d_un.d_ptr; break;
            case DT_PLTRELSZ: pltrelsz = d->d_un.d_val; break;
            case DT_PLTREL: pltrel_type = static_cast<Elf64_Sxword>(d->d_un.d_val); break;
            case DT_RELA: rela_raw = d->d_un.d_ptr; break;
            case DT_RELASZ: relasz = d->d_un.d_val; break;
            default: break;
        }
    }

    const char* strtab = reinterpret_cast<const char*>(resolve_dyn_ptr(base, strtab_raw, min_addr, max_addr));
    const Elf64_Sym* symtab = reinterpret_cast<const Elf64_Sym*>(resolve_dyn_ptr(base, symtab_raw, min_addr, max_addr));
    if (!strtab || !symtab) return false;

    out.base = base;
    out.strtab = strtab;
    out.symtab = symtab;
    if (jmprel_raw && pltrelsz > 0 && pltrel_type == DT_RELA) {
        out.jmprel = reinterpret_cast<const Elf64_Rela*>(resolve_dyn_ptr(base, jmprel_raw, min_addr, max_addr));
        out.jmprel_count = pltrelsz / sizeof(Elf64_Rela);
    }
    if (rela_raw && relasz > 0) {
        out.rela = reinterpret_cast<const Elf64_Rela*>(resolve_dyn_ptr(base, rela_raw, min_addr, max_addr));
        out.rela_count = relasz / sizeof(Elf64_Rela);
    }

    for (const Elf64_Dyn* d = dyn; d->d_tag != DT_NULL; ++d) {
        if (d->d_tag != DT_NEEDED) continue;
        const char* dep = strtab + d->d_un.d_val;
        if (!dep) continue;
        if (match_library_name(dep, "libopenxr_loader.so")) {
            out.needed.openxr = true;
        } else if (match_library_name(dep, "libovrplatformloader.so") ||
                   match_library_name(dep, "libovrplatform.so") ||
                   match_library_name(dep, "libOVRPlatform.so")) {
            out.needed.ovrplatform = true;
        } else if (match_library_name(dep, "libOVRPlugin.so")) {
            out.needed.ovrplugin = true;
        } else if (match_library_name(dep, "libvrapi.so")) {
            out.needed.vrapi = true;
        }
    }
    return true;
}

void* load_shim(const std::string& basename, const char* orig_name, int flags);
void preload_all_shims(bool patch_after = true);

void patch_loaded_target_elfs_once(bool allow_defer, bool& want_preload, bool& want_vrapi, bool& want_ovrplugin) {
    struct CandidateElf {
        std::string name;
        std::string key;
        ParsedElfDynamic dyn;
        bool oculus_audio_target = false;
        bool app_candidate = false;
    };
    struct CollectCtx {
        std::vector<CandidateElf> candidates;
        std::vector<std::string> ignored_keys;
    } collect;

    // Collect candidate ELFs without holding g_patch_mutex (dl_iterate_phdr holds Bionic's g_dl_mutex).
    dl_iterate_phdr([](dl_phdr_info* info, size_t, void* data) -> int {
        if (!info || !info->dlpi_name || info->dlpi_addr == 0) return 0;
        const bool known_target = is_elf_patch_target(info->dlpi_name);
        const bool oculus_audio_target = g_config.spoof_oculus_audio &&
                                         g_config.spoof_profile != SpoofProfile::DISABLED &&
                                         is_oculus_audio_patch_target(info->dlpi_name);
        const bool app_candidate = !known_target && !oculus_audio_target && is_dynamic_app_elf_candidate(info->dlpi_name);
        if (!known_target && !app_candidate && !oculus_audio_target) return 0;

        char key_buf[64];
        std::snprintf(key_buf, sizeof(key_buf), "@%llx", static_cast<unsigned long long>(info->dlpi_addr));
        std::string elf_key = std::string(info->dlpi_name) + key_buf;

        auto* c = static_cast<CollectCtx*>(data);
        ParsedElfDynamic elf;
        if (!parse_elf_dynamic(info, elf) || (app_candidate && !elf.needed.any())) {
            c->ignored_keys.push_back(std::move(elf_key));
            return 0;
        }

        CandidateElf cand;
        cand.name = info->dlpi_name;
        cand.key = std::move(elf_key);
        cand.dyn = elf;
        cand.oculus_audio_target = oculus_audio_target;
        cand.app_candidate = app_candidate;
        c->candidates.push_back(std::move(cand));
        return 0;
    }, &collect);

    std::vector<CandidateElf> pending;
    {
        std::lock_guard<std::mutex> lock(g_patch_mutex);
        for (auto& k : collect.ignored_keys) {
            g_patched_elfs.insert(std::move(k));
        }
        pending.reserve(collect.candidates.size());
        for (auto& cand : collect.candidates) {
            if (g_patched_elfs.count(cand.key) == 0) {
                pending.push_back(std::move(cand));
            }
        }
    }
    if (pending.empty()) return;

    std::vector<CandidateElf> ready;
    ready.reserve(pending.size());
    for (auto& cand : pending) {
        const bool pqb_shim = is_pqb_shim_library(cand.name.c_str());
        if (allow_defer && !pqb_shim && !cand.oculus_audio_target) {
            bool deferred = false;
            if ((cand.dyn.needed.openxr && !g_ovrport_openxr_handle.load(std::memory_order_acquire)) ||
                (cand.dyn.needed.ovrplatform && !g_ovrplatform_handle.load(std::memory_order_acquire))) {
                want_preload = true;
                deferred = true;
            }
            if (cand.dyn.needed.vrapi && !g_vrapi_handle.load(std::memory_order_acquire)) {
                want_vrapi = true;
                deferred = true;
            }
            if (cand.dyn.needed.ovrplugin && !g_ovrplugin_handle.load(std::memory_order_acquire)) {
                want_ovrplugin = true;
                deferred = true;
            }
            if (deferred) continue;
        }
        ready.push_back(std::move(cand));
    }
    if (ready.empty()) return;

    // Resolve all target dlsym/wrapper addresses and snapshot /proc/self/maps outside g_patch_mutex.
    struct PreparedElf {
        CandidateElf cand;
        std::vector<ResolvedSlotPatch> patches;
    };
    std::vector<PreparedElf> prepared;
    prepared.reserve(ready.size());
    for (auto& cand : ready) {
        const bool pqb_shim = is_pqb_shim_library(cand.name.c_str());
        ElfPatchPolicy policy;
        if (cand.oculus_audio_target) {
            policy.patch_sysprop_only = true;
        } else {
            const bool known_engine = is_engine_openxr_patch_target(cand.name.c_str());
            policy.patch_openxr_dlsym = known_engine || (cand.app_candidate && cand.dyn.needed.any());
            policy.patch_openxr_syms = known_engine || (!pqb_shim && cand.dyn.needed.openxr);
            policy.patch_ovrplatform_syms = !pqb_shim && cand.dyn.needed.ovrplatform;
            policy.patch_ovrplugin_syms = !pqb_shim && cand.dyn.needed.ovrplugin;
            policy.patch_vrapi_syms = !pqb_shim && cand.dyn.needed.vrapi;
            policy.patch_ovrplatform_brand = match_library_name(cand.name.c_str(), "libpqb_ovrplatform.so");
            policy.patch_lemonloader = match_library_name(cand.name.c_str(), "libBootstrap.so");
        }

        PreparedElf prep;
        prep.cand = std::move(cand);
        if (prep.cand.dyn.jmprel && prep.cand.dyn.jmprel_count > 0) {
            collect_rela_patches(prep.cand.dyn.base, prep.cand.dyn.jmprel, prep.cand.dyn.jmprel_count,
                                 prep.cand.dyn.symtab, prep.cand.dyn.strtab, policy, prep.patches);
        }
        if (prep.cand.dyn.rela && prep.cand.dyn.rela_count > 0) {
            collect_rela_patches(prep.cand.dyn.base, prep.cand.dyn.rela, prep.cand.dyn.rela_count,
                                 prep.cand.dyn.symtab, prep.cand.dyn.strtab, policy, prep.patches);
        }
        prepared.push_back(std::move(prep));
    }

    const std::vector<VmaRegion> regions = snapshot_proc_maps();

    struct PatchLogEntry {
        std::string name;
        int count = 0;
        bool oculus_audio = false;
        ElfNeededFlags needed;
    };
    std::vector<PatchLogEntry> logs;

    // Hold g_patch_mutex only while checking g_patched_elfs and writing GOT slots (no linker/log calls).
    {
        std::lock_guard<std::mutex> lock(g_patch_mutex);
        PageWriteBatch page_batch(regions);
        for (const auto& prep : prepared) {
            if (!g_patched_elfs.insert(prep.cand.key).second) continue;
            int n = 0;
            for (const auto& p : prep.patches) {
                if (page_batch.write_slot(p.slot, p.replacement, p.saved_orig)) {
                    n++;
                }
            }
            if (n > 0) {
                logs.push_back({prep.cand.name, n, prep.cand.oculus_audio_target, prep.cand.dyn.needed});
            }
        }
    }

    for (const auto& entry : logs) {
        if (entry.oculus_audio) {
            PQB_HOOK(TAG, "Oculus Audio SDK sysprop spoof active on %s (slots=%d)",
                     entry.name.c_str(), entry.count);
        } else if (entry.needed.any()) {
            PQB_HOOK(TAG, "ELF64 PLT/GOT patched %s (slots=%d needed=oxr:%d,ovr:%d,ovrp:%d,vrapi:%d)",
                     entry.name.c_str(), entry.count,
                     entry.needed.openxr ? 1 : 0,
                     entry.needed.ovrplatform ? 1 : 0,
                     entry.needed.ovrplugin ? 1 : 0,
                     entry.needed.vrapi ? 1 : 0);
        } else {
            PQB_HOOK(TAG, "ELF64 PLT/GOT patched %s (slots=%d)", entry.name.c_str(), entry.count);
        }
    }
}

void patch_loaded_target_elfs() {
    bool want_preload = false;
    bool want_vrapi = false;
    bool want_ovrplugin = false;
    patch_loaded_target_elfs_once(true, want_preload, want_vrapi, want_ovrplugin);
    if (!want_preload && !want_vrapi && !want_ovrplugin) return;

    preload_all_shims(false);
    if (want_vrapi) {
        load_shim("libpqb_pxr_api.so", "libpxr_api.so", RTLD_NOW);
        load_shim("libpico_vrapi_shim.so", "libvrapi.so", RTLD_NOW);
    }
    if (want_ovrplugin) {
        load_shim("libpqb_ovrplugin.so", "libOVRPlugin.so", RTLD_NOW);
    }

    bool dummy_preload = false;
    bool dummy_vrapi = false;
    bool dummy_ovrplugin = false;
    patch_loaded_target_elfs_once(false, dummy_preload, dummy_vrapi, dummy_ovrplugin);
}

void* load_via_fd(const std::string& path, const std::string& basename, int flags) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return nullptr;
    android_dlextinfo ext{};
    ext.flags = ANDROID_DLEXT_USE_LIBRARY_FD;
    ext.library_fd = fd;
    void* handle = call_orig_android_dlopen_ext(basename.c_str(), flags, &ext);
    close(fd);
    return handle;
}

void* load_shim(const std::string& basename, const char* orig_name, int flags) {
    {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        auto it = g_handle_cache.find(basename);
        if (it != g_handle_cache.end() && it->second != nullptr) return it->second;
    }

    const int load_flags = (flags & ~RTLD_GLOBAL) | RTLD_LOCAL;
    const bool prev = g_in_redirect;
    g_in_redirect = true;

    void* handle = call_orig_dlopen(basename.c_str(), load_flags);
    if (!handle) {
        PQB_INFO(TAG, "public dlopen(%s) failed: %s", basename.c_str(), dlerror());
        std::string system_path = std::string("/system/lib64/") + basename;
        handle = call_orig_dlopen(system_path.c_str(), load_flags);
        if (!handle) {
            PQB_INFO(TAG, "path dlopen(%s) failed: %s", system_path.c_str(), dlerror());
            std::string fd_path = system_path;
            if (access(fd_path.c_str(), R_OK) != 0 && !g_native_lib_dir.empty()) {
                fd_path = g_native_lib_dir + "/" + basename;
            }
            handle = load_via_fd(fd_path, basename, load_flags);
            if (!handle) {
                PQB_ERROR(TAG, "all load strategies failed for %s: %s", basename.c_str(), dlerror());
            }
        }
    }
    g_in_redirect = prev;

    bool newly_loaded = false;
    if (handle) {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        auto [it, inserted] = g_handle_cache.emplace(basename, handle);
        if (inserted || it->second == nullptr) {
            it->second = handle;
            newly_loaded = true;
            if (basename == "libpqb_ovrport_openxr.so") {
                g_ovrport_openxr_handle.store(handle, std::memory_order_release);
            } else if (basename == "libpqb_ovrplatform.so") {
                g_ovrplatform_handle.store(handle, std::memory_order_release);
            } else if (basename == "libpqb_ovrplugin.so") {
                g_ovrplugin_handle.store(handle, std::memory_order_release);
            } else if (basename == "libpico_vrapi_shim.so") {
                g_vrapi_handle.store(handle, std::memory_order_release);
            }
        } else {
            handle = it->second;
        }
    }
    if (newly_loaded) {
        PQB_HOOK(TAG, "Loaded %s -> %s handle=%p", orig_name ? orig_name : basename.c_str(), basename.c_str(), handle);
    }
    if (newly_loaded && basename == "libpqb_ovrport_openxr.so") {
        pqb::openxr_on_loader_loaded(handle);
    }
    if (newly_loaded && !g_in_preload && is_elf_patch_target(basename.c_str())) {
        patch_loaded_target_elfs();
    }
    if (newly_loaded &&
        (basename == "libpqb_ovrplatform.so" || basename == "libpqb_pxrplatform.so")) {
        JavaVM* vm = g_dlopen_java_vm.load(std::memory_order_acquire);
        if (vm) {
            using JniOnLoadFn = jint (*)(JavaVM*, void*);
            auto on_load = reinterpret_cast<JniOnLoadFn>(dlsym(handle, "JNI_OnLoad"));
            if (on_load) {
                jint ver = on_load(vm, nullptr);
                PQB_HOOK(TAG, "Invoked JNI_OnLoad on %s -> 0x%x", basename.c_str(), ver);
            }
        }
    }
    return handle;
}

void preload_all_shims(bool patch_after) {
    if (g_in_preload) return;
    bool did_preload = false;
    std::call_once(g_preload_once, [&did_preload]() {
        struct PreloadGuard {
            bool& flag;
            explicit PreloadGuard(bool& f) : flag(f) { flag = true; }
            ~PreloadGuard() { flag = false; }
        } guard(g_in_preload);

        PQB_INFO(TAG, "Preloading PicoXR + OVRPort runtime shims (once per process)");
        struct Preload { const char* basename; const char* orig; };
        static const Preload kPreloads[] = {
            {"libpqb_pxr_api.so", "libpxr_api.so"},
            {"libpqb_openxr_pico.so", "libopenxr_loader_pico.so"},
            {"libpqb_ovrport_openxr.so", "libopenxr_loader.so"},
            {"libpqb_pxrplatform.so", "libpxrplatformloader.so"},
            {"libpqb_ovrplatform_meta.so", "libovrplatformloader_meta.so"},
            {"libpqb_ovrplatform_meta_q1.so", "libovrplatformloader_meta_q1.so"},
            {"libpqb_ovrplatform.so", "libovrplatformloader.so"},
        };
        for (const auto& p : kPreloads) {
            load_shim(p.basename, p.orig, RTLD_NOW);
        }
        did_preload = true;
    });
    if (did_preload && patch_after) {
        patch_loaded_target_elfs();
    }
}

bool mark_dlopen_handle_seen(void* handle) {
    if (!handle) return false;
    std::lock_guard<std::mutex> lock(g_seen_handles_mutex);
    return g_seen_dlopen_handles.insert(handle).second;
}

void* hook_dlopen(const char* filename, int flags) {
    const void* caller = __builtin_return_address(0);
    if (!g_in_redirect && !is_system_library(filename)) {
        if (filename && std::strstr(filename, "/data/app/")) preload_all_shims();
        RedirectTarget target;
        if (resolve_redirect(filename, target)) {
            PQB_INFO(TAG, "dlopen intercepted: %s -> %s", filename, target.shim_basename.c_str());
            preload_all_shims();
            if (target.preload_pxr) load_shim("libpqb_pxr_api.so", "libpxr_api.so", RTLD_NOW);
            void* handle = load_shim(target.shim_basename, filename, flags);
            if (handle) return handle;
        }
    }
    void* handle = call_orig_dlopen_with_caller(filename, flags, caller);
    if (handle && !g_in_redirect) {
        const bool known_target = is_elf_patch_target(filename);
        if (known_target || is_app_dlopen_candidate(filename)) {
            if (known_target && match_library_name(filename, "libBootstrap.so")) {
                void* expected = nullptr;
                g_bootstrap_handle.compare_exchange_strong(expected, handle, std::memory_order_acq_rel);
            }
            if (mark_dlopen_handle_seen(handle)) {
                if (known_target) {
                    PQB_INFO(TAG, "target dlopen loaded: %s handle=%p", filename, handle);
                }
                patch_loaded_target_elfs();
            }
        }
    }
    return handle;
}

void* hook_android_dlopen_ext(const char* filename, int flags, const android_dlextinfo* extinfo) {
    const void* caller = __builtin_return_address(0);
    if (!g_in_redirect && !is_system_library(filename)) {
        if (filename && std::strstr(filename, "/data/app/")) preload_all_shims();
        RedirectTarget target;
        if (resolve_redirect(filename, target)) {
            PQB_INFO(TAG, "android_dlopen_ext intercepted: %s -> %s", filename, target.shim_basename.c_str());
            preload_all_shims();
            if (target.preload_pxr) load_shim("libpqb_pxr_api.so", "libpxr_api.so", RTLD_NOW);
            void* handle = load_shim(target.shim_basename, filename, flags);
            if (handle) return handle;
        }
    }
    void* handle = call_orig_android_dlopen_ext_with_caller(filename, flags, extinfo, caller);
    if (handle && !g_in_redirect) {
        const bool known_target = is_elf_patch_target(filename);
        if (known_target || is_app_dlopen_candidate(filename)) {
            if (known_target && match_library_name(filename, "libBootstrap.so")) {
                void* expected = nullptr;
                g_bootstrap_handle.compare_exchange_strong(expected, handle, std::memory_order_acq_rel);
            }
            if (mark_dlopen_handle_seen(handle)) {
                if (known_target) {
                    PQB_INFO(TAG, "target android_dlopen_ext loaded: %s handle=%p", filename, handle);
                }
                patch_loaded_target_elfs();
            }
        }
    }
    return handle;
}

void hook_lemonloader_get_data_dir() {
    const void* caller = __builtin_return_address(0);
    using GetEnvFn = JNIEnv* (*)();
    void* handle = g_bootstrap_handle.load(std::memory_order_acquire);
    if (!handle) {
        handle = call_orig_dlopen_with_caller("libBootstrap.so", RTLD_NOW | RTLD_NOLOAD, caller);
    }
    if (handle) {
        auto get_env_fn = reinterpret_cast<GetEnvFn>(dlsym(handle, "_ZN4Core6GetEnvEv"));
        auto** data_dir_ptr = reinterpret_cast<char**>(dlsym(handle, "_ZN11AndroidData7DataDirE"));
        auto* current_activity_ptr = reinterpret_cast<jobject*>(dlsym(handle, "_ZN11AndroidData15CurrentActivityE"));
        if (get_env_fn && data_dir_ptr) {
            JNIEnv* env = get_env_fn();
            if (env) {
                auto clear_exc = [env]() -> bool {
                    if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                        return true;
                    }
                    return false;
                };

                jclass up_cls = env->FindClass("com/unity3d/player/UnityPlayer");
                if (clear_exc()) {
                    if (up_cls) env->DeleteLocalRef(up_cls);
                    up_cls = nullptr;
                }
                if (up_cls) {
                    jfieldID fid = env->GetStaticFieldID(up_cls, "currentActivity", "Landroid/app/Activity;");
                    jobject act = (!clear_exc() && fid) ? env->GetStaticObjectField(up_cls, fid) : nullptr;
                    if (clear_exc()) {
                        if (act) env->DeleteLocalRef(act);
                        act = nullptr;
                    }
                    if (act) {
                        if (current_activity_ptr) {
                            static std::mutex g_lemon_act_mutex;
                            static jobject g_lemon_act_gref = nullptr;
                            std::lock_guard<std::mutex> lock(g_lemon_act_mutex);
                            if (!g_lemon_act_gref || !env->IsSameObject(g_lemon_act_gref, act)) {
                                if (g_lemon_act_gref) {
                                    env->DeleteGlobalRef(g_lemon_act_gref);
                                }
                                g_lemon_act_gref = env->NewGlobalRef(act);
                            }
                            *current_activity_ptr = g_lemon_act_gref;
                        }
                        jclass act_cls = env->FindClass("android/app/Activity");
                        if (clear_exc()) {
                            if (act_cls) env->DeleteLocalRef(act_cls);
                            act_cls = nullptr;
                        }
                        jmethodID get_ext = act_cls
                            ? env->GetMethodID(act_cls, "getExternalFilesDir", "(Ljava/lang/String;)Ljava/io/File;")
                            : nullptr;
                        if (clear_exc()) get_ext = nullptr;
                        jobject file_obj = get_ext
                            ? env->CallObjectMethod(act, get_ext, nullptr)
                            : nullptr;
                        if (clear_exc()) {
                            if (file_obj) env->DeleteLocalRef(file_obj);
                            file_obj = nullptr;
                        }
                        jclass file_cls = file_obj
                            ? env->FindClass("java/io/File")
                            : nullptr;
                        if (clear_exc()) {
                            if (file_cls) env->DeleteLocalRef(file_cls);
                            file_cls = nullptr;
                        }
                        jmethodID to_str = file_cls
                            ? env->GetMethodID(file_cls, "toString", "()Ljava/lang/String;")
                            : nullptr;
                        if (clear_exc()) to_str = nullptr;
                        jstring jpath = to_str
                            ? static_cast<jstring>(env->CallObjectMethod(file_obj, to_str))
                            : nullptr;
                        if (clear_exc()) {
                            if (jpath) env->DeleteLocalRef(jpath);
                            jpath = nullptr;
                        }
                        bool ok = false;
                        if (jpath) {
                            const char* utf = env->GetStringUTFChars(jpath, nullptr);
                            if (utf) {
                                static std::mutex g_lemon_dir_mutex;
                                static char* g_lemon_data_dir = nullptr;
                                std::lock_guard<std::mutex> lock(g_lemon_dir_mutex);
                                if (!g_lemon_data_dir || std::strcmp(g_lemon_data_dir, utf) != 0) {
                                    std::free(g_lemon_data_dir);
                                    g_lemon_data_dir = strdup(utf);
                                }
                                *data_dir_ptr = g_lemon_data_dir;
                                env->ReleaseStringUTFChars(jpath, utf);
                                ok = (*data_dir_ptr != nullptr);
                            }
                            env->DeleteLocalRef(jpath);
                        }
                        if (file_cls) env->DeleteLocalRef(file_cls);
                        if (file_obj) env->DeleteLocalRef(file_obj);
                        if (act_cls) env->DeleteLocalRef(act_cls);
                        env->DeleteLocalRef(act);
                        env->DeleteLocalRef(up_cls);
                        if (ok) {
                            PQB_HOOK(TAG, "Fixed LemonLoader AndroidData::DataDir UAF -> %s", *data_dir_ptr);
                            return;
                        }
                    } else {
                        env->DeleteLocalRef(up_cls);
                    }
                }
                clear_exc();
            }
        }
    }
    void* old_fn = g_old_lemonloader_get_data_dir.load(std::memory_order_acquire);
    if (old_fn) {
        reinterpret_cast<void (*)()>(old_fn)();
    }
}

int hook_system_property_get(const char* name, char* value) {
    if (name && value && g_config.spoof_profile != SpoofProfile::DISABLED) {
        const char* model = nullptr;
        const char* device = nullptr;
        const char* board = nullptr;
        const char* brand = "oculus";
        const char* manufacturer = "Oculus";
        const char* fingerprint = nullptr;
        switch (g_config.spoof_profile) {
            case SpoofProfile::QUEST_3:
                model = "Quest 3";
                device = "eureka";
                board = "kalama";
                brand = "oculus";
                manufacturer = "Oculus";
                fingerprint = "oculus/eureka/eureka:14/UP1A.231005.007.A1/52371960020200150:user/release-keys";
                break;
            case SpoofProfile::QUEST_2:
                model = "Quest 2";
                device = "hollywood";
                board = "kona";
                brand = "oculus";
                manufacturer = "Oculus";
                fingerprint = "oculus/hollywood/hollywood:14/UP1A.231005.007.A1/52371960020200150:user/release-keys";
                break;
            case SpoofProfile::QUEST_1:
                model = "Quest";
                device = "monterey";
                board = "napali";
                brand = "oculus";
                manufacturer = "Oculus";
                fingerprint = "oculus/monterey/monterey:10/QQ3A.200805.001/52371960020200150:user/release-keys";
                break;
            case SpoofProfile::DISABLED:
                break;
        }
        const char* spoofed = nullptr;
        if (std::strcmp(name, "ro.product.brand") == 0 ||
            std::strcmp(name, "ro.product.system.brand") == 0 ||
            std::strcmp(name, "ro.product.system_ext.brand") == 0 ||
            std::strcmp(name, "ro.product.product.brand") == 0) {
            spoofed = brand;
        } else if (std::strcmp(name, "ro.product.manufacturer") == 0 ||
                   std::strcmp(name, "ro.product.system.manufacturer") == 0 ||
                   std::strcmp(name, "ro.product.system_ext.manufacturer") == 0 ||
                   std::strcmp(name, "ro.product.product.manufacturer") == 0) {
            spoofed = manufacturer;
        } else if (std::strcmp(name, "ro.product.model") == 0 ||
                   std::strcmp(name, "ro.product.system.model") == 0 ||
                   std::strcmp(name, "ro.product.system_ext.model") == 0 ||
                   std::strcmp(name, "ro.product.product.model") == 0) {
            spoofed = model;
        } else if (std::strcmp(name, "ro.product.device") == 0 ||
                   std::strcmp(name, "ro.product.name") == 0 ||
                   std::strcmp(name, "ro.build.product") == 0 ||
                   std::strcmp(name, "ro.product.system.device") == 0 ||
                   std::strcmp(name, "ro.product.system.name") == 0 ||
                   std::strcmp(name, "ro.product.system_ext.device") == 0 ||
                   std::strcmp(name, "ro.product.system_ext.name") == 0 ||
                   std::strcmp(name, "ro.product.product.device") == 0 ||
                   std::strcmp(name, "ro.product.product.name") == 0) {
            spoofed = device;
        } else if (std::strcmp(name, "ro.product.board") == 0) {
            spoofed = board;
        } else if (std::strcmp(name, "ro.ovr.os.api.version") == 0) {
            spoofed = "160";
        } else if (std::strcmp(name, "ro.vros.build.version") == 0) {
            spoofed = "210";
        } else if (std::strcmp(name, "ro.ovr.displaydensity") == 0) {
            spoofed = "25.5";
        } else if (std::strcmp(name, "ro.build.fingerprint") == 0 ||
                   std::strcmp(name, "ro.system.build.fingerprint") == 0 ||
                   std::strcmp(name, "ro.system_ext.build.fingerprint") == 0) {
            spoofed = fingerprint;
        }
        if (spoofed) {
            size_t len = std::strlen(spoofed);
            if (len >= PROP_VALUE_MAX) len = PROP_VALUE_MAX - 1;
            std::memcpy(value, spoofed, len);
            value[len] = '\0';
            return static_cast<int>(len);
        }
    }
    using PropGetFn = int (*)(const char*, char*);
    void* old_fn = g_old_system_property_get.load(std::memory_order_acquire);
    if (old_fn) {
        return reinterpret_cast<PropGetFn>(old_fn)(name, value);
    }
    return __system_property_get(name, value);
}

char* hook_ovrplatform_strcasestr(const char* haystack, const char* needle) {
    if (haystack && needle && g_config.spoof_profile != SpoofProfile::DISABLED) {
        // libpqb_ovrplatform.so queries Java Build.MANUFACTURER (spoofed to "Oculus" by Xposed)
        // and calls strcasestr(mfg, "oculus" / "meta" / "pico") to pick its platform backend.
        // Prevent it from routing to libovrplatformloader_meta.so on a Pico host.
        const bool spoofed_mfg =
            (::strcasecmp(haystack, "Oculus") == 0 || ::strcasecmp(haystack, "Meta") == 0);
        if (spoofed_mfg) {
            if (::strcasecmp(needle, "oculus") == 0 || ::strcasecmp(needle, "meta") == 0) {
                return nullptr;
            }
            if (::strcasecmp(needle, "pico") == 0) {
                static const bool kRealHostIsPico = []() {
                    char mfg[PROP_VALUE_MAX] = {};
                    char brand[PROP_VALUE_MAX] = {};
                    __system_property_get("ro.product.manufacturer", mfg);
                    __system_property_get("ro.product.brand", brand);
                    return (::strcasestr(mfg, "pico") != nullptr ||
                            ::strcasestr(brand, "pico") != nullptr ||
                            ::strcasestr(mfg, "bytedance") != nullptr ||
                            ::strcasestr(brand, "bytedance") != nullptr);
                }();
                return kRealHostIsPico ? const_cast<char*>(haystack) : nullptr;
            }
        }
    }
    using StrcasestrFn = char* (*)(const char*, const char*);
    void* old_fn = g_old_strcasestr.load(std::memory_order_acquire);
    if (old_fn) {
        return reinterpret_cast<StrcasestrFn>(old_fn)(haystack, needle);
    }
    return const_cast<char*>(::strcasestr(haystack, needle));
}

void* hook_dlsym(void* handle, const char* symbol) {
    const void* caller = __builtin_return_address(0);
    using DlsymFn = void* (*)(void*, const char*);
    void* res = nullptr;
    void* old_dlsym = g_old_dlsym.load(std::memory_order_acquire);
    if (g_loader_dlsym && caller) {
        res = g_loader_dlsym(handle, symbol, caller);
    } else if (old_dlsym) {
        res = reinterpret_cast<DlsymFn>(old_dlsym)(handle, symbol);
    } else {
        res = dlsym(handle, symbol);
    }
    if (res != nullptr && symbol != nullptr && !g_in_redirect && std::strncmp(symbol, "xr", 2) == 0) {
        void* wrapped = pqb::openxr_wrap_proc_addr(symbol, res);
        if (wrapped != nullptr) {
            return wrapped;
        }
    }
    if (res != nullptr && symbol != nullptr && !g_in_redirect &&
        g_config.enable_ovr_platform_shim && std::strncmp(symbol, "ovr_", 4) == 0) {
        void* shimmed = pqb::ovr_platform::get_verified_proc(symbol, res);
        if (shimmed != nullptr && shimmed != res) {
            return shimmed;
        }
    }
    if (g_config.fix_vulkan_load_op && res != nullptr && symbol != nullptr && !g_in_redirect &&
        std::strncmp(symbol, "vk", 2) == 0) {
        if (std::strcmp(symbol, "vkGetInstanceProcAddr") == 0) {
            g_orig_vkGetInstanceProcAddr.store(
                reinterpret_cast<PFN_vkGetInstanceProcAddr>(res), std::memory_order_release);
            PQB_HOOK(TAG, "dlsym(vkGetInstanceProcAddr) -> hooked for Adreno loadOp fix");
            return reinterpret_cast<void*>(hook_vkGetInstanceProcAddr);
        }
        if (std::strcmp(symbol, "vkGetDeviceProcAddr") == 0) {
            g_orig_vkGetDeviceProcAddr.store(
                reinterpret_cast<PFN_vkGetDeviceProcAddr>(res), std::memory_order_release);
            PQB_HOOK(TAG, "dlsym(vkGetDeviceProcAddr) -> hooked for Adreno loadOp fix");
            return reinterpret_cast<void*>(hook_vkGetDeviceProcAddr);
        }
        if (std::strcmp(symbol, "vkCreateRenderPass") == 0) {
            g_orig_vkCreateRenderPass.store(
                reinterpret_cast<PFN_vkCreateRenderPass>(res), std::memory_order_release);
            return reinterpret_cast<void*>(hook_vkCreateRenderPass);
        }
        if (std::strcmp(symbol, "vkCreateRenderPass2") == 0 ||
            std::strcmp(symbol, "vkCreateRenderPass2KHR") == 0) {
            g_orig_vkCreateRenderPass2.store(
                reinterpret_cast<PFN_vkCreateRenderPass2>(res), std::memory_order_release);
            return reinterpret_cast<void*>(hook_vkCreateRenderPass2);
        }
        if (std::strcmp(symbol, "vkDestroyDevice") == 0) {
            g_orig_vkDestroyDevice.store(
                reinterpret_cast<PFN_vkDestroyDevice>(res), std::memory_order_release);
            return reinterpret_cast<void*>(hook_vkDestroyDevice);
        }
    }
    return res;
}

}

void set_dlopen_java_vm(JavaVM* vm) {
    g_dlopen_java_vm.store(vm, std::memory_order_release);
}

void install_plt_hooks(void* api_ptr, const PackageConfig& config, const std::string& shim_lib_dir) {
    if (g_hooks_installed.load()) return;
    g_config = config;
    g_native_lib_dir = shim_lib_dir;
    g_loader_dlopen = reinterpret_cast<LoaderDlopenFn>(dlsym(RTLD_DEFAULT, "__loader_dlopen"));
    g_loader_android_dlopen_ext = reinterpret_cast<LoaderAndroidDlopenExtFn>(dlsym(RTLD_DEFAULT, "__loader_android_dlopen_ext"));
    g_loader_dlsym = reinterpret_cast<LoaderDlsymFn>(dlsym(RTLD_DEFAULT, "__loader_dlsym"));

    zygisk::Api* api = static_cast<zygisk::Api*>(api_ptr);
    if (!api) {
        PQB_ERROR(TAG, "install_plt_hooks: api is null");
        return;
    }

    std::set<std::pair<dev_t, ino_t>> targets;
    FILE* f = fopen("/proc/self/maps", "r");
    if (f) {
        char line[1024];
        while (fgets(line, sizeof(line), f)) {
            char perms[8];
            unsigned long offset;
            unsigned int maj, min;
            unsigned long inode;
            char path[512];
            path[0] = '\0';
            if (sscanf(line, "%*s %7s %lx %x:%x %lu %511s", perms, &offset, &maj, &min, &inode, path) < 5) continue;
            if (inode == 0 || !is_zygisk_init_target(path)) continue;
            targets.insert({static_cast<dev_t>(makedev(maj, min)), static_cast<ino_t>(inode)});
        }
        fclose(f);
    }

    std::vector<void*> old_dl_slots(targets.size(), nullptr);
    std::vector<void*> old_ext_slots(targets.size(), nullptr);
    size_t idx = 0;
    for (const auto& t : targets) {
        api->pltHookRegister(t.first, t.second, "dlopen", reinterpret_cast<void*>(hook_dlopen), &old_dl_slots[idx]);
        api->pltHookRegister(t.first, t.second, "android_dlopen_ext", reinterpret_cast<void*>(hook_android_dlopen_ext), &old_ext_slots[idx]);
        idx++;
    }

    bool commit = api->pltHookCommit();
    for (size_t i = 0; i < targets.size(); ++i) {
        if (old_dl_slots[i]) {
            void* expected = nullptr;
            g_old_dlopen.compare_exchange_strong(expected, old_dl_slots[i], std::memory_order_acq_rel);
        }
        if (old_ext_slots[i]) {
            void* expected = nullptr;
            g_old_android_dlopen_ext.compare_exchange_strong(expected, old_ext_slots[i], std::memory_order_acq_rel);
        }
    }
    g_hooks_installed.store(commit);
    PQB_INFO(TAG, "pltHookCommit=%d targets=%zu loaderDlsym=%d", commit ? 1 : 0, targets.size(), g_loader_dlsym ? 1 : 0);
    patch_loaded_target_elfs();
}

}
