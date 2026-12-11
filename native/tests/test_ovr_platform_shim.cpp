#include "ovr_platform_store.hpp"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

}

int main() {
    const auto root = std::filesystem::temp_directory_path() / "pqb-platform-store-test";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    const std::string root_string = root.string();

    require(pqb::ovr_platform::store_value(root_string, "cloud_v2", "save_1", "quest-state"),
            "store should write valid value");
    std::string loaded;
    require(pqb::ovr_platform::load_value(root_string, "cloud_v2", "save_1", loaded),
            "load should read stored value");
    require(loaded == "quest-state", "loaded bytes should match written value");
    const auto keys = pqb::ovr_platform::list_keys(root_string, "cloud_v2");
    require(keys.size() == 1 && keys.front() == "save_1", "list should return stored key");
    require(!pqb::ovr_platform::store_value(root_string, "../escape", "key", "bad"),
            "path traversal category should be rejected");
    require(!pqb::ovr_platform::store_value(root_string, "cloud_v2", "../escape", "bad"),
            "path traversal key should be rejected");
    require(pqb::ovr_platform::delete_value(root_string, "cloud_v2", "save_1"),
            "delete should remove stored value");
    require(!pqb::ovr_platform::load_value(root_string, "cloud_v2", "save_1", loaded),
            "deleted value should not load");
    std::filesystem::remove_all(root, ec);
    return 0;
}
