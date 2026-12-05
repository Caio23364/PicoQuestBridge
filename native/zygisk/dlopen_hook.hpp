#pragma once

#include "config.hpp"
#include <string>

namespace pqb {

void install_dlopen_hooks(const PackageConfig& config, const std::string& shim_lib_dir);

} // namespace pqb
