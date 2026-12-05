#pragma once

#include "config.hpp"
#include <string>

namespace pqb {

void shadowhook_init_only();
void install_dlopen_hooks(const PackageConfig& config, const std::string& shim_lib_dir);

} // namespace pqb
