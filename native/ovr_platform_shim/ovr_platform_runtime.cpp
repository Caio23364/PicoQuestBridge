#include "ovr_platform_internal.hpp"
#include "ovr_platform_store.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <utility>

namespace pqb::ovr_platform::internal {

namespace {

constexpr uint64_t kBlobMagic = 0x505142434C4F5544ULL; // "PQBCLOUD"

uint64_t fnv1a_64(const char* data, size_t len, uint64_t seed) {
    uint64_t h = seed;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<unsigned char>(data[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

std::string hash128_hex(const std::string& input) {
    const uint64_t h1 = fnv1a_64(input.data(), input.size(), 14695981039346656037ULL);
    const uint64_t h2 = fnv1a_64(input.data(), input.size(), 0x9e3779b97f4a7c15ULL);
    char buf[33];
    std::snprintf(buf, sizeof(buf), "%016llx%016llx",
                  static_cast<unsigned long long>(h1),
                  static_cast<unsigned long long>(h2));
    return std::string(buf, 32);
}

std::string sanitize_prefix(const std::string& in, size_t max_len) {
    std::string out;
    out.reserve(std::min(in.size(), max_len));
    for (unsigned char c : in) {
        if (out.size() >= max_len) break;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('_');
        }
    }
    if (out.empty()) out = "item";
    return out;
}

}

const char* kCloudCategory = "cloud_storage";
const char* kAchievementCategory = "achievements";

std::mutex g_context_mutex;
std::string g_package_name;
std::string g_app_files_dir;

std::mutex g_queue_mutex;
std::deque<OvrMessage*> g_queue;
std::atomic<size_t> g_queue_count{0};
// Start in a high non-colliding range so shim request IDs never clash with OVRPort's sequential IDs.
std::atomic<RequestId> g_next_request{0x7000000000000001ULL};

std::mutex g_handle_mutex;
std::unordered_set<const void*> g_owned_messages;
std::unordered_map<const void*, OvrMessage*> g_payload_owner;

std::mutex g_orig_mutex;
std::unordered_map<std::string, void*> g_orig_procs;
std::atomic<void* (*)()> g_orig_pop_message{nullptr};

std::string store_root() {
    std::lock_guard<std::mutex> lock(g_context_mutex);
    if (g_app_files_dir.empty()) return {};
    return g_app_files_dir + "/pqb_platform";
}

std::string safe_key(const char* value, const char* fallback) {
    if (!value || value[0] == '\0') return fallback;
    const std::string orig(value);
    std::string result = orig;
    for (char& c : result) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) {
            c = '_';
        }
    }
    for (size_t i = 0; i + 1 < result.size(); ++i) {
        if (result[i] == '.' && result[i + 1] == '.') {
            result[i] = '_';
            result[i + 1] = '_';
        }
    }
    if (result.size() > 128) {
        const uint64_t h = fnv1a_64(orig.data(), orig.size(), 14695981039346656037ULL);
        char suffix[18];
        std::snprintf(suffix, sizeof(suffix), "_%016llx", static_cast<unsigned long long>(h));
        result.resize(128 - std::strlen(suffix));
        if (!result.empty() && result.back() == '.') result.back() = '_';
        result += suffix;
    }
    if (!valid_store_component(result)) return fallback;
    return result;
}

std::string metadata_key(const std::string& bucket, const std::string& key) {
    const std::string combined = std::to_string(bucket.size()) + ":" + bucket + ":" + key;
    return "cs_" + sanitize_prefix(bucket, 24) + "_" + sanitize_prefix(key, 24) + "_" + hash128_hex(combined);
}

RequestId take_request_id() {
    return g_next_request.fetch_add(1, std::memory_order_relaxed);
}

void enqueue(OvrMessage* message) {
    if (!message) return;
    std::lock_guard<std::mutex> lock(g_queue_mutex);
    g_queue.push_back(message);
    g_queue_count.store(g_queue.size(), std::memory_order_release);
}

OvrMessage* new_message(uint32_t type) {
    auto* message = new OvrMessage();
    message->type = type;
    message->request_id = take_request_id();
    std::lock_guard<std::mutex> lock(g_handle_mutex);
    g_owned_messages.insert(message);
    return message;
}

void* own_subpayload(const void* parent_payload, const void* subpayload) {
    if (!parent_payload || !subpayload) return nullptr;
    std::lock_guard<std::mutex> lock(g_handle_mutex);
    const auto it = g_payload_owner.find(parent_payload);
    if (it == g_payload_owner.end() || !it->second) return nullptr;
    OvrMessage* owner = it->second;
    if (g_payload_owner.emplace(subpayload, owner).second) {
        owner->owned_payloads.push_back(subpayload);
    }
    return const_cast<void*>(subpayload);
}

bool is_owned_message(const void* handle) {
    std::lock_guard<std::mutex> lock(g_handle_mutex);
    return g_owned_messages.count(handle) != 0;
}

bool is_owned_payload(const void* handle) {
    std::lock_guard<std::mutex> lock(g_handle_mutex);
    return g_payload_owner.count(handle) != 0;
}

std::string encode_blob(const std::string& bucket, const std::string& key,
                        int64_t counter, const std::string& extra, const std::string& data) {
    std::string blob;
    const uint64_t save_time = static_cast<uint64_t>(std::time(nullptr));
    const uint32_t bucket_len = static_cast<uint32_t>(bucket.size());
    const uint32_t key_len = static_cast<uint32_t>(key.size());
    const uint32_t extra_len = static_cast<uint32_t>(extra.size());
    blob.reserve(sizeof(kBlobMagic) + sizeof(bucket_len) + bucket_len + sizeof(key_len) + key_len +
                 sizeof(counter) + sizeof(save_time) + sizeof(extra_len) + extra_len + data.size());
    blob.append(reinterpret_cast<const char*>(&kBlobMagic), sizeof(kBlobMagic));
    blob.append(reinterpret_cast<const char*>(&bucket_len), sizeof(bucket_len));
    blob.append(bucket);
    blob.append(reinterpret_cast<const char*>(&key_len), sizeof(key_len));
    blob.append(key);
    blob.append(reinterpret_cast<const char*>(&counter), sizeof(counter));
    blob.append(reinterpret_cast<const char*>(&save_time), sizeof(save_time));
    blob.append(reinterpret_cast<const char*>(&extra_len), sizeof(extra_len));
    blob.append(extra);
    blob.append(data);
    return blob;
}

bool decode_blob_header(const std::string& prefix, uint64_t total_size,
                        CloudStorageMetadata& meta, size_t& data_offset,
                        uint32_t* out_needed_header_bytes) {
    if (out_needed_header_bytes) *out_needed_header_bytes = 0;
    constexpr size_t kMinV2Header = sizeof(uint64_t) + sizeof(uint32_t) * 3 + sizeof(int64_t) + sizeof(uint64_t);
    if (prefix.size() < sizeof(uint64_t) || total_size < kMinV2Header) return false;

    uint64_t magic = 0;
    std::memcpy(&magic, prefix.data(), sizeof(magic));
    if (magic != kBlobMagic) return false;

    size_t offset = sizeof(uint64_t);
    if (offset + sizeof(uint32_t) > prefix.size()) return false;
    uint32_t bucket_len = 0;
    std::memcpy(&bucket_len, prefix.data() + offset, sizeof(bucket_len));
    offset += sizeof(bucket_len);
    if (bucket_len > total_size || offset + bucket_len > total_size) return false;
    if (offset + bucket_len > prefix.size()) {
        if (out_needed_header_bytes) *out_needed_header_bytes = static_cast<uint32_t>(offset + bucket_len + 64);
        return false;
    }
    meta.bucket.assign(prefix, offset, bucket_len);
    offset += bucket_len;

    if (offset + sizeof(uint32_t) > prefix.size()) {
        if (out_needed_header_bytes) *out_needed_header_bytes = static_cast<uint32_t>(offset + 64);
        return false;
    }
    uint32_t key_len = 0;
    std::memcpy(&key_len, prefix.data() + offset, sizeof(key_len));
    offset += sizeof(key_len);
    if (key_len > total_size || offset + key_len > total_size) return false;
    if (offset + key_len > prefix.size()) {
        if (out_needed_header_bytes) *out_needed_header_bytes = static_cast<uint32_t>(offset + key_len + 64);
        return false;
    }
    meta.key.assign(prefix, offset, key_len);
    offset += key_len;

    const size_t fixed_tail = sizeof(int64_t) + sizeof(uint64_t) + sizeof(uint32_t);
    if (offset + fixed_tail > total_size) return false;
    if (offset + fixed_tail > prefix.size()) {
        if (out_needed_header_bytes) *out_needed_header_bytes = static_cast<uint32_t>(offset + fixed_tail);
        return false;
    }
    std::memcpy(&meta.counter, prefix.data() + offset, sizeof(meta.counter));
    offset += sizeof(meta.counter);
    std::memcpy(&meta.save_time, prefix.data() + offset, sizeof(meta.save_time));
    offset += sizeof(meta.save_time);
    uint32_t extra_len = 0;
    std::memcpy(&extra_len, prefix.data() + offset, sizeof(extra_len));
    offset += sizeof(extra_len);

    if (extra_len > total_size || offset + extra_len > total_size) return false;
    if (offset + extra_len > prefix.size()) {
        if (out_needed_header_bytes) *out_needed_header_bytes = static_cast<uint32_t>(offset + extra_len);
        return false;
    }
    meta.extra_data.assign(prefix, offset, extra_len);
    offset += extra_len;
    meta.data_size = static_cast<uint32_t>(total_size - offset);
    meta.version_handle = meta.bucket + "/" + meta.key;
    data_offset = offset;
    return true;
}

bool decode_blob(const std::string& blob, CloudStorageMetadata& meta, CloudStorageData& data) {
    size_t data_offset = 0;
    if (!decode_blob_header(blob, blob.size(), meta, data_offset)) return false;
    data.bucket = meta.bucket;
    data.key = meta.key;
    data.data.assign(blob, data_offset, std::string::npos);
    return true;
}

void finish_update(OvrMessage* message, const std::string& bucket, const std::string& key,
                   CloudStorageUpdateStatus status) {
    auto& upd = ensure_payload<CloudStorageUpdateResponse>(message);
    upd.bucket = bucket;
    upd.key = key;
    upd.status = status;
    upd.version_handle = bucket + "/" + key;
}

}
