#include "logger.hpp"

#include <android/log.h>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <sys/socket.h>
#include <unistd.h>

namespace pqb {

namespace {
std::mutex g_log_mutex;
int g_companion_fd = -1;
std::string g_pkg_name;
}

void init_logger_fd(int companion_fd, const std::string& package_name) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (g_companion_fd >= 0 && g_companion_fd != companion_fd) {
        close(g_companion_fd);
    }
    g_companion_fd = companion_fd;
    if (g_companion_fd >= 0) {
        int flags = fcntl(g_companion_fd, F_GETFL, 0);
        if (flags >= 0) {
            fcntl(g_companion_fd, F_SETFL, flags | O_NONBLOCK);
        }
    }
    g_pkg_name = package_name;
}

static const char* level_to_str(LogLevel level) {
    switch (level) {
        case LogLevel::INFO: return "INFO";
        case LogLevel::HOOK: return "HOOK";
        case LogLevel::MISSING_SYMBOL: return "MISSING_SYMBOL";
        case LogLevel::ERROR: return "ERROR";
    }
    return "INFO";
}

static int level_to_android(LogLevel level) {
    switch (level) {
        case LogLevel::INFO: return ANDROID_LOG_INFO;
        case LogLevel::HOOK: return ANDROID_LOG_INFO;
        case LogLevel::MISSING_SYMBOL: return ANDROID_LOG_WARN;
        case LogLevel::ERROR: return ANDROID_LOG_ERROR;
    }
    return ANDROID_LOG_INFO;
}

void log_msg(LogLevel level, const char* tag, const char* fmt, ...) {
    char msg_buf[1536];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg_buf, sizeof(msg_buf), fmt, args);
    va_end(args);

    __android_log_print(level_to_android(level), "PicoQuestBridge", "[%s][%s] %s",
                        level_to_str(level), tag, msg_buf);

    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (g_companion_fd < 0) return;

    struct timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm_info{};
    localtime_r(&ts.tv_sec, &tm_info);

    char time_buf[32];
    std::strftime(time_buf, sizeof(time_buf), "%H:%M:%S", &tm_info);

    char line_buf[2048];
    int len = std::snprintf(line_buf, sizeof(line_buf), "%s.%03ld [%s] [%s] (%s) %s\n",
                            time_buf, ts.tv_nsec / 1000000L,
                            level_to_str(level), tag,
                            g_pkg_name.empty() ? "shim" : g_pkg_name.c_str(),
                            msg_buf);
    if (len > 0) {
        size_t to_send = static_cast<size_t>(len) < sizeof(line_buf) ? static_cast<size_t>(len) : sizeof(line_buf) - 1;
        ssize_t written = -1;
        do {
            written = send(g_companion_fd, line_buf, to_send, MSG_NOSIGNAL | MSG_DONTWAIT);
        } while (written < 0 && errno == EINTR);

        if (written < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            close(g_companion_fd);
            g_companion_fd = -1;
        }
    }
}

}
