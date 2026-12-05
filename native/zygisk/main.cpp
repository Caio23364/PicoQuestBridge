#include "config.hpp"
#include "dlopen_hook.hpp"
#include "logger.hpp"
#include "openxr_hooks.hpp"
#include "zygisk.hpp"

#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <jni.h>
#include <mutex>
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

// Legacy restricted locations, read only by the root companion as a fallback.
constexpr const char* kLegacyDisableFlagPath = "/data/adb/pico_quest_bridge/disable";
constexpr const char* kLegacyFileLogFlagPath = "/data/adb/pico_quest_bridge/file_log_enabled";
constexpr const char* kLegacyLibDirPath = "/data/adb/pico_quest_bridge/lib_dir.txt";

struct CompanionReply {
    uint8_t enabled = 0;
    uint8_t file_log_enabled = 1;
    pqb::PackageConfig config;
    char lib_dir[256] = {};
};

std::mutex g_companion_file_mutex;

bool read_exact(int fd, void* buf, size_t len) {
    uint8_t* p = static_cast<uint8_t*>(buf);
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(fd, p + got, len - got);
        if (n <= 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

bool write_exact(int fd, const void* buf, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(buf);
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(fd, p + sent, len - sent);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool flag_present(const char* primary, const char* legacy) {
    return access(primary, F_OK) == 0 || access(legacy, F_OK) == 0;
}

bool is_file_logging_enabled() {
    const char* path = access(kFileLogFlagPath, F_OK) == 0 ? kFileLogFlagPath
                                                           : kLegacyFileLogFlagPath;
    std::ifstream ifs(path);
    if (!ifs.is_open()) return true;
    char c = '1';
    ifs >> c;
    return c != '0';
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

std::string read_lib_dir() {
    std::string dir = read_lib_dir_from(kLibDirPath);
    if (!dir.empty()) return dir;
    dir = read_lib_dir_from(kLegacyLibDirPath);
    if (!dir.empty()) return dir;
    return find_installed_manager_lib_dir();
}

void append_log_bytes(const std::string& pkg, const char* data, size_t len) {
    if (!is_file_logging_enabled()) return;

    std::lock_guard<std::mutex> lock(g_companion_file_mutex);
    mkdir(pqb::kRuntimeDir, 0777);
    mkdir(kLogsDir, 0777);

    std::string pkg_log = std::string(kLogsDir) + "/" + pkg + ".log";
    if (FILE* fp = std::fopen(pkg_log.c_str(), "a")) {
        std::fwrite(data, 1, len, fp);
        std::fclose(fp);
    }
    if (FILE* fp = std::fopen(kLiveLogPath, "a")) {
        std::fwrite(data, 1, len, fp);
        std::fclose(fp);
    }
    if (FILE* fp = std::fopen(kPublicLogPath, "a")) {
        std::fwrite(data, 1, len, fp);
        std::fclose(fp);
    }
}

void companion_handler(int client_fd) {
    if (FILE* hb = std::fopen(kHeartbeatPath, "w")) {
        std::fputs("v4\n", hb);
        std::fclose(hb);
    }

    uint32_t pkg_len = 0;
    if (!read_exact(client_fd, &pkg_len, sizeof(pkg_len)) || pkg_len == 0 || pkg_len > 256) {
        close(client_fd);
        return;
    }

    std::string pkg(pkg_len, '\0');
    if (!read_exact(client_fd, pkg.data(), pkg_len)) {
        close(client_fd);
        return;
    }

    CompanionReply reply{};
    reply.file_log_enabled = is_file_logging_enabled() ? 1 : 0;

    if (!flag_present(kDisableFlagPath, kLegacyDisableFlagPath)) {
        // Parse the config here, in the root companion, so the sandboxed app
        // process never opens a restricted path at runtime. The parsed struct
        // is sent back and kept in memory by the module.
        if (pqb::load_package_config(pkg, reply.config)) {
            reply.enabled = 1;
            std::string dir = read_lib_dir();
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
        if (n <= 0) break;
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
           pkg.rfind("com.bytedance.", 0) == 0 ||
           pkg.rfind("com.qualcomm.", 0) == 0 ||
           pkg.rfind("com.qti.", 0) == 0;
}

} // namespace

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
        PQB_INFO("Zygisk", "preAppSpecialize: pkg=%s uid=%d", pkg_name_.c_str(), args->uid);

        if (is_protected_system_package(pkg_name_)) {
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        // Config is fetched here (privileged phase) via the root companion and
        // kept in memory, so no restricted file is read during game runtime.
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
            PQB_INFO("Zygisk", "config: %s not enabled (ok=%d)", pkg_name_.c_str(), ok ? 1 : 0);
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

        // Stage 1: PLT hooks via Zygisk API
        // Collect (dev,inode) from /proc/self/maps for loader libs
        // (simplified: register for libnativeloader, libart, libopenjdk, libandroid_runtime)
        // We do a basic registration; full implementation in install_plt_hooks
        pqb::install_plt_hooks(api_, config_, lib_dir_);
        pqb::openxr_apply_config(config_);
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
