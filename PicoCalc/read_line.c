/*
 * read_line.c - line input for the PicoCalc keyboard and LCD
 *
 * Reads characters one at a time from stdin (the PicoCalc keyboard),
 * stores them in a caller-supplied buffer, and redraws the buffer on the
 * LCD input row after every change so the user sees what they are typing.
 *
 * Depends on (provided elsewhere in the project):
 *   MAX_ROW          - the LCD row used for the input line
 *   lcd_erase_line() - clears part of an LCD row
 *   lcd_putstr()     - draws a '\0'-terminated string at a column and row
 */

#include <ctype.h>       // isprint()
#include <stddef.h>      // size_t, NULL
#include <stdio.h>       // getchar(), EOF
#include "drivers/lcd.h" // MAX_ROW, lcd_erase_line(), lcd_putstr()

const int INPUT_ROW = MAX_ROW - 1;
const int INPUT_COLUMN = 2;

/*
 * Read one line of input into buf.
 *
 *   buf  : destination buffer
 *   size : total size of buf in bytes, including room for the '\0'
 *
 * Returns buf on success, or NULL if size is 0 or input ended (EOF)
 * before any character was read. At most size - 1 characters are stored,
 * and buf is always '\0'-terminated when the function returns buf.
 */
char *read_line(char *buf, size_t size)
{
    const int start_column = 1;
    // A zero-sized buffer has no room even for the terminator. This check
    // also protects the "size - 1" below, which would wrap around to a huge
    // number for an unsigned size_t of 0.
    if (size == 0)
        return NULL;

    // i is both the number of characters stored so far and the index where
    // the next character goes.
    size_t i = 0;

    // Stop one short of size so there is always room for the final '\0'.
    // If the buffer fills up, the loop ends and the line is returned as-is.
    while (i < size - 1)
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
            buf[i] = '\0'; // terminate before drawing, lcd_putstr needs a string
            // putchar('\n');
            // Final redraw so the finished line is left on screen.
            lcd_erase_line(INPUT_ROW, start_column, 38);
            lcd_putstr(INPUT_COLUMN, INPUT_ROW, buf);
            // buf[i++] = '\n';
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
                i--;
                buf[i] = '\0'; // drop the last character
                lcd_erase_line(INPUT_ROW, start_column, 38);
                lcd_putstr(INPUT_COLUMN, INPUT_ROW, buf); // redraw what's left
            }
            // Never store the backspace itself; go read the next key.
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

        // Echo and store printable characters
        // putchar(c);
        buf[i++] = (char)c;
        buf[i] = '\0'; // terminate before drawing, lcd_putstr needs a string
        // Erase the whole input area, then draw the buffer from the left
        // edge. Redrawing everything each time is simple and also handles
        // the line shrinking after a backspace.
        lcd_erase_line(INPUT_ROW, start_column, 38);
        lcd_putstr(INPUT_COLUMN, INPUT_ROW, buf);
    }

    // Reached on Enter, EOF with partial input, or a full buffer. Terminate
    // again for the cases that did not terminate above (EOF and full buffer).
    buf[i] = '\0';
    return buf;
}