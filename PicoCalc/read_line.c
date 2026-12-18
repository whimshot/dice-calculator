/*
 * read_line.c - line input for the PicoCalc keyboard and LCD
 *
 * Reads characters one at a time from stdin (the PicoCalc keyboard),
 * stores them in a caller-supplied buffer, and redraws the buffer on the
 * LCD input row after every change so the user sees what they are typing.
 *
 * The Up and Down arrow keys walk through a history of earlier lines kept
 * in a HistoryRingBuffer. Up moves toward older entries, Down moves toward
 * newer ones, and Down past the newest entry restores the line the user
 * was typing before they started browsing.
 *
 * Depends on (provided elsewhere in the project):
 *   MAX_ROW          - the LCD row used for the input line
 *   lcd_erase_line() - clears part of an LCD row
 *   lcd_putstr()     - draws a '\0'-terminated string at a column and row
 *   history.h        - HistoryRingBuffer, MAX_STRING_LEN, hrb_get()
 */

#include "drivers/lcd.h" // MAX_ROW, lcd_erase_line(), lcd_putstr()
#include "history.h"     // HistoryRingBuffer, MAX_STRING_LEN, hrb_get()
#include <ctype.h>       // isprint()
#include <stdbool.h>     // bool, true
#include <stddef.h>      // size_t, NULL
#include <stdio.h>       // getchar(), EOF
#include <string.h>      // strlen(), memcpy()

// The LCD row the input line is drawn on (the bottom row of the screen).
const int INPUT_ROW = MAX_ROW - 1;
// The column where the text starts. Columns 0 and 1 are left free so a
// prompt or marker can be drawn to the left of the user's text.
const int INPUT_COLUMN = 2;

/*
 * Erase the input row and draw s on it.
 *
 * Redrawing the whole line every time is simple and handles every case
 * (typing, backspace, and history recall replacing the line with a shorter
 * or longer one) without having to track which characters changed.
 */
static void redraw_input(const char *s)
{
    // Start erasing at column 1 and clear 38 columns. This must cover the
    // longest line that can be shown, or old characters will be left behind
    // when a long line is replaced by a short one.
    lcd_erase_line(INPUT_ROW, 1, 38);
    lcd_putstr(INPUT_COLUMN, INPUT_ROW, s);
    lcd_move_cursor(INPUT_COLUMN + strlen(s), INPUT_ROW);
}

/*
 * Copy src into buf, keeping at most size - 1 characters, and terminate it.
 *
 * Returns the number of characters stored, which is the new line length.
 * The caller uses this to update its "i" index so typing and backspace
 * continue from the end of the recalled text.
 *
 * Why not strncpy? strncpy does not guarantee a '\0' when it truncates, and
 * it pads the rest of the buffer with zeros. Clamping the length and using
 * memcpy plus an explicit terminator is predictable and cheap.
 *
 * Requires size > 0. read_line() checks that before it gets here.
 */
static size_t load_line(char *buf, size_t size, const char *src)
{
    size_t n = strlen(src);

    // Clamp so the copy plus the terminator fits in the destination.
    if (n > size - 1)
        n = size - 1;

    memcpy(buf, src, n);
    buf[n] = '\0';
    return n;
}

/*
 * Read one line of input into buf.
 *
 *   buf  : destination buffer
 *   size : total size of buf in bytes, including room for the '\0'
 *   hb   : history to browse with Up/Down. May be NULL to disable history.
 *          It is const because this function only reads history. Adding the
 *          finished line is the caller's job (see hrb_push).
 *
 * Returns buf on success, or NULL if size is 0 or input ended (EOF)
 * before any character was read. At most size - 1 characters are stored,
 * and buf is always '\0'-terminated when the function returns buf.
 *
 * The function returns only when the user presses Enter or input hits EOF.
 * If the buffer fills up, further printable characters are ignored.
 */
char *read_line(char *buf, size_t size, const HistoryRingBuffer *hb)
{
    // A zero-sized buffer has no room even for the terminator. This check
    // also protects the "size - 1" used below, which would wrap around to a
    // huge number for an unsigned size_t of 0.
    if (size == 0)
        return NULL;

    // i is both the number of characters stored so far and the index where
    // the next character goes.
    size_t i = 0;

    // Where we are in the history:
    //   -1 : not browsing; the buffer holds the line the user is typing
    //    0 : showing the newest history entry
    //    1 : showing the entry before that, and so on
    // This must be declared out here, outside the loop. If it were declared
    // inside the loop it would reset to -1 on every keypress and the arrow
    // keys could never move more than one step.
    int hist_pos = -1;

    // The line the user had typed before they first pressed Up. We save it
    // so Down past the newest entry can bring it back.
    char live[MAX_STRING_LEN];
    live[0] = '\0';

    // Scratch space for the history entry we just fetched.
    char line[MAX_STRING_LEN];

    // Loop until Enter or EOF. We do not stop when the buffer is full,
    // because a recalled history entry can fill it completely and the user
    // still needs a chance to press Enter.
    while (true)
    {
        // getchar() returns an int so it can represent EOF (-1) as well as
        // every possible byte value (0..255). Keep it as an int until we
        // have checked for EOF.
        int c = getchar();

        // ---- End of input ------------------------------------------------
        if (c == EOF)
        {
            // Nothing typed at all: report failure to the caller.
            if (i == 0)
                return NULL;
            // Otherwise return what we have so far.
            break;
        }

        // ---- Enter (\r or \n) --------------------------------------------
        // Terminals and keyboards differ on which one Enter sends, so accept
        // both. The newline itself is not stored in the buffer.
        if (c == '\r' || c == '\n')
        {
            // Terminate before drawing, lcd_putstr needs a string.
            buf[i] = '\0';
            // Final redraw so the finished line is left on screen.
            redraw_input(buf);
            break;
        }

        // ---- Backspace (0x08) or Delete (0x7F) ---------------------------
        // Different keyboards and terminals send one or the other for the
        // key that deletes the previous character, so handle both.
        if (c == '\b' || c == 0x7F)
        {
            // Only delete if there is something to delete; this also keeps
            // i from wrapping below zero (it is unsigned).
            if (i > 0)
            {
                // Editing a recalled entry turns it into the live line, so
                // leave browse mode. Otherwise the next Down press would
                // jump relative to the old history position and throw the
                // edit away.
                hist_pos = -1;

                i--;
                buf[i] = '\0'; // drop the last character
                redraw_input(buf);
            }
            // Never store the backspace itself; go read the next key.
            continue;
        }

        // ---- History: 0xB5 = Up (older), 0xB6 = Down (newer) -------------
        // These are the key codes the PicoCalc keyboard sends for the arrow
        // keys. They are not printable, so they must be handled before the
        // isprint() filter below throws them away.
        if (c == 0xB5 || c == 0xB6)
        {
            // No history supplied: ignore the arrow keys.
            if (!hb)
                continue;

            if (c == 0xB5)
            {
                // Up arrow: go to an older entry, if there is one. When we
                // are already at the oldest entry, do nothing.
                if (hist_pos + 1 < (int)hb->count)
                {
                    // First Up press from the live line: save what the user
                    // has typed so far so Down can restore it later. We only
                    // do this when starting to browse. Saving on every press
                    // would overwrite it with a history entry.
                    if (hist_pos == -1)
                    {
                        buf[i] = '\0';
                        load_line(live, sizeof(live), buf);
                    }

                    hist_pos++;

                    // Fetch the entry into scratch space, then copy it into
                    // buf. Copying into buf matters: Enter returns buf, and
                    // backspace edits buf, so buf has to hold the recalled
                    // text. Update i so it matches the new length.
                    hrb_get(hb, hist_pos, line, sizeof(line));
                    i = load_line(buf, size, line);
                    redraw_input(buf);
                }
            }
            else
            {
                // Down arrow: go to a newer entry, or back to the live line.
                if (hist_pos > 0)
                {
                    // Still inside the history: step toward the newest.
                    hist_pos--;
                    hrb_get(hb, hist_pos, line, sizeof(line));
                    i = load_line(buf, size, line);
                    redraw_input(buf);
                }
                else if (hist_pos == 0)
                {
                    // We were on the newest entry, so going further down
                    // means leaving the history. Bring back the line the
                    // user was typing before they pressed Up.
                    hist_pos = -1;
                    i = load_line(buf, size, live);
                    redraw_input(buf);
                }
                // If hist_pos is already -1 we are on the live line and
                // there is nothing newer to show, so Down does nothing.
            }

            // The arrow key has been handled. Without this continue, the
            // code would fall through to the isprint() check below.
            continue;
        }

        // ---- Everything else ---------------------------------------------
        // Ignore anything that isn't a printable character (space through
        // '~'): Tab, Escape, other control codes and non-ASCII bytes are
        // silently dropped instead of being stored in the buffer.
        // (isprint() is safe here because c is a valid unsigned-char value
        // by this point; EOF was handled above.)
        if (!isprint(c))
            continue;

        // Buffer full: leave room for the '\0' and ignore extra characters.
        // The user can still backspace or press Enter.
        if (i >= size - 1)
            continue;

        // Typing on a recalled entry turns it into the live line, so leave
        // browse mode (same reason as in the backspace branch above).
        hist_pos = -1;

        // Store the character, then terminate before drawing because
        // lcd_putstr needs a string.
        buf[i++] = (char)c;
        buf[i] = '\0';
        redraw_input(buf);
    }

    // Reached on Enter or on EOF with partial input. Terminate again for
    // the EOF case, which did not terminate above.
    buf[i] = '\0';
    return buf;
}