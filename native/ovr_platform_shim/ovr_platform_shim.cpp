#include "ovr_platform_hooks.hpp"
#include "ovr_platform_internal.hpp"
#include "ovr_platform_store.hpp"

#include "logger.hpp"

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
    if (!symbol_name) return original_proc;
    {
        std::lock_guard<std::mutex> lock(g_orig_mutex);
        g_orig_procs[symbol_name] = original_proc;
    }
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
    if (std::strncmp(symbol_name, "ovr_Entitlement_", 16) == 0) return original_proc;
    for (const Entry& entry : kEntries) {
        if (std::strcmp(symbol_name, entry.name) == 0) return entry.replacement;
    }
    return original_proc;
}

}

extern "C" {

uint64_t ovr_CloudStorage_Save(const char* bucket, const char* key, const void* data,
                              unsigned int data_size, long long counter, const char* extra_data) {
    const std::string safe_bucket = safe_key(bucket, "default");
    const std::string safe_name = safe_key(key, "default");
    OvrMessage* message = new_message(kMessageCloudStorageSave);
    const std::string root = store_root();
    const std::string payload(data ? static_cast<const char*>(data) : "", data ? data_size : 0);
    const bool stored = !root.empty() && store_value(
        root, kCloudCategory, metadata_key(safe_bucket, safe_name),
        encode_blob(counter, extra_data ? extra_data : "", payload));
    if (stored) {
        finish_update(message, safe_bucket, safe_name, CloudStorageUpdateStatus::Ok);
    } else {
        message->has_error = true;
        message->error.code = 100;
        message->error.message = "Local offline store unavailable";
        finish_update(message, safe_bucket, safe_name, CloudStorageUpdateStatus::Unknown);
    }
    enqueue(message);
    return message->request_id;
}

uint64_t ovr_CloudStorage_Load(const char* bucket, const char* key) {
    const std::string safe_bucket = safe_key(bucket, "default");
    const std::string safe_name = safe_key(key, "default");
    OvrMessage* message = new_message(kMessageCloudStorageLoad);
    std::string blob;
    const std::string root = store_root();
    CloudStorageMetadata meta;
    CloudStorageData data;
    if (!root.empty() && load_value(root, kCloudCategory, metadata_key(safe_bucket, safe_name), blob) &&
        decode_blob(blob, meta, data)) {
        data.bucket = safe_bucket;
        data.key = safe_name;
        meta.bucket = safe_bucket;
        meta.key = safe_name;
        meta.version_handle = safe_bucket + "/" + safe_name;
        message->cloud_data = data;
        message->cloud_metadata = meta;
    } else {
        message->has_error = true;
        message->error.code = 100;
        message->error.message = "Key not found in local offline store";
    }
    enqueue(message);
    return message->request_id;
}

uint64_t ovr_CloudStorage_LoadMetadata(const char* bucket, const char* key) {
    const std::string safe_bucket = safe_key(bucket, "default");
    const std::string safe_name = safe_key(key, "default");
    OvrMessage* message = new_message(kMessageCloudStorageLoadMetadata);
    std::string blob;
    const std::string root = store_root();
    CloudStorageMetadata meta;
    CloudStorageData data;
    if (!root.empty() && load_value(root, kCloudCategory, metadata_key(safe_bucket, safe_name), blob) &&
        decode_blob(blob, meta, data)) {
        meta.bucket = safe_bucket;
        meta.key = safe_name;
        meta.version_handle = safe_bucket + "/" + safe_name;
        message->cloud_metadata = meta;
    } else {
        message->has_error = true;
        message->error.code = 100;
        message->error.message = "Metadata not found in local offline store";
    }
    enqueue(message);
    return message->request_id;
}

uint64_t ovr_CloudStorage_LoadBucketMetadata(const char* bucket) {
    const std::string safe_bucket = safe_key(bucket, "default");
    OvrMessage* message = new_message(kMessageCloudStorageLoadBucketMetadata);
    const std::string root = store_root();
    for (const std::string& stored : list_keys(root, kCloudCategory)) {
        const size_t sep = stored.find("__");
        if (sep == std::string::npos || stored.substr(0, sep) != safe_bucket) continue;
        std::string blob;
        CloudStorageMetadata meta;
        CloudStorageData data;
        if (load_value(root, kCloudCategory, stored, blob) && decode_blob(blob, meta, data)) {
            meta.bucket = safe_bucket;
            meta.key = stored.substr(sep + 2);
            meta.version_handle = safe_bucket + "/" + meta.key;
            message->cloud_metadata_array.entries.push_back(meta);
        }
    }
    enqueue(message);
    return message->request_id;
}

uint64_t ovr_CloudStorage_Delete(const char* bucket, const char* key) {
    const std::string safe_bucket = safe_key(bucket, "default");
    const std::string safe_name = safe_key(key, "default");
    OvrMessage* message = new_message(kMessageCloudStorageDelete);
    const std::string root = store_root();
    const bool deleted = !root.empty() &&
        delete_value(root, kCloudCategory, metadata_key(safe_bucket, safe_name));
    if (!deleted) {
        message->has_error = true;
        message->error.code = 100;
        message->error.message = "Key not found in local offline store";
    }
    finish_update(message, safe_bucket, safe_name,
                  deleted ? CloudStorageUpdateStatus::Ok : CloudStorageUpdateStatus::Unknown);
    enqueue(message);
    return message->request_id;
}

uint64_t ovr_Achievements_Unlock(const char* name) {
    OvrMessage* message = new_message(kMessageAchievementsUnlock);
    const std::string achievement = safe_key(name, "achievement");
    const std::string root = store_root();
    const bool stored = !root.empty() &&
        store_value(root, kAchievementCategory, achievement, "1");
    message->achievement_update.name = achievement;
    message->achievement_update.just_unlocked = stored;
    enqueue(message);
    return message->request_id;
}

void* ovr_PopMessage() {
    {
        std::lock_guard<std::mutex> lock(g_queue_mutex);
        if (!g_queue.empty()) {
            void* message = g_queue.front();
            g_queue.pop_front();
            return message;
        }
    }
    auto orig = original<void* (*)()>("ovr_PopMessage");
    return orig ? orig() : nullptr;
}

void ovr_FreeMessage(void* message) {
    if (message && is_owned_message(message)) {
        {
            std::lock_guard<std::mutex> lock(g_handle_mutex);
            for (auto it = g_payload_owner.begin(); it != g_payload_owner.end();) {
                if (it->second == message) {
                    g_owned_payloads.erase(it->first);
                    it = g_payload_owner.erase(it);
                } else {
                    ++it;
                }
            }
            g_owned_messages.erase(message);
        }
        delete static_cast<OvrMessage*>(message);
        return;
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
        return own_payload(owned, owned->cloud_data);
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetCloudStorageData");
    return orig ? orig(message) : nullptr;
}

void* ovr_Message_GetCloudStorageMetadata(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        return own_payload(owned, owned->cloud_metadata);
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetCloudStorageMetadata");
    return orig ? orig(message) : nullptr;
}

void* ovr_Message_GetCloudStorageMetadataArray(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        return own_payload(owned, owned->cloud_metadata_array);
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetCloudStorageMetadataArray");
    return orig ? orig(message) : nullptr;
}

void* ovr_Message_GetCloudStorageUpdateResponse(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        return own_payload(owned, owned->cloud_update);
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetCloudStorageUpdateResponse");
    return orig ? orig(message) : nullptr;
}

void* ovr_Message_GetCloudStorageConflictMetadata(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        return own_payload(owned, owned->conflict_metadata);
    }
    auto orig = original<void* (*)(void*)>("ovr_Message_GetCloudStorageConflictMetadata");
    return orig ? orig(message) : nullptr;
}

void* ovr_Message_GetAchievementUpdate(void* message) {
    if (message && is_owned_message(message)) {
        auto* owned = static_cast<OvrMessage*>(message);
        return own_payload(owned, owned->achievement_update);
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
        return index < array->entries.size() ? &array->entries[index] : nullptr;
    }
    auto orig = original<void* (*)(void*, size_t)>("ovr_CloudStorageMetadataArray_GetElement");
    return orig ? orig(handle, index) : nullptr;
}

size_t ovr_CloudStorageMetadataArray_GetSize(void* handle) {
    if (handle && is_owned_payload(handle)) return static_cast<CloudStorageMetadataArray*>(handle)->entries.size();
    auto orig = original<size_t (*)(void*)>("ovr_CloudStorageMetadataArray_GetSize");
    return orig ? orig(handle) : 0;
}

const char* ovr_CloudStorageMetadataArray_GetNextUrl(void*) {
    return nullptr;
}

bool ovr_CloudStorageMetadataArray_HasNextPage(void*) {
    return false;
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
    if (handle && is_owned_payload(handle)) return &static_cast<CloudStorageConflictMetadata*>(handle)->local;
    auto orig = original<void* (*)(void*)>("ovr_CloudStorageConflictMetadata_GetLocal");
    return orig ? orig(handle) : nullptr;
}

void* ovr_CloudStorageConflictMetadata_GetRemote(void* handle) {
    if (handle && is_owned_payload(handle)) return &static_cast<CloudStorageConflictMetadata*>(handle)->remote;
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
