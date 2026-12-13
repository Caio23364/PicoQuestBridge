#pragma once

#include "ovr_platform_types.hpp"

#include <atomic>
#include <cstddef>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace pqb::ovr_platform::internal {

extern const char* kCloudCategory;
extern const char* kAchievementCategory;

extern std::mutex g_context_mutex;
extern std::string g_package_name;
extern std::string g_app_files_dir;

extern std::mutex g_queue_mutex;
extern std::deque<OvrMessage*> g_queue;
extern std::atomic<size_t> g_queue_count;
extern std::atomic<RequestId> g_next_request;

extern std::mutex g_handle_mutex;
extern std::unordered_set<const void*> g_owned_messages;
extern std::unordered_map<const void*, OvrMessage*> g_payload_owner;

extern std::mutex g_orig_mutex;
extern std::unordered_map<std::string, void*> g_orig_procs;
extern std::atomic<void* (*)()> g_orig_pop_message;

std::string store_root();
std::string safe_key(const char* value, const char* fallback);
std::string metadata_key(const std::string& bucket, const std::string& key);
RequestId take_request_id();
void enqueue(OvrMessage* message);
OvrMessage* new_message(uint32_t type);

template <typename T>
T& ensure_payload(OvrMessage* message) {
    if (auto* existing = std::get_if<T>(&message->payload)) {
        return *existing;
    }
    return message->payload.emplace<T>();
}

template <typename T>
T* own_payload(OvrMessage* message, T& payload) {
    std::lock_guard<std::mutex> lock(g_handle_mutex);
    if (g_owned_messages.count(message) != 0) {
        if (g_payload_owner.emplace(&payload, message).second) {
            message->owned_payloads.push_back(&payload);
        }
    }
    return &payload;
}

void* own_subpayload(const void* parent_payload, const void* subpayload);

bool is_owned_message(const void* handle);
bool is_owned_payload(const void* handle);

template <typename T>
T original(const char* name) {
    std::lock_guard<std::mutex> lock(g_orig_mutex);
    const auto it = g_orig_procs.find(name);
    return it == g_orig_procs.end() ? nullptr : reinterpret_cast<T>(it->second);
}

std::string encode_blob(const std::string& bucket, const std::string& key,
                        int64_t counter, const std::string& extra, const std::string& data);
bool decode_blob_header(const std::string& prefix, uint64_t total_size,
                        CloudStorageMetadata& meta, size_t& data_offset,
                        uint32_t* out_needed_header_bytes = nullptr);
bool decode_blob(const std::string& blob, CloudStorageMetadata& meta, CloudStorageData& data);
void finish_update(OvrMessage* message, const std::string& bucket, const std::string& key,
                   CloudStorageUpdateStatus status);

}
