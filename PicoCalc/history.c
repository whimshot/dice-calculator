/*
    history.c - fixed-size ring buffer of past rolls.

    Strings are stored inside the structure, so no heap memory is used.
    head is the next slot to write, tail is the oldest entry, and both wrap
    around at BUFFER_CAPACITY. count tells a full buffer from an empty one,
    since head == tail in both cases.
*/

#include <stdbool.h>
#include <stdio.h>
#include <stddef.h>

/* picocalc-text-starter */
#include "drivers/lcd.h"

/* PicoCalc UI */
#include "picocalc.h"
#include "history.h"

// Initialize or reset the buffer
void hrb_init(HistoryRingBuffer *hb)
{
    hb->head = 0;
    hb->tail = 0;
    hb->count = 0;
}

// True when nothing is stored.
bool hrb_is_empty(const HistoryRingBuffer *hb)
{
    return hb->count == 0;
}

// True when the next push will overwrite the oldest entry.
bool hrb_is_full(const HistoryRingBuffer *hb)
{
    return hb->count == BUFFER_CAPACITY;
}

// Push a string into the buffer (overwrites oldest if full)
void hrb_push(HistoryRingBuffer *hb, const char *str)
{
    // Safely copy and guarantee null-termination
    snprintf(hb->data[hb->head], MAX_STRING_LEN, "%s", str);

    if (hrb_is_full(hb))
    {
        // Advance tail because the oldest element was just overwritten
        hb->tail = (hb->tail + 1) % BUFFER_CAPACITY;
    }
    else
    {
        hb->count++;
    }

    hb->head = (hb->head + 1) % BUFFER_CAPACITY;
}

// Pop the oldest string into a caller-provided destination buffer
bool hrb_pop(HistoryRingBuffer *hb, char *dest, size_t dest_size)
{
    if (hrb_is_empty(hb))
    {
        return false;
    }

    snprintf(dest, dest_size, "%s", hb->data[hb->tail]);
    hb->tail = (hb->tail + 1) % BUFFER_CAPACITY;
    hb->count--;
    return true;
}

// idx 0 = newest, 1 = the one before, ...
bool hrb_get(const HistoryRingBuffer *hb, size_t idx, char *dest,
             size_t dest_size)
{
    if (idx >= hb->count)
        return false;
    // Count back from the newest entry (head - 1). Adding BUFFER_CAPACITY
    // first keeps the unsigned subtraction from going below zero.
    size_t pos = (hb->head + BUFFER_CAPACITY - 1 - idx) % BUFFER_CAPACITY;
    snprintf(dest, dest_size, "%s", hb->data[pos]);
    return true;
}

// Like hrb_get(), but returns a pointer into the buffer instead of copying.
// The pointer is only valid until that slot is overwritten.
const char *hrb_peek(const HistoryRingBuffer *hb, size_t idx)
{
    if (idx >= hb->count)
        return NULL;
    return hb->data[(hb->head + BUFFER_CAPACITY - 1 - idx) % BUFFER_CAPACITY];
}

/*
    Print the roll history into the scrolling area, oldest entry first, so
    that the newest entry ends up nearest the prompt.

    Each line is prefixed with its history index (0 is the newest roll).
    The loop starts at the oldest entry (hb.count - 1) and counts down to 0;
    hrb_get() returns false once the index is out of range, which ends the
    loop.
*/
void show_history(void)
{
    lcd_scroll_clear();
    lcd_set_foreground(white);
    char line[MAX_STRING_LEN];
    for (size_t i = hb.count - 1; hrb_get(&hb, i, line, sizeof(line)); i--)
    {
        char history_line[64];
        snprintf(history_line, sizeof(history_line), "%2zu %s", i, line);
        lcd_putstr(0, SCROLL_BOTTOM, history_line);
        lcd_scroll_up();
    }
    lcd_set_foreground(white);
}
