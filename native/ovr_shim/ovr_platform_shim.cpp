#include "logger.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <jni.h>
#include <mutex>
#include <queue>
#include <string>

namespace {

constexpr const char* TAG = "OVRShim";

using ovrID = uint64_t;
using ovrRequest = uint64_t;

enum ovrPlatformInitializeResult : int32_t {
    ovrPlatformInitialize_Success = 0,
    ovrPlatformInitialize_Uninitialized = -1,
};

enum ovrMessageType : int32_t {
    ovrMessage_Unknown = 0,
    ovrMessage_Entitlement_GetIsViewerEntitled = 0x186B58B1,
    ovrMessage_User_GetLoggedInUser = 0x436F345D,
    ovrMessage_PlatformInitializeAndroidAsynchronous = 0x1AD307B4,
    ovrMessage_IAP_GetViewerPurchases = 0x3A0F8419,
    ovrMessage_RichPresence_Set = 0x3C147509,
    ovrMessage_Notification_GetRoomInvites = 0x6F916B92,
    ovrMessage_Leaderboard_GetEntries = 0x5DB3474C,
};

struct OvrUser {
    ovrID id = 100000000000001ULL;
    std::string oculus_id = "PicoQuestUser";
    std::string display_name = "PicoQuestUser";
    std::string presence = "Online";
};

struct OvrMessage {
    ovrMessageType type = ovrMessage_Unknown;
    ovrRequest request_id = 0;
    bool is_error = false;
    std::string str_payload;
    OvrUser user_payload;
};

std::mutex g_queue_mutex;
std::queue<OvrMessage*> g_message_queue;
std::atomic<ovrRequest> g_next_request{1};
std::atomic<bool> g_initialized{false};
OvrUser g_local_user;

ovrRequest enqueue_message(ovrMessageType type, const std::string& str = "") {
    ovrRequest req = g_next_request.fetch_add(1);
    auto* msg = new OvrMessage();
    msg->type = type;
    msg->request_id = req;
    msg->is_error = false;
    msg->str_payload = str;
    msg->user_payload = g_local_user;

    std::lock_guard<std::mutex> lock(g_queue_mutex);
    g_message_queue.push(msg);
    return req;
}

} // namespace

extern "C" {

__attribute__((visibility("default")))
ovrPlatformInitializeResult ovr_PlatformInitializeAndroid(const char* appId, jobject activityObject, JNIEnv* jni) {
    (void)activityObject;
    (void)jni;
    PQB_HOOK(TAG, "ovr_PlatformInitializeAndroid(appId=%s) -> Success", appId ? appId : "null");
    g_initialized.store(true);
    return ovrPlatformInitialize_Success;
}

__attribute__((visibility("default")))
ovrRequest ovr_PlatformInitializeAndroidAsynchronous(const char* appId, jobject activityObject, JNIEnv* jni) {
    (void)activityObject;
    (void)jni;
    PQB_HOOK(TAG, "ovr_PlatformInitializeAndroidAsynchronous(appId=%s) -> Success", appId ? appId : "null");
    g_initialized.store(true);
    return enqueue_message(ovrMessage_PlatformInitializeAndroidAsynchronous);
}

__attribute__((visibility("default")))
ovrRequest ovr_Platform_InitializeStandaloneOculus(const void* params) {
    (void)params;
    PQB_HOOK(TAG, "ovr_Platform_InitializeStandaloneOculus -> Success");
    g_initialized.store(true);
    return enqueue_message(ovrMessage_PlatformInitializeAndroidAsynchronous);
}

__attribute__((visibility("default")))
bool ovr_IsPlatformInitialized() {
    return g_initialized.load();
}

__attribute__((visibility("default")))
ovrRequest ovr_Entitlement_GetIsViewerEntitled() {
    PQB_HOOK(TAG, "ovr_Entitlement_GetIsViewerEntitled() -> Entitled=true");
    return enqueue_message(ovrMessage_Entitlement_GetIsViewerEntitled);
}

__attribute__((visibility("default")))
OvrMessage* ovr_PopMessage() {
    std::lock_guard<std::mutex> lock(g_queue_mutex);
    if (g_message_queue.empty()) return nullptr;
    OvrMessage* msg = g_message_queue.front();
    g_message_queue.pop();
    return msg;
}

__attribute__((visibility("default")))
void ovr_FreeMessage(OvrMessage* message) {
    delete message;
}

__attribute__((visibility("default")))
ovrMessageType ovr_Message_GetType(const OvrMessage* message) {
    return message ? message->type : ovrMessage_Unknown;
}

__attribute__((visibility("default")))
ovrRequest ovr_Message_GetRequestID(const OvrMessage* message) {
    return message ? message->request_id : 0;
}

__attribute__((visibility("default")))
bool ovr_Message_IsError(const OvrMessage* message) {
    return message ? message->is_error : false;
}

__attribute__((visibility("default")))
void* ovr_Message_GetError(const OvrMessage* message) {
    (void)message;
    return nullptr;
}

__attribute__((visibility("default")))
const char* ovr_Message_GetString(const OvrMessage* message) {
    return message ? message->str_payload.c_str() : "";
}

__attribute__((visibility("default")))
const OvrUser* ovr_Message_GetUser(const OvrMessage* message) {
    return message ? &message->user_payload : &g_local_user;
}

__attribute__((visibility("default")))
bool ovr_Message_GetEntitlementIsViewerEntitled(const OvrMessage* message) {
    (void)message;
    return true;
}

__attribute__((visibility("default")))
ovrRequest ovr_User_GetLoggedInUser() {
    PQB_HOOK(TAG, "ovr_User_GetLoggedInUser()");
    return enqueue_message(ovrMessage_User_GetLoggedInUser);
}

__attribute__((visibility("default")))
ovrID ovr_GetLoggedInUserID() {
    return g_local_user.id;
}

__attribute__((visibility("default")))
const char* ovr_GetLoggedInUserLocale() {
    return "en_US";
}

__attribute__((visibility("default")))
ovrID ovr_User_GetID(const OvrUser* user) {
    return user ? user->id : g_local_user.id;
}

__attribute__((visibility("default")))
const char* ovr_User_GetOculusID(const OvrUser* user) {
    return user ? user->oculus_id.c_str() : g_local_user.oculus_id.c_str();
}

__attribute__((visibility("default")))
const char* ovr_User_GetDisplayName(const OvrUser* user) {
    return user ? user->display_name.c_str() : g_local_user.display_name.c_str();
}

__attribute__((visibility("default")))
const char* ovr_User_GetPresence(const OvrUser* user) {
    return user ? user->presence.c_str() : g_local_user.presence.c_str();
}

__attribute__((visibility("default")))
int32_t ovr_User_GetPresenceStatus(const OvrUser* user) {
    (void)user;
    return 1; // Online
}

__attribute__((visibility("default")))
ovrRequest ovr_IAP_GetViewerPurchases() {
    return enqueue_message(ovrMessage_IAP_GetViewerPurchases);
}

__attribute__((visibility("default")))
ovrRequest ovr_Notification_GetRoomInvites() {
    return enqueue_message(ovrMessage_Notification_GetRoomInvites);
}

__attribute__((visibility("default")))
ovrRequest ovr_RichPresence_Set(const void* richPresenceOptions) {
    (void)richPresenceOptions;
    return enqueue_message(ovrMessage_RichPresence_Set);
}

__attribute__((visibility("default")))
ovrRequest ovr_Leaderboard_GetEntries(const char* leaderboardName, int limit, int filter, int startAt) {
    (void)leaderboardName;
    (void)limit;
    (void)filter;
    (void)startAt;
    return enqueue_message(ovrMessage_Leaderboard_GetEntries);
}

__attribute__((visibility("default")))
void ovr_Voip_SetMicrophoneMuted(int state) {
    (void)state;
}

__attribute__((visibility("default")))
ovrRequest ovr_Net_Ping(ovrID userID) {
    (void)userID;
    return g_next_request.fetch_add(1);
}

} // extern "C"
