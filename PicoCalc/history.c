#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include "history.h"

// Initialize or reset the buffer
void hrb_init(HistoryRingBuffer *hb) {
    hb->head = 0;
    hb->tail = 0;
    hb->count = 0;
}

bool hrb_is_empty(const HistoryRingBuffer *hb) {
    return hb->count == 0;
}

bool hrb_is_full(const HistoryRingBuffer *hb) {
    return hb->count == BUFFER_CAPACITY;
}

// Push a string into the buffer (overwrites oldest if full)
void hrb_push(HistoryRingBuffer *hb, const char *str) {
    // Safely copy and guarantee null-termination
    snprintf(hb->data[hb->head], MAX_STRING_LEN, "%s", str);

    if (hrb_is_full(hb)) {
        // Advance tail because the oldest element was just overwritten
        hb->tail = (hb->tail + 1) % BUFFER_CAPACITY;
    } else {
        hb->count++;
    }

    hb->head = (hb->head + 1) % BUFFER_CAPACITY;
}

// Pop the oldest string into a caller-provided destination buffer
bool hrb_pop(HistoryRingBuffer *hb, char *dest, size_t dest_size) {
    if (hrb_is_empty(hb)) {
        return false;
    }

    snprintf(dest, dest_size, "%s", hb->data[hb->tail]);
    hb->tail = (hb->tail + 1) % BUFFER_CAPACITY;
    hb->count--;
    return true;
}

// idx 0 = newest, 1 = the one before, ...
bool hrb_get(const HistoryRingBuffer *hb, size_t idx, char *dest, size_t dest_size) {
    if (idx >= hb->count) return false;
    size_t pos = (hb->head + BUFFER_CAPACITY - 1 - idx) % BUFFER_CAPACITY;
    snprintf(dest, dest_size, "%s", hb->data[pos]);
    return true;
}

const char *hrb_peek(const HistoryRingBuffer *hb, size_t idx) {
    if (idx >= hb->count) return NULL;
    return hb->data[(hb->head + BUFFER_CAPACITY - 1 - idx) % BUFFER_CAPACITY];
}
