#pragma once

#include "config.hpp"

#include <jni.h>
#include <string>

namespace pqb {

void set_dlopen_java_vm(JavaVM* vm);
void install_plt_hooks(void* api, const PackageConfig& config, const std::string& shim_lib_dir);

} // namespace pqb