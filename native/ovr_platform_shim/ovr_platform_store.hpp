#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pqb::ovr_platform {

bool store_value(const std::string& root, const std::string& category,
                 const std::string& key, const std::string& value);
bool load_value(const std::string& root, const std::string& category,
                const std::string& key, std::string& value);
bool load_value_prefix(const std::string& root, const std::string& category,
                       const std::string& key, size_t max_bytes,
                       std::string& value_prefix, uint64_t& total_size);
bool delete_value(const std::string& root, const std::string& category,
                  const std::string& key);
std::vector<std::string> list_keys(const std::string& root, const std::string& category);
bool valid_store_component(const std::string& value);

}
