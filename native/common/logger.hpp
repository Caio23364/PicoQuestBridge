#pragma once

#include <string>

namespace pqb {

enum class LogLevel {
    INFO,
    HOOK,
    MISSING_SYMBOL,
    ERROR
};

void init_logger_fd(int companion_fd, const std::string& package_name);
void log_msg(LogLevel level, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));

#define PQB_INFO(tag, ...) pqb::log_msg(pqb::LogLevel::INFO, tag, __VA_ARGS__)
#define PQB_HOOK(tag, ...) pqb::log_msg(pqb::LogLevel::HOOK, tag, __VA_ARGS__)
#define PQB_MISSING(tag, ...) pqb::log_msg(pqb::LogLevel::MISSING_SYMBOL, tag, __VA_ARGS__)
#define PQB_ERROR(tag, ...) pqb::log_msg(pqb::LogLevel::ERROR, tag, __VA_ARGS__)

} // namespace pqb
