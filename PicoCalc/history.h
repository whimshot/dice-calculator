#ifndef HISTORY_H
#define HISTORY_H

#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <stdint.h>

#define BUFFER_CAPACITY 32
#define MAX_STRING_LEN  64

typedef struct {
    char data[BUFFER_CAPACITY][MAX_STRING_LEN];
    size_t head;   // Index where the next string will be written
    size_t tail;   // Index of the oldest string to be read
    size_t count;  // Current number of stored strings
} HistoryRingBuffer;
/*
    History Buffer

    Store a history of past rolls. This is a ring buffer, so once it is full
    the oldest entry is overwritten by the newest one. Index 0 is always the
    most recent entry.
*/
extern HistoryRingBuffer hb;

void hrb_init(HistoryRingBuffer *hb);
bool hrb_is_empty(const HistoryRingBuffer *hb);
bool hrb_is_full(const HistoryRingBuffer *hb);
void hrb_push(HistoryRingBuffer *hb, const char *str);
bool hrb_pop(HistoryRingBuffer *hb, char *dest, size_t dest_size);
bool hrb_get(const HistoryRingBuffer *hb, size_t idx, char *dest, size_t dest_size);
void show_history(void);

#endif