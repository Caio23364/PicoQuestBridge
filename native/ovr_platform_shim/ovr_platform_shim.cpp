#include "ovr_platform_hooks.hpp"
#include "ovr_platform_internal.hpp"
#include "ovr_platform_store.hpp"

#include "logger.hpp"

#include <cstring>
#include <memory>

using namespace pqb::ovr_platform;
using namespace pqb::ovr_platform::internal;

extern "C" {
uint64_t ovr_CloudStorage_Save(const char*, const char*, const void*, unsigned int, long long, const char*);
uint64_t ovr_CloudStorage_Load(const char*, const char*);
uint64_t ovr_CloudStorage_LoadMetadata(const char*, const char*);
uint64_t ovr_CloudStorage_LoadBucketMetadata(const char*);
uint64_t ovr_CloudStorage_Delete(const char*, const char*);
uint64_t ovr_Achievements_Unlock(const char*);
void* ovr_PopMessage();
void ovr_FreeMessage(void*);
bool ovr_Message_IsError(void*);
int32_t ovr_Message_GetType(void*);
uint64_t ovr_Message_GetRequestID(void*);
void* ovr_Message_GetError(void*);
const char* ovr_Message_GetString(void*);
void* ovr_Message_GetCloudStorageData(void*);
void* ovr_Message_GetCloudStorageMetadata(void*);
void* ovr_Message_GetCloudStorageMetadataArray(void*);
void* ovr_Message_GetCloudStorageUpdateResponse(void*);
void* ovr_Message_GetCloudStorageConflictMetadata(void*);
void* ovr_Message_GetAchievementUpdate(void*);
const char* ovr_CloudStorageData_GetBucket(void*);
const void* ovr_CloudStorageData_GetData(void*);
uint32_t ovr_CloudStorageData_GetDataSize(void*);
const char* ovr_CloudStorageData_GetKey(void*);
const char* ovr_CloudStorageMetadata_GetBucket(void*);
int64_t ovr_CloudStorageMetadata_GetCounter(void*);
uint32_t ovr_CloudStorageMetadata_GetDataSize(void*);
const char* ovr_CloudStorageMetadata_GetExtraData(void*);
const char* ovr_CloudStorageMetadata_GetKey(void*);
uint64_t ovr_CloudStorageMetadata_GetSaveTime(void*);
int32_t ovr_CloudStorageMetadata_GetStatus(void*);
const char* ovr_CloudStorageMetadata_GetVersionHandle(void*);
void* ovr_CloudStorageMetadataArray_GetElement(void*, size_t);
size_t ovr_CloudStorageMetadataArray_GetSize(void*);
const char* ovr_CloudStorageMetadataArray_GetNextUrl(void*);
bool ovr_CloudStorageMetadataArray_HasNextPage(void*);
const char* ovr_CloudStorageUpdateResponse_GetBucket(void*);
const char* ovr_CloudStorageUpdateResponse_GetKey(void*);
int32_t ovr_CloudStorageUpdateResponse_GetStatus(void*);
const char* ovr_CloudStorageUpdateResponse_GetVersionHandle(void*);
void* ovr_CloudStorageConflictMetadata_GetLocal(void*);
void* ovr_CloudStorageConflictMetadata_GetRemote(void*);
const char* ovr_AchievementUpdate_GetName(void*);
bool ovr_AchievementUpdate_GetJustUnlocked(void*);
const char* ovr_Error_GetMessage(void*);
const char* ovr_Error_GetDisplayableMessage(void*);
int32_t ovr_Error_GetCode(void*);
int32_t ovr_Error_GetHttpCode(void*);
}

namespace pqb::ovr_platform {

void set_package_context(const std::string& package_name, const std::string& app_files_dir) {
    std::lock_guard<std::mutex> lock(g_context_mutex);
    g_package_name = package_name;
    g_app_files_dir = app_files_dir;
    PQB_INFO("OvrPlatformShim", "Offline platform store configured for %s", g_package_name.c_str());
}

void* get_verified_proc(const char* symbol_name, void* original_proc) {
    if (!symbol_name || !original_proc) return original_proc;
    if (std::strncmp(symbol_name, "ovr_Entitlement_", 16) == 0) return original_proc;

    struct Entry { const char* name; void* replacement; };
    static const Entry kEntries[] = {
        {"ovr_CloudStorage_Save", reinterpret_cast<void*>(&ovr_CloudStorage_Save)},
        {"ovr_CloudStorage_Load", reinterpret_cast<void*>(&ovr_CloudStorage_Load)},
        {"ovr_CloudStorage_LoadMetadata", reinterpret_cast<void*>(&ovr_CloudStorage_LoadMetadata)},
        {"ovr_CloudStorage_LoadBucketMetadata", reinterpret_cast<void*>(&ovr_CloudStorage_LoadBucketMetadata)},
        {"ovr_CloudStorage_Delete", reinterpret_cast<void*>(&ovr_CloudStorage_Delete)},
        {"ovr_Achievements_Unlock", reinterpret_cast<void*>(&ovr_Achievements_Unlock)},
        {"ovr_PopMessage", reinterpret_cast<void*>(&ovr_PopMessage)},
        {"ovr_FreeMessage", reinterpret_cast<void*>(&ovr_FreeMessage)},
        {"ovr_Message_IsError", reinterpret_cast<void*>(&ovr_Message_IsError)},
        {"ovr_Message_GetType", reinterpret_cast<void*>(&ovr_Message_GetType)},
        {"ovr_Message_GetRequestID", reinterpret_cast<void*>(&ovr_Message_GetRequestID)},
        {"ovr_Message_GetError", reinterpret_cast<void*>(&ovr_Message_GetError)},
        {"ovr_Message_GetString", reinterpret_cast<void*>(&ovr_Message_GetString)},
        {"ovr_Message_GetCloudStorageData", reinterpret_cast<void*>(&ovr_Message_GetCloudStorageData)},
        {"ovr_Message_GetCloudStorageMetadata", reinterpret_cast<void*>(&ovr_Message_GetCloudStorageMetadata)},
        {"ovr_Message_GetCloudStorageMetadataArray", reinterpret_cast<void*>(&ovr_Message_GetCloudStorageMetadataArray)},
        {"ovr_Message_GetCloudStorageUpdateResponse", reinterpret_cast<void*>(&ovr_Message_GetCloudStorageUpdateResponse)},
        {"ovr_Message_GetCloudStorageConflictMetadata", reinterpret_cast<void*>(&ovr_Message_GetCloudStorageConflictMetadata)},
        {"ovr_Message_GetAchievementUpdate", reinterpret_cast<void*>(&ovr_Message_GetAchievementUpdate)},
        {"ovr_CloudStorageData_GetBucket", reinterpret_cast<void*>(&ovr_CloudStorageData_GetBucket)},
        {"ovr_CloudStorageData_GetData", reinterpret_cast<void*>(&ovr_CloudStorageData_GetData)},
        {"ovr_CloudStorageData_GetDataSize", reinterpret_cast<void*>(&ovr_CloudStorageData_GetDataSize)},
        {"ovr_CloudStorageData_GetKey", reinterpret_cast<void*>(&ovr_CloudStorageData_GetKey)},
        {"ovr_CloudStorageMetadata_GetBucket", reinterpret_cast<void*>(&ovr_CloudStorageMetadata_GetBucket)},
        {"ovr_CloudStorageMetadata_GetCounter", reinterpret_cast<void*>(&ovr_CloudStorageMetadata_GetCounter)},
        {"ovr_CloudStorageMetadata_GetDataSize", reinterpret_cast<void*>(&ovr_CloudStorageMetadata_GetDataSize)},
        {"ovr_CloudStorageMetadata_GetExtraData", reinterpret_cast<void*>(&ovr_CloudStorageMetadata_GetExtraData)},
        {"ovr_CloudStorageMetadata_GetKey", reinterpret_cast<void*>(&ovr_CloudStorageMetadata_GetKey)},
        {"ovr_CloudStorageMetadata_GetSaveTime", reinterpret_cast<void*>(&ovr_CloudStorageMetadata_GetSaveTime)},
        {"ovr_CloudStorageMetadata_GetStatus", reinterpret_cast<void*>(&ovr_CloudStorageMetadata_GetStatus)},
        {"ovr_CloudStorageMetadata_GetVersionHandle", reinterpret_cast<void*>(&ovr_CloudStorageMetadata_GetVersionHandle)},
        {"ovr_CloudStorageMetadataArray_GetElement", reinterpret_cast<void*>(&ovr_CloudStorageMetadataArray_GetElement)},
        {"ovr_CloudStorageMetadataArray_GetSize", reinterpret_cast<void*>(&ovr_CloudStorageMetadataArray_GetSize)},
        {"ovr_CloudStorageMetadataArray_GetNextUrl", reinterpret_cast<void*>(&ovr_CloudStorageMetadataArray_GetNextUrl)},
        {"ovr_CloudStorageMetadataArray_HasNextPage", reinterpret_cast<void*>(&ovr_CloudStorageMetadataArray_HasNextPage)},
        {"ovr_CloudStorageUpdateResponse_GetBucket", reinterpret_cast<void*>(&ovr_CloudStorageUpdateResponse_GetBucket)},
        {"ovr_CloudStorageUpdateResponse_GetKey", reinterpret_cast<void*>(&ovr_CloudStorageUpdateResponse_GetKey)},
        {"ovr_CloudStorageUpdateResponse_GetStatus", reinterpret_cast<void*>(&ovr_CloudStorageUpdateResponse_GetStatus)},
        {"ovr_CloudStorageUpdateResponse_GetVersionHandle", reinterpret_cast<void*>(&ovr_CloudStorageUpdateResponse_GetVersionHandle)},
        {"ovr_CloudStorageConflictMetadata_GetLocal", reinterpret_cast<void*>(&ovr_CloudStorageConflictMetadata_GetLocal)},
        {"ovr_CloudStorageConflictMetadata_GetRemote", reinterpret_cast<void*>(&ovr_CloudStorageConflictMetadata_GetRemote)},
        {"ovr_AchievementUpdate_GetName", reinterpret_cast<void*>(&ovr_AchievementUpdate_GetName)},
        {"ovr_AchievementUpdate_GetJustUnlocked", reinterpret_cast<void*>(&ovr_AchievementUpdate_GetJustUnlocked)},
        {"ovr_Error_GetMessage", reinterpret_cast<void*>(&ovr_Error_GetMessage)},
        {"ovr_Error_GetDisplayableMessage", reinterpret_cast<void*>(&ovr_Error_GetDisplayableMessage)},
        {"ovr_Error_GetCode", reinterpret_cast<void*>(&ovr_Error_GetCode)},
        {"ovr_Error_GetHttpCode", reinterpret_cast<void*>(&ovr_Error_GetHttpCode)},
    };
    for (const Entry& entry : kEntries) {
        if (std::strcmp(symbol_name, entry.name) == 0) {
            if (original_proc != entry.replacement) {
                std::lock_guard<std::mutex> lock(g_orig_mutex);
                g_orig_procs[entry.name] = original_proc;
                if (std::strcmp(entry.name, "ovr_PopMessage") == 0) {
                    g_orig_pop_message.store(reinterpret_cast<void* (*)()>(original_proc),
                                             std::memory_order_release);
                }
            }
            return entry.replacement;
        }
    }
    return original_proc;
}

}

extern "C" {

uint64_t ovr_CloudStorage_Save(const char* bucket, const char* key, const void* data,
                              unsigned int data_size, long long counter, const char* extra_data) {
    const std::string orig_bucket = (bucket && bucket[0] != '\0') ? bucket : "default";
    const std::string orig_key = (key && key[0] != '\0') ? key : "default";
    OvrMessage* message = new_message(kMessageCloudStorageSave);
    const std::string root = store_root();
    const std::string payload(data ? static_cast<const char*>(data) : "", data ? data_size : 0);
    const bool stored = !root.empty() && store_value(
        root, kCloudCategory, metadata_key(orig_bucket, orig_key),
        encode_blob(orig_bucket, orig_key, counter, extra_data ? extra_data : "", payload));
    if (stored) {
        finish_update(message, orig_bucket, orig_key, CloudStorageUpdateStatus::Ok);
    } else {
        message->has_error = true;
        message->error.code = 100;
        message->error.message = "Local offline store unavailable";
        finish_update(message, orig_bucket, orig_key, CloudStorageUpdateStatus::Unknown);
    }
    enqueue(message);
    return message->request_id;
}

uint64_t ovr_CloudStorage_Load(const char* bucket, const char* key) {
    const std::string orig_bucket = (bucket && bucket[0] != '\0') ? bucket : "default";
    const std::string orig_key = (key && key[0] != '\0') ? key : "default";
    OvrMessage* message = new_message(kMessageCloudStorageLoad);
    std::string blob;
    const std::string root = store_root();
    auto& load_payload = ensure_payload<CloudStorageLoadPayload>(message);
    if (!root.empty() && load_value(root, kCloudCategory, metadata_key(orig_bucket, orig_key), blob) &&
        decode_blob(blob, load_payload.meta, load_payload.data)) {
        if (load_payload.meta.bucket.empty()) load_payload.meta.bucket = orig_bucket;
        if (load_payload.meta.key.empty()) load_payload.meta.key = orig_key;
        load_payload.data.bucket = load_payload.meta.bucket;
        load_payload.data.key = load_payload.meta.key;
        load_payload.meta.version_handle = load_payload.meta.bucket + "/" + load_payload.meta.key;
    } else {
        message->has_error = true;
        message->error.code = 100;
        message->error.message = "Key not found in local offline store";
    }
    enqueue(message);
    return message->request_id;
}

uint64_t ovr_CloudStorage_LoadMetadata(const char* bucket, const char* key) {
    const std::string orig_bucket = (bucket && bucket[0] != '\0') ? bucket : "default";
    const std::string orig_key = (key && key[0] != '\0') ? key : "default";
    OvrMessage* message = new_message(kMessageCloudStorageLoadMetadata);
    const std::string root = store_root();
    const std::string store_key = metadata_key(orig_bucket, orig_key);
    auto& meta = ensure_payload<CloudStorageMetadata>(message);
    std::string prefix;
    uint64_t total_size = 0;
    size_t data_offset = 0;
    uint32_t needed_bytes = 0;
    bool loaded = false;
    if (!root.empty() && load_value_prefix(root, kCloudCategory, store_key, 4096u, prefix, total_size)) {
        loaded = decode_blob_header(prefix, total_size, meta, data_offset, &needed_bytes);
        if (!loaded && needed_bytes > 4096u &&
            load_value_prefix(root, kCloudCategory, store_key, needed_bytes, prefix, total_size)) {
            loaded = decode_blob_header(prefix, total_size, meta, data_offset);
        }
    }
    if (loaded) {
        if (meta.bucket.empty()) meta.bucket = orig_bucket;
        if (meta.key.empty()) meta.key = orig_key;
        meta.version_handle = meta.bucket + "/" + meta.key;
    } else {
        message->has_error = true;
        message->error.code = 100;
        message->error.message = "Metadata not found in local offline store";
    }
    enqueue(message);
    return message->request_id;
}

uint64_t ovr_CloudStorage_LoadBucketMetadata(const char* bucket) {
    const std::string orig_bucket = (bucket && bucket[0] != '\0') ? bucket : "default";
    OvrMessage* message = new_message(kMessageCloudStorageLoadBucketMetadata);
    auto& array = ensure_payload<CloudStorageMetadataArray>(message);
    const std::string root = store_root();
    for (const std::string& stored : list_keys(root, kCloudCategory)) {
        std::string prefix;
        uint64_t total_size = 0;
        CloudStorageMetadata meta;
        size_t data_offset = 0;
        uint32_t needed_bytes = 0;
        if (!load_value_prefix(root, kCloudCategory, stored, 4096u, prefix, total_size)) continue;
        bool ok = decode_blob_header(prefix, total_size, meta, data_offset, &needed_bytes);
        if (!ok && needed_bytes > 4096u &&
            load_value_prefix(root, kCloudCategory, stored, needed_bytes, prefix, total_size)) {
            ok = decode_blob_header(prefix, total_size, meta, data_offset);
        }
        if (ok && meta.bucket == orig_bucket) {
            array.entries.push_back(std::move(meta));
        }
    }
    enqueue(message);
    return message->request_id;
}

uint64_t ovr_CloudStorage_Delete(const char* bucket, const char* key) {
    const std::string orig_bucket = (bucket && bucket[0] != '\0') ? bucket : "default";
    const std::string orig_key = (key && key[0] != '\0') ? key : "default";
    OvrMessage* message = new_message(kMessageCloudStorageDelete);
    const std::string root = store_root();
    const bool deleted = !root.empty() &&
        delete_value(root, kCloudCategory, metadata_key(orig_bucket, orig_key));
    if (!deleted) {
        message->has_error = true;
        message->error.code = 100;
        message->error.message = "Key not found in local offline store";
    }
    finish_update(message, orig_bucket, orig_key,
                  deleted ? CloudStorageUpdateStatus::Ok : CloudStorageUpdateStatus::Unknown);
    enqueue(message);
    return message->request_id;
}

uint64_t ovr_Achievements_Unlock(const char* name) {
    OvrMessage* message = new_message(kMessageAchievementsUnlock);
    const std::string orig_name = (name && name[0] != '\0') ? name : "achievement";
    const std::string achievement = safe_key(name, "achievement");
    const std::string root = store_root();
    std::string existing;
    const bool existed = !root.empty() && load_value(root, kAchievementCategory, achievement, existing);
    const bool stored = !root.empty() &&
        (existed || store_value(root, kAchievementCategory, achievement, "1"));
    auto& upd = ensure_payload<AchievementUpdate>(message);
    upd.name = orig_name;
    if (stored) {
        upd.just_unlocked = !existed;
    } else {
        upd.just_unlocked = false;
        message->has_error = true;
        message->error.code = 100;
        message->error.message = "Local offline store unavailable";
    }
    enqueue(message);
    return message->request_id;
}

void* ovr_PopMessage() {
    if (g_queue_count.load(std::memory_order_acquire) != 0) {
        std::lock_guard<std::mutex> lock(g_queue_mutex);
        if (!g_queue.empty()) {
            void* message = g_queue.front();
            g_queue.pop_front();
            g_queue_count.store(g_queue.size(), std::memory_order_release);
            return message;
        }
    }
    using PopFn = void* (*)();
    PopFn orig = g_orig_pop_message.load(std::memory_order_acquire);
    if (!orig) {
        orig = original<PopFn>("ovr_PopMessage");
        if (orig) g_orig_pop_message.store(orig, std::memory_order_release);
    }
    return orig ? orig() : nullptr;
}

void ovr_FreeMessage(void* message) {
    if (message) {
        OvrMessage* to_delete = nullptr;
        {
            std::lock_guard<std::mutex> lock(g_handle_mutex);
            const auto msg_it = g_owned_messages.find(message);
            if (msg_it != g_owned_messages.end()) {
                g_owned_messages.erase(msg_it);
                to_delete = static_cast<OvrMessage*>(message);
                for (const void* payload_ptr : to_delete->owned_payloads) {
                    g_payload_owner.erase(payload_ptr);
                }
                to_delete->owned_payloads.clear();
            }
        }
        if (to_delete) {
            delete to_delete;
            return;
        }
    }
    auto orig = original<void (*)(void*)>("ovr_FreeMessage");
    if (orig) orig(message);
}

bool ovr_Message_IsError(void* message) {
    if (message && is_owned_message(message)) return static_cast<OvrMessage*>(message)->has_error;
    auto orig = original<bool (*)(void*)>("ovr_Message_IsError");
    return orig ? orig(message) : false;
}

int32_t ovr_Message_GetType(void* message) {
    if (message && is_owned_message(message)) return static_cast<int32_t>(static_cast<OvrMessage*>(message)->type);
    auto orig = original<int32_t (*)(void*)>("ovr_Message_GetType");
    return orig ? orig(message) : 0;
}

uint64_t ovr_Message_GetRequestID(void* message) {
    if (message && is_owned_message(message)) return static_cast<OvrMessage*>(message)->request_id;
    auto orig = original<uint64_t (*)(void*)>("ovr_Message_GetRequestID");
    return orig ? orig(message) : 0;
}

void* ovr_Message_GetError(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        return own_payload(owned, owned->error);
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetError");
    return orig ? orig(message) : nullptr;
}

const char* ovr_Message_GetString(void* message) {
    if (message && is_owned_message(message)) return static_cast<OvrMessage*>(message)->string_payload.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_Message_GetString");
    return orig ? orig(message) : nullptr;
}

void* ovr_Message_GetCloudStorageData(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        return own_payload(owned, ensure_payload<CloudStorageLoadPayload>(owned).data);
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetCloudStorageData");
    return orig ? orig(message) : nullptr;
}

void* ovr_Message_GetCloudStorageMetadata(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        if (auto* load = std::get_if<CloudStorageLoadPayload>(&owned->payload)) {
            return own_payload(owned, load->meta);
        }
        return own_payload(owned, ensure_payload<CloudStorageMetadata>(owned));
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetCloudStorageMetadata");
    return orig ? orig(message) : nullptr;
}

void* ovr_Message_GetCloudStorageMetadataArray(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        return own_payload(owned, ensure_payload<CloudStorageMetadataArray>(owned));
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetCloudStorageMetadataArray");
    return orig ? orig(message) : nullptr;
}

void* ovr_Message_GetCloudStorageUpdateResponse(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        return own_payload(owned, ensure_payload<CloudStorageUpdateResponse>(owned));
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetCloudStorageUpdateResponse");
    return orig ? orig(message) : nullptr;
}

void* ovr_Message_GetCloudStorageConflictMetadata(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        auto& holder = ensure_payload<std::unique_ptr<CloudStorageConflictMetadata>>(owned);
        if (!holder) holder = std::make_unique<CloudStorageConflictMetadata>();
        return own_payload(owned, *holder);
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetCloudStorageConflictMetadata");
    return orig ? orig(message) : nullptr;
}

void* ovr_Message_GetAchievementUpdate(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        return own_payload(owned, ensure_payload<AchievementUpdate>(owned));
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetAchievementUpdate");
    return orig ? orig(message) : nullptr;
}

const char* ovr_CloudStorageData_GetBucket(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageData*>(handle)->bucket.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_CloudStorageData_GetBucket");
    return orig ? orig(handle) : nullptr;
}

const void* ovr_CloudStorageData_GetData(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageData*>(handle)->data.data();
    auto orig = original<const void* (*)(void*)>("ovr_CloudStorageData_GetData");
    return orig ? orig(handle) : nullptr;
}

uint32_t ovr_CloudStorageData_GetDataSize(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<uint32_t>(static_cast<CloudStorageData*>(handle)->data.size());
    auto orig = original<uint32_t (*)(void*)>("ovr_CloudStorageData_GetDataSize");
    return orig ? orig(handle) : 0;
}

const char* ovr_CloudStorageData_GetKey(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageData*>(handle)->key.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_CloudStorageData_GetKey");
    return orig ? orig(handle) : nullptr;
}

const char* ovr_CloudStorageMetadata_GetBucket(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageMetadata*>(handle)->bucket.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_CloudStorageMetadata_GetBucket");
    return orig ? orig(handle) : nullptr;
}

int64_t ovr_CloudStorageMetadata_GetCounter(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageMetadata*>(handle)->counter;
    auto orig = original<int64_t (*)(void*)>("ovr_CloudStorageMetadata_GetCounter");
    return orig ? orig(handle) : 0;
}

uint32_t ovr_CloudStorageMetadata_GetDataSize(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageMetadata*>(handle)->data_size;
    auto orig = original<uint32_t (*)(void*)>("ovr_CloudStorageMetadata_GetDataSize");
    return orig ? orig(handle) : 0;
}

const char* ovr_CloudStorageMetadata_GetExtraData(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageMetadata*>(handle)->extra_data.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_CloudStorageMetadata_GetExtraData");
    return orig ? orig(handle) : nullptr;
}

const char* ovr_CloudStorageMetadata_GetKey(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageMetadata*>(handle)->key.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_CloudStorageMetadata_GetKey");
    return orig ? orig(handle) : nullptr;
}

uint64_t ovr_CloudStorageMetadata_GetSaveTime(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageMetadata*>(handle)->save_time;
    auto orig = original<uint64_t (*)(void*)>("ovr_CloudStorageMetadata_GetSaveTime");
    return orig ? orig(handle) : 0;
}

int32_t ovr_CloudStorageMetadata_GetStatus(void* handle) {
    if (handle && is_owned_payload(handle)) return 1;
    auto orig = original<int32_t (*)(void*)>("ovr_CloudStorageMetadata_GetStatus");
    return orig ? orig(handle) : 0;
}

const char* ovr_CloudStorageMetadata_GetVersionHandle(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageMetadata*>(handle)->version_handle.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_CloudStorageMetadata_GetVersionHandle");
    return orig ? orig(handle) : nullptr;
}

void* ovr_CloudStorageMetadataArray_GetElement(void* handle, size_t index) {
    if (handle && is_owned_payload(handle)) {
        auto* array = static_cast<CloudStorageMetadataArray*>(handle);
        if (index >= array->entries.size()) return nullptr;
        return own_subpayload(handle, &array->entries[index]);
    }
    auto orig = original<void* (*)(void*, size_t)>("ovr_CloudStorageMetadataArray_GetElement");
    return orig ? orig(handle, index) : nullptr;
}

size_t ovr_CloudStorageMetadataArray_GetSize(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageMetadataArray*>(handle)->entries.size();
    auto orig = original<size_t (*)(void*)>("ovr_CloudStorageMetadataArray_GetSize");
    return orig ? orig(handle) : 0;
}

const char* ovr_CloudStorageMetadataArray_GetNextUrl(void* handle) {
    if (handle && is_owned_payload(handle)) return nullptr;
    auto orig = original<const char* (*)(void*)>("ovr_CloudStorageMetadataArray_GetNextUrl");
    return orig ? orig(handle) : nullptr;
}

bool ovr_CloudStorageMetadataArray_HasNextPage(void* handle) {
    if (handle && is_owned_payload(handle)) return false;
    auto orig = original<bool (*)(void*)>("ovr_CloudStorageMetadataArray_HasNextPage");
    return orig ? orig(handle) : false;
}

const char* ovr_CloudStorageUpdateResponse_GetBucket(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageUpdateResponse*>(handle)->bucket.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_CloudStorageUpdateResponse_GetBucket");
    return orig ? orig(handle) : nullptr;
}

const char* ovr_CloudStorageUpdateResponse_GetKey(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageUpdateResponse*>(handle)->key.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_CloudStorageUpdateResponse_GetKey");
    return orig ? orig(handle) : nullptr;
}

int32_t ovr_CloudStorageUpdateResponse_GetStatus(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<int32_t>(static_cast<CloudStorageUpdateResponse*>(handle)->status);
    auto orig = original<int32_t (*)(void*)>("ovr_CloudStorageUpdateResponse_GetStatus");
    return orig ? orig(handle) : 0;
}

const char* ovr_CloudStorageUpdateResponse_GetVersionHandle(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageUpdateResponse*>(handle)->version_handle.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_CloudStorageUpdateResponse_GetVersionHandle");
    return orig ? orig(handle) : nullptr;
}

void* ovr_CloudStorageConflictMetadata_GetLocal(void* handle) {
    if (handle && is_owned_payload(handle)) {
        auto* conflict = static_cast<CloudStorageConflictMetadata*>(handle);
        return own_subpayload(handle, &conflict->local);
    }
    auto orig = original<void* (*)(void*)>("ovr_CloudStorageConflictMetadata_GetLocal");
    return orig ? orig(handle) : nullptr;
}

void* ovr_CloudStorageConflictMetadata_GetRemote(void* handle) {
    if (handle && is_owned_payload(handle)) {
        auto* conflict = static_cast<CloudStorageConflictMetadata*>(handle);
        return own_subpayload(handle, &conflict->remote);
    }
    auto orig = original<void* (*)(void*)>("ovr_CloudStorageConflictMetadata_GetRemote");
    return orig ? orig(handle) : nullptr;
}

const char* ovr_AchievementUpdate_GetName(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<AchievementUpdate*>(handle)->name.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_AchievementUpdate_GetName");
    return orig ? orig(handle) : nullptr;
}

bool ovr_AchievementUpdate_GetJustUnlocked(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<AchievementUpdate*>(handle)->just_unlocked;
    auto orig = original<bool (*)(void*)>("ovr_AchievementUpdate_GetJustUnlocked");
    return orig ? orig(handle) : false;
}

const char* ovr_Error_GetMessage(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<OvrError*>(handle)->message.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_Error_GetMessage");
    return orig ? orig(handle) : nullptr;
}

const char* ovr_Error_GetDisplayableMessage(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<OvrError*>(handle)->displayable_message.c_str();
    auto orig = original<const char* (*)(void*)>("ovr_Error_GetDisplayableMessage");
    return orig ? orig(handle) : nullptr;
}

int32_t ovr_Error_GetCode(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<OvrError*>(handle)->code;
    auto orig = original<int32_t (*)(void*)>("ovr_Error_GetCode");
    return orig ? orig(handle) : 0;
}

int32_t ovr_Error_GetHttpCode(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<OvrError*>(handle)->http_code;
    auto orig = original<int32_t (*)(void*)>("ovr_Error_GetHttpCode");
    return orig ? orig(handle) : 0;
}

}
