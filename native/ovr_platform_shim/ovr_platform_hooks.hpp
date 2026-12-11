#pragma once

#include <string>

namespace pqb::ovr_platform {

void set_package_context(const std::string& package_name, const std::string& app_files_dir);
void* get_verified_proc(const char* symbol_name, void* original_proc);

}
