#include "xr_event_queue.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>

namespace pqb {

namespace {

constexpr size_t kMaxPendingEvents = 256;

std::atomic<uint64_t> g_async_request_id{0x5051420000000001ULL};
std::mutex g_event_queue_mutex;
std::deque<XrEventDataBuffer> g_event_queue;

}  // namespace

uint64_t xr_next_async_request_id() {
    return g_async_request_id.fetch_add(1, std::memory_order_relaxed);
}

void xr_event_queue_push(const void* event_data, size_t size_bytes) {
    if (event_data == nullptr || size_bytes == 0) {
        return;
    }

    XrEventDataBuffer buffer{};
    const size_t copy_bytes = std::min(size_bytes, sizeof(XrEventDataBuffer));
    std::memcpy(&buffer, event_data, copy_bytes);

    std::lock_guard<std::mutex> lock(g_event_queue_mutex);
    if (g_event_queue.size() >= kMaxPendingEvents) {
        g_event_queue.pop_front();
    }
    g_event_queue.push_back(buffer);
}

bool xr_event_queue_pop(XrEventDataBuffer* out_event) {
    if (out_event == nullptr) {
        return false;
    }

    std::lock_guard<std::mutex> lock(g_event_queue_mutex);
    if (g_event_queue.empty()) {
        return false;
    }

    *out_event = g_event_queue.front();
    g_event_queue.pop_front();
    return true;
}

void xr_event_queue_clear() {
    std::lock_guard<std::mutex> lock(g_event_queue_mutex);
    g_event_queue.clear();
}

size_t xr_event_queue_size() {
    std::lock_guard<std::mutex> lock(g_event_queue_mutex);
    return g_event_queue.size();
}

}  // namespace pqb
