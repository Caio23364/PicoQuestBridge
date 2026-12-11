#pragma once

#include <string>
#include <vector>

namespace pqb::ovr_platform {

bool store_value(const std::string& root, const std::string& category,
                 const std::string& key, const std::string& value);
bool load_value(const std::string& root, const std::string& category,
                const std::string& key, std::string& value);
bool delete_value(const std::string& root, const std::string& category,
                  const std::string& key);
std::vector<std::string> list_keys(const std::string& root, const std::string& category);
bool valid_store_component(const std::string& value);

}
