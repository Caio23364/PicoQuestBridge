#pragma once

#include "openxr_defs.hpp"

#include <cstddef>
#include <cstdint>

namespace pqb {

// Returns a monotonically increasing synthetic XrAsyncRequestIdFB starting at 0x5051420000000001ULL.
uint64_t xr_next_async_request_id();

// Enqueues a synthetic OpenXR event into the thread-safe FIFO event queue.
// Copies min(size_bytes, sizeof(XrEventDataBuffer)) bytes; drops the oldest event when full (256 max).
void xr_event_queue_push(const void* event_data, size_t size_bytes);

// Pops the oldest event from the queue into out_event. Returns true if an event was popped, false if empty.
bool xr_event_queue_pop(XrEventDataBuffer* out_event);

// Clears all pending events from the queue.
void xr_event_queue_clear();

// Returns the current number of pending events in the queue.
size_t xr_event_queue_size();

}  // namespace pqb
