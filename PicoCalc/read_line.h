/*
    read_line.h - line input for the PicoCalc keyboard and LCD
 */

#ifndef READ_LINE_H
#define READ_LINE_H

#include "history.h"
#include <stddef.h> /* size_t */

#ifdef __cplusplus
extern "C"
{
#endif

    /*
     * Read one line of input into buf, echoing it on the LCD as it is typed.
     *
     *   buf  : destination buffer
     *   size : total size of buf in bytes, including room for the '\0'
     *
     * At most size - 1 characters are stored and buf is always '\0'-terminated.
     * Only printable characters (space through '~') are accepted; Backspace and
     * Delete remove the last character, and Enter (\r or \n) finishes the line.
     * The newline itself is not stored.
     *
     * Returns buf on success, or NULL if size is 0 or input ended (EOF) before
     * any character was read.
     *
     * Blocks until Enter is pressed or the buffer is full.
     */
    /*
         * Also: Up/Down browse hb, Left/Right move the cursor, and the function
         * keys run commands. F9 flips *verbose, so verbose must not be NULL.
         */
        // LCD row and first text column of the input line.
    extern const int INPUT_ROW;
    extern const int INPUT_COLUMN;
    char *read_line(char *buf, size_t size, const HistoryRingBuffer *hb,
                    bool *verbose);

#ifdef __cplusplus
}
#endif

#endif /* READ_LINE_H */