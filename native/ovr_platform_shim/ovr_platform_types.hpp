#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace pqb::ovr_platform {

using RequestId = uint64_t;
using OvrId = uint64_t;

constexpr uint32_t kMessageAchievementsUnlock = 0x593CCBDD;
constexpr uint32_t kMessageCloudStorageLoad = 0x40846B41;
constexpr uint32_t kMessageCloudStorageLoadBucketMetadata = 0x7327A50D;
constexpr uint32_t kMessageCloudStorageLoadHandle = 0x326ADA36;
constexpr uint32_t kMessageCloudStorageLoadMetadata = 0x03E6A292;
constexpr uint32_t kMessageCloudStorageSave = 0x4BBB5C2E;
constexpr uint32_t kMessageCloudStorageDelete = 0x28DA456D;

enum class CloudStorageUpdateStatus : int32_t {
    Unknown = 0,
    Ok = 1,
    BetterVersionStored = 2,
    ManualMergeRequired = 3,
};

struct CloudStorageUpdateResponse {
    std::string bucket;
    std::string key;
    CloudStorageUpdateStatus status = CloudStorageUpdateStatus::Unknown;
    std::string version_handle;
};

struct CloudStorageData {
    std::string bucket;
    std::string key;
    std::string data;
};

struct CloudStorageMetadata {
    std::string bucket;
    std::string key;
    int64_t counter = 0;
    uint32_t data_size = 0;
    std::string extra_data;
    uint64_t save_time = 0;
    std::string version_handle;
};

struct CloudStorageLoadPayload {
    CloudStorageData data;
    CloudStorageMetadata meta;
};

struct CloudStorageMetadataArray {
    std::vector<CloudStorageMetadata> entries;
};

struct CloudStorageConflictMetadata {
    CloudStorageMetadata local;
    CloudStorageMetadata remote;
};

struct AchievementUpdate {
    std::string name;
    bool just_unlocked = false;
};

struct OvrError {
    int32_t code = 0;
    int32_t http_code = 0;
    std::string message;
    std::string displayable_message;
};

using OvrMessagePayload = std::variant<
    std::monostate,
    CloudStorageUpdateResponse,
    CloudStorageLoadPayload,
    CloudStorageMetadata,
    CloudStorageMetadataArray,
    std::unique_ptr<CloudStorageConflictMetadata>,
    AchievementUpdate>;

struct OvrMessage {
    uint32_t type = 0;
    RequestId request_id = 0;
    OvrError error;
    bool has_error = false;
    std::string string_payload;
    OvrMessagePayload payload;
    // Tracked under g_handle_mutex for O(k) deregistration in ovr_FreeMessage.
    std::vector<const void*> owned_payloads;
};

}
