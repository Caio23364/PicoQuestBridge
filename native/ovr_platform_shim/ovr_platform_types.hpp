#pragma once

#include <cstdint>
#include <string>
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
constexpr uint32_t kMessageLeaderboardGetEntries = 0x5DB3474C;
constexpr uint32_t kMessageLeaderboardWriteEntry = 0x117FC8FE;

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

struct LeaderboardUpdateStatus {
    bool did_update = false;
};

struct OvrUser {
    OvrId id = 0;
    std::string oculus_id;
    std::string display_name;
    std::string presence;
    int32_t presence_status = 0;
    std::string image_url;
    std::string small_image_url;
    std::string invite_token;
};

struct LeaderboardEntry {
    int32_t rank = 0;
    int64_t score = 0;
    std::string extra_data;
    uint64_t timestamp = 0;
    OvrUser user;
};

struct LeaderboardEntryArray {
    std::vector<LeaderboardEntry> entries;
};

struct AssetDetails {
    OvrId asset_id = 0;
    std::string asset_type;
    std::string download_status;
    std::string filepath;
    std::string iap_status;
};

struct AssetDetailsArray {
    std::vector<AssetDetails> entries;
};

struct AssetFileDownloadResult {
    OvrId asset_id = 0;
    std::string filepath;
};

struct AssetFileDeleteResult {
    OvrId asset_id = 0;
    OvrId asset_file_id = 0;
    std::string filepath;
    bool success = false;
};

struct AssetFileDownloadCancelResult {
    OvrId asset_id = 0;
    OvrId asset_file_id = 0;
    std::string filepath;
    bool success = false;
};

struct OvrError {
    int32_t code = 0;
    int32_t http_code = 0;
    std::string message;
    std::string displayable_message;
};

struct OvrMessage {
    uint32_t type = 0;
    RequestId request_id = 0;
    OvrError error;
    bool has_error = false;
    std::string string_payload;
    CloudStorageUpdateResponse cloud_update;
    CloudStorageData cloud_data;
    CloudStorageMetadata cloud_metadata;
    CloudStorageMetadataArray cloud_metadata_array;
    CloudStorageConflictMetadata conflict_metadata;
    AchievementUpdate achievement_update;
    LeaderboardUpdateStatus leaderboard_update;
    LeaderboardEntryArray leaderboard_entries;
    AssetDetails asset_details;
    AssetDetailsArray asset_details_array;
    AssetFileDownloadResult asset_download;
    AssetFileDeleteResult asset_delete;
    AssetFileDownloadCancelResult asset_cancel;
    OvrUser user;
};

}
