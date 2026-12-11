#include "ovr_platform_internal.hpp"

#include <cstring>
#include <ctime>
#include <utility>

namespace pqb::ovr_platform::internal {

const char* kCloudCategory = "cloud_storage";
const char* kAchievementCategory = "achievements";

std::mutex g_context_mutex;
std::string g_package_name;
std::string g_app_files_dir;

std::mutex g_queue_mutex;
std::deque<OvrMessage*> g_queue;
RequestId g_next_request = 1;

std::mutex g_handle_mutex;
std::unordered_set<const void*> g_owned_messages;
std::unordered_set<const void*> g_owned_payloads;
std::unordered_map<const void*, OvrMessage*> g_payload_owner;

std::mutex g_orig_mutex;
std::unordered_map<std::string, void*> g_orig_procs;

std::string store_root() {
    std::lock_guard<std::mutex> lock(g_context_mutex);
    if (g_app_files_dir.empty()) return {};
    return g_app_files_dir + "/pqb_platform";
}

std::string safe_key(const char* value, const char* fallback) {
    if (!value || value[0] == '\0') return fallback;
    std::string result(value);
    for (char& c : result) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) {
            c = '_';
        }
    }
    if (result == "." || result == "..") return fallback;
    return result;
}

std::string metadata_key(const std::string& bucket, const std::string& key) {
    return bucket + "__" + key;
}

RequestId take_request_id() {
    std::lock_guard<std::mutex> lock(g_queue_mutex);
    return g_next_request++;
}

void enqueue(OvrMessage* message) {
    if (!message) return;
    std::lock_guard<std::mutex> lock(g_queue_mutex);
    g_queue.push_back(message);
}

OvrMessage* new_message(uint32_t type) {
    auto* message = new OvrMessage();
    message->type = type;
    message->request_id = take_request_id();
    std::lock_guard<std::mutex> lock(g_handle_mutex);
    g_owned_messages.insert(message);
    return message;
}

bool is_owned_message(const void* handle) {
    std::lock_guard<std::mutex> lock(g_handle_mutex);
    return g_owned_messages.count(handle) != 0;
}

bool is_owned_payload(const void* handle) {
    std::lock_guard<std::mutex> lock(g_handle_mutex);
    return g_owned_payloads.count(handle) != 0;
}

std::string encode_blob(int64_t counter, const std::string& extra, const std::string& data) {
    std::string blob;
    const uint64_t save_time = static_cast<uint64_t>(std::time(nullptr));
    const uint32_t extra_len = static_cast<uint32_t>(extra.size());
    blob.append(reinterpret_cast<const char*>(&counter), sizeof(counter));
    blob.append(reinterpret_cast<const char*>(&save_time), sizeof(save_time));
    blob.append(reinterpret_cast<const char*>(&extra_len), sizeof(extra_len));
    blob.append(extra);
    blob.append(data);
    return blob;
}

bool decode_blob(const std::string& blob, CloudStorageMetadata& meta, CloudStorageData& data) {
    if (blob.size() < sizeof(int64_t) + sizeof(uint64_t) + sizeof(uint32_t)) return false;
    size_t offset = 0;
    std::memcpy(&meta.counter, blob.data() + offset, sizeof(meta.counter));
    offset += sizeof(meta.counter);
    std::memcpy(&meta.save_time, blob.data() + offset, sizeof(meta.save_time));
    offset += sizeof(meta.save_time);
    uint32_t extra_len = 0;
    std::memcpy(&extra_len, blob.data() + offset, sizeof(extra_len));
    offset += sizeof(extra_len);
    if (offset + extra_len > blob.size()) return false;
    meta.extra_data.assign(blob, offset, extra_len);
    offset += extra_len;
    data.data.assign(blob, offset, std::string::npos);
    meta.data_size = static_cast<uint32_t>(data.data.size());
    return true;
}

void finish_update(OvrMessage* message, const std::string& bucket, const std::string& key,
                   CloudStorageUpdateStatus status) {
    message->cloud_update.bucket = bucket;
    message->cloud_update.key = key;
    message->cloud_update.status = status;
    message->cloud_update.version_handle = bucket + "/" + key;
}

}
