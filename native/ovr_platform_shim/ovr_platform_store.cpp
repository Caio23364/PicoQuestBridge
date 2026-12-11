#include "ovr_platform_store.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string_view>

namespace pqb::ovr_platform {
namespace {

constexpr size_t kMaxValueBytes = 4u * 1024u * 1024u;

std::filesystem::path value_path(const std::string& root, const std::string& category,
                                 const std::string& key) {
    return std::filesystem::path(root) / category / (key + ".bin");
}

}

bool valid_store_component(const std::string& value) {
    if (value.empty() || value.size() > 128 || value == "." || value == "..") return false;
    for (unsigned char c : value) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return false;
    }
    return value.find("..") == std::string::npos;
}

bool store_value(const std::string& root, const std::string& category,
                 const std::string& key, const std::string& value) {
    if (root.empty() || !valid_store_component(category) || !valid_store_component(key) ||
        value.size() > kMaxValueBytes) return false;
    std::error_code ec;
    const auto dir = std::filesystem::path(root) / category;
    std::filesystem::create_directories(dir, ec);
    if (ec) return false;
    const auto path = value_path(root, category, key);
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        const uint64_t size = value.size();
        out.write(reinterpret_cast<const char*>(&size), sizeof(size));
        out.write(value.data(), static_cast<std::streamsize>(value.size()));
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(temporary, ec);
            return false;
        }
    }
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(temporary, path, ec);
    }
    if (ec) std::filesystem::remove(temporary, ec);
    return !ec;
}

bool load_value(const std::string& root, const std::string& category,
                const std::string& key, std::string& value) {
    if (root.empty() || !valid_store_component(category) || !valid_store_component(key)) return false;
    std::ifstream in(value_path(root, category, key), std::ios::binary);
    if (!in) return false;
    uint64_t size = 0;
    in.read(reinterpret_cast<char*>(&size), sizeof(size));
    if (!in || size > kMaxValueBytes) return false;
    std::string loaded(static_cast<size_t>(size), '\0');
    in.read(loaded.data(), static_cast<std::streamsize>(size));
    if (!in || in.peek() != std::char_traits<char>::eof()) return false;
    value = std::move(loaded);
    return true;
}

bool delete_value(const std::string& root, const std::string& category,
                  const std::string& key) {
    if (root.empty() || !valid_store_component(category) || !valid_store_component(key)) return false;
    std::error_code ec;
    return std::filesystem::remove(value_path(root, category, key), ec) && !ec;
}

std::vector<std::string> list_keys(const std::string& root, const std::string& category) {
    std::vector<std::string> keys;
    if (root.empty() || !valid_store_component(category)) return keys;
    std::error_code ec;
    const auto dir = std::filesystem::path(root) / category;
    if (!std::filesystem::is_directory(dir, ec)) return keys;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || ec || it->path().extension() != ".bin") continue;
        const std::string key = it->path().stem().string();
        if (valid_store_component(key)) keys.push_back(key);
    }
    std::sort(keys.begin(), keys.end());
    return keys;
}

}
