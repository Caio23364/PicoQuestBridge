#include "config.hpp"
#include "dlopen_hook.hpp"
#include "logger.hpp"
#include "openxr_hooks.hpp"
#include "ovr_platform_hooks.hpp"
#include "zygisk.hpp"

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <jni.h>
#include <mutex>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr const char* kDisableFlagPath = "/data/local/tmp/pico_quest_bridge/disable";
constexpr const char* kFileLogFlagPath = "/data/local/tmp/pico_quest_bridge/file_log_enabled";
constexpr const char* kLibDirPath = "/data/local/tmp/pico_quest_bridge/lib_dir.txt";
constexpr const char* kLogsDir = "/data/local/tmp/pico_quest_bridge/logs";
constexpr const char* kLiveLogPath = "/data/local/tmp/pico_quest_bridge/logs/pico_quest_bridge_live.txt";
constexpr const char* kPublicLogPath = "/data/media/0/Download/PicoQuestBridge_log.txt";
constexpr const char* kHeartbeatPath = "/data/local/tmp/pico_quest_bridge/zygisk_loaded";

constexpr const char* kLegacyDisableFlagPath = "/data/adb/pico_quest_bridge/disable";
constexpr const char* kLegacyFileLogFlagPath = "/data/adb/pico_quest_bridge/file_log_enabled";
constexpr const char* kLegacyLibDirPath = "/data/adb/pico_quest_bridge/lib_dir.txt";

struct CompanionReply {
    uint8_t enabled = 0;
    uint8_t file_log_enabled = 1;
    pqb::PackageConfig config;
    char lib_dir[256] = {};
};

struct FileStamp {
    dev_t dev = 0;
    ino_t ino = 0;
    off_t size = -1;
    time_t mtime_sec = 0;
    long mtime_nsec = 0;

    bool matches(const struct stat& st) const {
        return dev == st.st_dev &&
               ino == st.st_ino &&
               size == st.st_size &&
               mtime_sec == st.st_mtim.tv_sec &&
               mtime_nsec == st.st_mtim.tv_nsec;
    }

    static FileStamp from(const struct stat& st) {
        return {st.st_dev, st.st_ino, st.st_size, st.st_mtim.tv_sec, st.st_mtim.tv_nsec};
    }
};

std::mutex g_companion_file_mutex;
std::mutex g_companion_cache_mutex;
bool g_heartbeat_written = false;
bool g_log_dirs_created = false;

FileStamp g_cfg_stamp{};
std::string g_cfg_path_cached;
std::string g_cfg_json_cached;

FileStamp g_filelog_stamp{};
std::string g_filelog_path_cached;
bool g_filelog_cached = true;

FileStamp g_libdir_stamp{};
std::string g_libdir_cached;

bool read_exact(int fd, void* buf, size_t len) {
    uint8_t* p = static_cast<uint8_t*>(buf);
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(fd, p + got, len - got);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

bool write_exact(int fd, const void* buf, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(buf);
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(fd, p + sent, len - sent);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool is_safe_package_name(const std::string& name) {
    if (name.size() < 3 || name.size() > 255) return false;
    if (!std::isalpha(static_cast<unsigned char>(name[0]))) return false;
    bool prev_dot = false;
    for (char c : name) {
        const auto uc = static_cast<unsigned char>(c);
        if (c == '.') {
            if (prev_dot) return false;
            prev_dot = true;
        } else if (std::isalnum(uc) || c == '_') {
            prev_dot = false;
        } else {
            return false;
        }
    }
    return !prev_dot;
}

bool flag_present(const char* primary, const char* legacy) {
    return access(primary, F_OK) == 0 || access(legacy, F_OK) == 0;
}

std::string read_text_file(const char* path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

bool is_file_logging_enabled_cached() {
    std::lock_guard<std::mutex> lock(g_companion_cache_mutex);
    const char* candidates[2] = {kFileLogFlagPath, kLegacyFileLogFlagPath};
    for (const char* path : candidates) {
        struct stat st{};
        if (stat(path, &st) == 0) {
            if (g_filelog_path_cached == path && g_filelog_stamp.matches(st)) {
                return g_filelog_cached;
            }
            std::ifstream ifs(path);
            char c = '1';
            if (ifs.is_open()) {
                ifs >> c;
            }
            g_filelog_path_cached = path;
            g_filelog_stamp = FileStamp::from(st);
            g_filelog_cached = (c != '0');
            return g_filelog_cached;
        }
    }
    return true;
}

bool load_package_config_cached(const std::string& pkg, pqb::PackageConfig& out_cfg) {
    std::string json;
    {
        std::lock_guard<std::mutex> lock(g_companion_cache_mutex);
        const std::string primary = std::string(pqb::kRuntimeDir) + "/" + pqb::kConfigName;
        const std::string legacy = std::string(pqb::kLegacyDir) + "/" + pqb::kConfigName;
        const std::string* chosen = nullptr;
        struct stat st{};
        if (stat(primary.c_str(), &st) == 0 && st.st_size > 0) {
            chosen = &primary;
        } else if (stat(legacy.c_str(), &st) == 0 && st.st_size > 0) {
            chosen = &legacy;
        }
        if (!chosen) return false;

        if (g_cfg_path_cached == *chosen && g_cfg_stamp.matches(st) && !g_cfg_json_cached.empty()) {
            json = g_cfg_json_cached;
        } else {
            json = read_text_file(chosen->c_str());
            if (json.empty()) return false;
            g_cfg_path_cached = *chosen;
            g_cfg_stamp = FileStamp::from(st);
            g_cfg_json_cached = json;
        }
    }
    return pqb::parse_package_config(json, pkg, out_cfg);
}

std::string find_installed_manager_lib_dir() {
    DIR* top = opendir("/data/app");
    if (!top) return {};
    std::string found;
    while (struct dirent* e1 = readdir(top)) {
        if (e1->d_name[0] == '.') continue;
        std::string p1 = std::string("/data/app/") + e1->d_name;
        if (std::strstr(e1->d_name, "com.picoquest.bridge") != nullptr) {
            std::string cand = p1 + "/lib/arm64";
            if (access((cand + "/libpqb_ovrport_openxr.so").c_str(), R_OK) == 0) {
                found = cand;
                break;
            }
        }
        DIR* sub = opendir(p1.c_str());
        if (!sub) continue;
        while (struct dirent* e2 = readdir(sub)) {
            if (e2->d_name[0] == '.') continue;
            if (std::strstr(e2->d_name, "com.picoquest.bridge") != nullptr) {
                std::string cand = p1 + "/" + e2->d_name + "/lib/arm64";
                if (access((cand + "/libpqb_ovrport_openxr.so").c_str(), R_OK) == 0) {
                    found = cand;
                    break;
                }
            }
        }
        closedir(sub);
        if (!found.empty()) break;
    }
    closedir(top);
    return found;
}

std::string read_lib_dir_from(const char* path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) return {};
    std::string line;
    std::getline(ifs, line);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
        line.pop_back();
    }
    if (!line.empty() && access((line + "/libpqb_ovrport_openxr.so").c_str(), R_OK) == 0) {
        return line;
    }
    return {};
}

std::string read_lib_dir_cached() {
    std::lock_guard<std::mutex> lock(g_companion_cache_mutex);
    struct stat st{};
    if (stat(kLibDirPath, &st) == 0 && st.st_size > 0) {
        if (!g_libdir_cached.empty() && g_libdir_stamp.matches(st)) {
            return g_libdir_cached;
        }
        std::string dir = read_lib_dir_from(kLibDirPath);
        if (!dir.empty()) {
            g_libdir_stamp = FileStamp::from(st);
            g_libdir_cached = dir;
            return dir;
        }
    }
    std::string dir = read_lib_dir_from(kLegacyLibDirPath);
    if (!dir.empty()) return dir;
    if (!g_libdir_cached.empty() && access((g_libdir_cached + "/libpqb_ovrport_openxr.so").c_str(), R_OK) == 0) {
        return g_libdir_cached;
    }
    g_libdir_cached = find_installed_manager_lib_dir();
    return g_libdir_cached;
}

void ensure_heartbeat_once() {
    std::lock_guard<std::mutex> lock(g_companion_file_mutex);
    if (g_heartbeat_written && access(kHeartbeatPath, F_OK) == 0) return;
    mkdir(pqb::kRuntimeDir, 0777);
    if (FILE* hb = std::fopen(kHeartbeatPath, "w")) {
        std::fputs("v4\n", hb);
        std::fclose(hb);
        chmod(kHeartbeatPath, 0644);
        g_heartbeat_written = true;
    }
}

void append_capped(const std::string& path, const char* data, size_t len) {
    constexpr off_t kMaxLogBytes = 512 * 1024;
    struct stat st{};
    const char* mode = (stat(path.c_str(), &st) == 0 && st.st_size > kMaxLogBytes) ? "w" : "a";
    if (FILE* fp = std::fopen(path.c_str(), mode)) {
        std::fwrite(data, 1, len, fp);
        std::fclose(fp);
    }
}

void append_log_bytes(const std::string& pkg, const char* data, size_t len) {
    if (!is_file_logging_enabled_cached()) return;

    std::lock_guard<std::mutex> lock(g_companion_file_mutex);
    if (!g_log_dirs_created) {
        mkdir(pqb::kRuntimeDir, 0777);
        mkdir(kLogsDir, 0777);
        g_log_dirs_created = (access(kLogsDir, W_OK) == 0);
    }

    append_capped(std::string(kLogsDir) + "/" + pkg + ".log", data, len);
    append_capped(kLiveLogPath, data, len);
    append_capped(kPublicLogPath, data, len);
}

void companion_handler(int client_fd) {
    ensure_heartbeat_once();

    uint32_t pkg_len = 0;
    if (!read_exact(client_fd, &pkg_len, sizeof(pkg_len)) || pkg_len == 0 || pkg_len > 255) {
        close(client_fd);
        return;
    }

    std::string pkg(pkg_len, '\0');
    if (!read_exact(client_fd, pkg.data(), pkg_len) || !is_safe_package_name(pkg)) {
        close(client_fd);
        return;
    }

    CompanionReply reply{};
    if (!flag_present(kDisableFlagPath, kLegacyDisableFlagPath)) {
        if (load_package_config_cached(pkg, reply.config) && reply.config.enabled) {
            reply.enabled = 1;
            reply.file_log_enabled = is_file_logging_enabled_cached() ? 1 : 0;
            std::string dir = read_lib_dir_cached();
            if (!dir.empty()) {
                std::strncpy(reply.lib_dir, dir.c_str(), sizeof(reply.lib_dir) - 1);
            }
        }
    }

    if (!write_exact(client_fd, &reply, sizeof(reply)) || !reply.enabled) {
        close(client_fd);
        return;
    }

    char buf[4096];
    while (true) {
        ssize_t n = read(client_fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        append_log_bytes(pkg, buf, static_cast<size_t>(n));
    }
    close(client_fd);
}

std::string strip_process_suffix(const std::string& nice_name) {
    auto colon = nice_name.find(':');
    if (colon != std::string::npos) {
        return nice_name.substr(0, colon);
    }
    return nice_name;
}

bool is_protected_system_package(const std::string& pkg) {
    return pkg.empty() ||
           pkg == pqb::kManagerPackage ||
           pkg.rfind("android", 0) == 0 ||
           pkg.rfind("com.android.", 0) == 0 ||
           pkg.rfind("com.pico.", 0) == 0 ||
           pkg.rfind("com.picovr.", 0) == 0 ||
           pkg.rfind("com.picoxr.", 0) == 0 ||
           pkg.rfind("com.pvr.", 0) == 0 ||
           pkg.rfind("com.bytedance.", 0) == 0 ||
           pkg.rfind("com.qualcomm.", 0) == 0 ||
           pkg.rfind("com.qti.", 0) == 0;
}

}

class PicoQuestBridgeModule : public zygisk::ModuleBase {
public:
    void onLoad(zygisk::Api* api, JNIEnv* env) override {
        api_ = api;
        env_ = env;
    }

    void preAppSpecialize(zygisk::AppSpecializeArgs* args) override {
        if (!args || !args->nice_name || args->uid < 10000) {
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        const char* raw_name = env_->GetStringUTFChars(args->nice_name, nullptr);
        if (raw_name) {
            pkg_name_ = strip_process_suffix(raw_name);
            env_->ReleaseStringUTFChars(args->nice_name, raw_name);
        }

        if (is_protected_system_package(pkg_name_) || !is_safe_package_name(pkg_name_)) {
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        int cfd = api_->connectCompanion();
        if (cfd < 0) {
            PQB_ERROR("Zygisk", "connectCompanion failed for %s", pkg_name_.c_str());
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        uint32_t len = static_cast<uint32_t>(pkg_name_.size());
        CompanionReply reply{};
        bool ok = write_exact(cfd, &len, sizeof(len)) &&
                  write_exact(cfd, pkg_name_.data(), len) &&
                  read_exact(cfd, &reply, sizeof(reply));

        if (!ok || !reply.enabled) {
            close(cfd);
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        enabled_ = true;
        config_ = reply.config;
        lib_dir_ = reply.lib_dir;
        PQB_INFO("Zygisk", "config loaded for %s (spoof=%d, hz=%d, libDir=%s)",
                 pkg_name_.c_str(), static_cast<int>(config_.spoof_profile),
                 config_.target_refresh_rate, lib_dir_.c_str());
        if (api_->exemptFd(cfd)) {
            companion_fd_ = cfd;
        } else {
            close(cfd);
        }
    }

    void postAppSpecialize(const zygisk::AppSpecializeArgs* args) override {
        (void)args;
        if (!enabled_) return;

        pqb::init_logger_fd(companion_fd_, pkg_name_);
        PQB_INFO("Zygisk", "Native layer ACTIVE for %s (spoof=%d, swapGrip=%d, hz=%d)",
                 pkg_name_.c_str(),
                 static_cast<int>(config_.spoof_profile),
                 config_.swap_grip_trigger ? 1 : 0,
                 config_.target_refresh_rate);

        if (env_) {
            JavaVM* vm = nullptr;
            if (env_->GetJavaVM(&vm) == JNI_OK && vm) {
                pqb::openxr_set_java_vm(vm);
                pqb::set_dlopen_java_vm(vm);
            }
        }
        pqb::openxr_set_package_name(pkg_name_);
        pqb::openxr_apply_config(config_);
        if (config_.enable_ovr_platform_shim && env_) {
            std::string app_files_dir;
            jclass activity_thread = env_->FindClass("android/app/ActivityThread");
            if (activity_thread) {
                jmethodID current_application = env_->GetStaticMethodID(
                    activity_thread, "currentApplication", "()Landroid/app/Application;");
                jobject application = current_application
                    ? env_->CallStaticObjectMethod(activity_thread, current_application)
                    : nullptr;
                if (env_->ExceptionCheck()) env_->ExceptionClear();
                if (application) {
                    jclass context_class = env_->FindClass("android/content/Context");
                    jmethodID get_files_dir = context_class
                        ? env_->GetMethodID(context_class, "getFilesDir", "()Ljava/io/File;")
                        : nullptr;
                    jobject files_dir = get_files_dir
                        ? env_->CallObjectMethod(application, get_files_dir)
                        : nullptr;
                    if (env_->ExceptionCheck()) env_->ExceptionClear();
                    if (files_dir) {
                        jclass file_class = env_->FindClass("java/io/File");
                        jmethodID get_absolute_path = file_class
                            ? env_->GetMethodID(file_class, "getAbsolutePath", "()Ljava/lang/String;")
                            : nullptr;
                        jstring path = get_absolute_path
                            ? static_cast<jstring>(env_->CallObjectMethod(files_dir, get_absolute_path))
                            : nullptr;
                        if (env_->ExceptionCheck()) env_->ExceptionClear();
                        if (path) {
                            const char* utf = env_->GetStringUTFChars(path, nullptr);
                            if (utf) {
                                app_files_dir = utf;
                                env_->ReleaseStringUTFChars(path, utf);
                            }
                            env_->DeleteLocalRef(path);
                        }
                        if (get_absolute_path) env_->DeleteLocalRef(file_class);
                        env_->DeleteLocalRef(files_dir);
                    }
                    if (get_files_dir) env_->DeleteLocalRef(context_class);
                    env_->DeleteLocalRef(application);
                }
                env_->DeleteLocalRef(activity_thread);
            }
            if (!app_files_dir.empty()) {
                pqb::ovr_platform::set_package_context(pkg_name_, app_files_dir);
            } else {
                PQB_INFO("Zygisk", "OVR platform shim disabled: app files dir unavailable");
            }
        }
        pqb::install_plt_hooks(api_, config_, lib_dir_);
    }

    void preServerSpecialize(zygisk::ServerSpecializeArgs* args) override {
        (void)args;
        api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
    }

private:
    zygisk::Api* api_ = nullptr;
    JNIEnv* env_ = nullptr;
    std::string pkg_name_;
    std::string lib_dir_;
    pqb::PackageConfig config_;
    bool enabled_ = false;
    int companion_fd_ = -1;
};

REGISTER_ZYGISK_MODULE(PicoQuestBridgeModule)
REGISTER_ZYGISK_COMPANION(companion_handler)
