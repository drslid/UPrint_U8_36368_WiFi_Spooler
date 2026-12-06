#pragma once
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using String = std::string;
inline uint32_t mockTime;
inline uint32_t millis() { return mockTime; }
inline size_t teststrlcpy(char* dst, const char* src, size_t cap) {
    const size_t n = strlen(src);
    if (cap) {
        const size_t used = std::min(n, cap - 1);
        memcpy(dst, src, used);
        dst[used] = 0;
    }
    return n;
}
#define strlcpy teststrlcpy
using portMUX_TYPE = int;
constexpr int pdPASS = 1, portMAX_DELAY = -1, portMUX_INITIALIZER_UNLOCKED = 0;
inline void portENTER_CRITICAL(int*) {}
inline void portEXIT_CRITICAL(int*) {}
inline unsigned pdMS_TO_TICKS(unsigned t) { return t; }
inline std::function<void(unsigned)> delayHook;
inline void vTaskDelay(unsigned t) {
    mockTime += t;
    if (delayHook)
        delayHook(t);
}
inline void vTaskDelete(void*) {}

struct TestQueue {
    size_t capacity, itemSize;
    std::deque<std::vector<uint8_t>> items;
};
using QueueHandle_t = TestQueue*;
inline std::function<void()> idle;
inline void (*runWorker)(void*) = nullptr;
inline QueueHandle_t xQueueCreate(size_t n, size_t size) {
    static std::vector<std::unique_ptr<TestQueue>> queues;
    queues.emplace_back(new TestQueue{n, size, {}});
    return queues.back().get();
}
inline int xQueueSend(QueueHandle_t q, const void* src, int) {
    if (q->items.size() >= q->capacity)
        return 0;
    auto* bytes = static_cast<const uint8_t*>(src);
    q->items.emplace_back(bytes, bytes + q->itemSize);
    return pdPASS;
}
inline int xQueueReceive(QueueHandle_t q, void* dst, int timeout) {
    if (q->items.empty() && timeout == 100 && idle)
        idle();
    if (q->items.empty())
        return 0;
    memcpy(dst, q->items.front().data(), q->itemSize);
    q->items.pop_front();
    return pdPASS;
}
inline int xQueueOverwrite(QueueHandle_t q, const void* src) {
    q->items.clear();
    return xQueueSend(q, src, 0);
}
inline int xTaskCreate(void (*worker)(void*), const char*, int, void*, int, void*) {
    runWorker = worker;
    return pdPASS;
}
