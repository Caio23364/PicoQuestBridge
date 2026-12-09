#pragma once

#include "config.hpp"

#include <string>

struct _JavaVM;
typedef _JavaVM JavaVM;

namespace pqb {

void openxr_set_java_vm(JavaVM* vm);
void openxr_set_package_name(const std::string& package_name);
void openxr_apply_config(const PackageConfig& cfg);
void openxr_on_loader_loaded(void* loader_handle);
void* openxr_wrap_proc_addr(const char* symbol_name, void* orig_fn);
void openxr_install_hooks();

} // namespace pqb
