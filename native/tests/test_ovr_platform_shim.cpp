#include "ovr_platform_store.hpp"

#include <cstdint>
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

    require(pqb::ovr_platform::valid_store_component("cloud_v2"), "valid component should pass");
    require(!pqb::ovr_platform::valid_store_component(""), "empty component should fail");
    require(!pqb::ovr_platform::valid_store_component("."), "dot component should fail");
    require(!pqb::ovr_platform::valid_store_component(".."), "dotdot component should fail");
    require(!pqb::ovr_platform::valid_store_component("foo..bar"), "embedded dotdot component should fail");
    require(pqb::ovr_platform::valid_store_component(std::string(128, 'a')), "128-char component should pass");
    require(!pqb::ovr_platform::valid_store_component(std::string(129, 'a')), "129-char component should fail");

    require(pqb::ovr_platform::store_value(root_string, "cloud_v2", "save_1", "quest-state"),
            "store should write valid value");
    require(pqb::ovr_platform::store_value(root_string, "cloud_v2", "save_1", "quest-state-updated-payload"),
            "atomic overwrite should update value");
    std::string loaded;
    require(pqb::ovr_platform::load_value(root_string, "cloud_v2", "save_1", loaded),
            "load should read stored value");
    require(loaded == "quest-state-updated-payload", "loaded bytes should match overwritten value");

    std::string prefix;
    uint64_t total_size = 0;
    require(pqb::ovr_platform::load_value_prefix(root_string, "cloud_v2", "save_1", 11, prefix, total_size),
            "load_value_prefix should read header slice");
    require(prefix == "quest-state", "prefix should match leading bytes");
    require(total_size == std::string("quest-state-updated-payload").size(), "total_size should match full payload");

    const auto keys = pqb::ovr_platform::list_keys(root_string, "cloud_v2");
    require(keys.size() == 1 && keys.front() == "save_1", "list should return stored key");
    require(!pqb::ovr_platform::store_value(root_string, "../escape", "key", "bad"),
            "path traversal category should be rejected");
    require(!pqb::ovr_platform::store_value(root_string, "cloud_v2", "../escape", "bad"),
            "path traversal key should be rejected");
    require(!pqb::ovr_platform::store_value(root_string, "cloud_v2", "foo..bar", "bad"),
            "embedded dotdot key should be rejected");
    require(pqb::ovr_platform::delete_value(root_string, "cloud_v2", "save_1"),
            "delete should remove stored value");
    require(!pqb::ovr_platform::load_value(root_string, "cloud_v2", "save_1", loaded),
            "deleted value should not load");
    std::filesystem::remove_all(root, ec);
    return 0;
}
