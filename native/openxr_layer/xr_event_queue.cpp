#include "xr_event_queue.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <vector>

namespace pqb {

namespace {

constexpr size_t kMaxPendingEvents = 256;
constexpr size_t kInlineEventBytes = 128;

struct CompactEvent {
    uint16_t size = 0;
    std::array<uint8_t, kInlineEventBytes> inline_data{};
    std::vector<uint8_t> heap_data;
};

std::atomic<uint64_t> g_async_request_id{0x5051420000000001ULL};
std::atomic<size_t> g_pending_event_count{0};
std::mutex g_event_queue_mutex;
std::deque<CompactEvent> g_event_queue;

}  // namespace

uint64_t xr_next_async_request_id() {
    return g_async_request_id.fetch_add(1, std::memory_order_relaxed);
}

void xr_event_queue_push(const void* event_data, size_t size_bytes) {
    if (event_data == nullptr || size_bytes == 0) {
        return;
    }

    const size_t copy_bytes = std::min(size_bytes, sizeof(XrEventDataBuffer));
    CompactEvent ev{};
    ev.size = static_cast<uint16_t>(copy_bytes);
    if (copy_bytes <= kInlineEventBytes) {
        std::memcpy(ev.inline_data.data(), event_data, copy_bytes);
    } else {
        ev.heap_data.resize(copy_bytes);
        std::memcpy(ev.heap_data.data(), event_data, copy_bytes);
    }

    std::lock_guard<std::mutex> lock(g_event_queue_mutex);
    if (g_event_queue.size() >= kMaxPendingEvents) {
        g_event_queue.pop_front();
    }
    g_event_queue.push_back(std::move(ev));
    g_pending_event_count.store(g_event_queue.size(), std::memory_order_release);
}

bool xr_event_queue_pop(XrEventDataBuffer* out_event) {
    if (out_event == nullptr) {
        return false;
    }
    if (g_pending_event_count.load(std::memory_order_acquire) == 0) {
        return false;
    }

    std::lock_guard<std::mutex> lock(g_event_queue_mutex);
    if (g_event_queue.empty()) {
        g_pending_event_count.store(0, std::memory_order_release);
        return false;
    }

    const CompactEvent& front = g_event_queue.front();
    const uint8_t* src =
        front.heap_data.empty() ? front.inline_data.data() : front.heap_data.data();
    std::memcpy(out_event, src, front.size);
    g_event_queue.pop_front();
    g_pending_event_count.store(g_event_queue.size(), std::memory_order_release);
    return true;
}

void xr_event_queue_clear() {
    if (g_pending_event_count.load(std::memory_order_acquire) == 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_event_queue_mutex);
    g_event_queue.clear();
    g_pending_event_count.store(0, std::memory_order_release);
}

size_t xr_event_queue_size() {
    return g_pending_event_count.load(std::memory_order_acquire);
}

}  // namespace pqb
