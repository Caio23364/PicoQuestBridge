#include "logger.hpp"

#include <cstdarg>

namespace pqb {

void init_logger_fd(int, const std::string&) {}

void log_msg(LogLevel, const char*, const char*, ...) {}

}
