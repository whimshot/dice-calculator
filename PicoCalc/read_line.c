/*
    read_line.c - line input for the PicoCalc keyboard and LCD

    Reads characters one at a time from stdin (the PicoCalc keyboard),
    stores them in a caller-supplied buffer, and redraws the buffer on the
    LCD input row after every change so the user sees what they are typing.

    The line is editable. The Left and Right arrow keys move a cursor along
    the text, new characters are inserted at the cursor, and Backspace
    deletes the character just before the cursor.

    The Up and Down arrow keys walk through a history of earlier lines kept
    in a HistoryRingBuffer. Up moves toward older entries, Down moves toward
    newer ones, and Down past the newest entry restores the line the user
    was typing before they started browsing.

    Function keys (handled inside read_line):
      F1 help, F2 dice terms, F3 functions, F4 history, F5 quit,
      F7 screenshot, F8 clear, F9 verbose

    Note: the saved "live" line is MAX_STRING_LEN bytes, so a longer line is
    truncated if it is restored after browsing history.

    Depends on (provided elsewhere in the project):
      MAX_ROW            - the LCD row used for the input line
      lcd_erase_line()   - clears part of an LCD row
      lcd_putstr()       - draws a '\0'-terminated string at a column and row
      lcd_move_cursor()  - moves the visible LCD cursor to a column and row
      history.h          - HistoryRingBuffer, MAX_STRING_LEN, hrb_get()
*/

#include <ctype.h>   // isprint()
#include <stdbool.h> // bool, true
#include <stddef.h>  // size_t, NULL
#include <stdio.h>   // getchar(), EOF
#include <string.h>  // strlen(), memcpy(), memmove()

/* picocalc-text-starter */
#include "drivers/lcd.h" // MAX_ROW, lcd_erase_line(), lcd_putstr(), lcd_move_cursor()
#if PICO_RP2350 // functions that only work on RP2350 based boards
/* picocalc-shell */
#include "external/picocalc-shell/include/picocalc_shell.h"
#endif
/* picocalc-extras */
#include "screenshot/lcdshot.h" //lcd_screenshot()

/* PicoCalc UI */
#include "help.h"
#include "history.h"  // HistoryRingBuffer, MAX_STRING_LEN, hrb_get()
#include "picocalc.h" // INPUT_START_COLUMN
#include "read_line.h"

// The LCD row the input line is drawn on (the bottom row of the screen).
const int INPUT_ROW = MAX_ROW - 2;
/*
    The column where the text starts. Columns 0 and 1 are left free so a
    prompt or marker can be drawn to the left of the user's text.
*/
const int INPUT_COLUMN = 2;

/*
    Erase the input row, draw s on it, and park the cursor at index pos.

      s   : the '\0'-terminated line to show
      pos : the cursor's index within s (0 = before the first character,
            strlen(s) = after the last one). It is an index into the TEXT,
            not a screen column. The screen column is INPUT_COLUMN + pos.

    Redrawing the whole line every time is simple and handles every case
    (typing, backspace, inserting in the middle, and history recall replacing
    the line with a shorter or longer one) without having to track which
    characters changed.

    Drawing text may leave the LCD cursor wherever the last character ended
    up, so we always move it to the requested spot afterwards. This function
    does NOT decide where the cursor should be; the caller does, by passing
    pos. (An earlier version forced the cursor to the end of the text here,
    which made it impossible to stay in the middle of a line.)
*/
static void redraw_input(const char *s, size_t pos)
{
    // Start erasing at column 1 and clear 38 columns. This must cover the
    // longest line that can be shown, or old characters will be left behind
    // when a long line is replaced by a short one.
    lcd_erase_line(INPUT_ROW, 1, 38);
    lcd_putstr(INPUT_COLUMN, INPUT_ROW, s);
    lcd_move_cursor(INPUT_COLUMN + (int)pos, INPUT_ROW);
}

/*
    Copy src into buf, keeping at most size - 1 characters, and terminate it.

    Returns the number of characters stored, which is the new line length.
    The caller uses this to update its "len" and "pos" so typing and
    backspace continue from the end of the recalled text.

    Why not strncpy? strncpy does not guarantee a '\0' when it truncates, and
    it pads the rest of the buffer with zeros. Clamping the length and using
    memcpy plus an explicit terminator is predictable and cheap.

    Requires size > 0. read_line() checks that before it gets here.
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
    Read one line of input into buf.

      buf  : destination buffer. Any previous contents are ignored and
             overwritten; editing always starts from an empty line.
      size : total size of buf in bytes, including room for the '\0'
      hb   : history to browse with Up/Down. May be NULL to disable history.
             It is const because this function only reads history. Adding the
             finished line is the caller's job (see hrb_push).

    Returns buf on success, or NULL if size is 0 or input ended (EOF)
    before any character was read. At most size - 1 characters are stored,
    and buf is always '\0'-terminated when the function returns buf.

    The function returns only when the user presses Enter or input hits EOF.
    If the buffer fills up, further printable characters are ignored.

    Invariant that holds at the top of every loop iteration:

        0 <= pos <= len <= size - 1,   and   buf[len] == '\0'

    Every branch below has to preserve this. It is what makes the memmove
    calls safe and what keeps the cursor from leaving the text.
*/
char *read_line(char *buf, size_t size, const HistoryRingBuffer *hb,
                bool *verbose)
{
    // A zero-sized buffer has no room even for the terminator. This check
    // also protects the "size - 1" used below, which would wrap around to a
    // huge number for an unsigned size_t of 0.
    if (size == 0)
        return NULL;

    // len is the number of characters in the line. It is also the index of
    // the '\0' terminator, i.e. the spot just past the last character.
    size_t len = 0;

    // pos is the cursor's index in the line, from 0 up to and including len.
    //   pos == 0   : cursor is before the first character
    //   pos == len : cursor is at the end (where we append new text)
    // New characters are inserted at pos, and Backspace deletes the
    // character at pos - 1. The screen column is INPUT_COLUMN + pos.
    //
    // These two are local on purpose. They used to be a global column that
    // outlived the call, which meant a stale value from the previous line
    // could leak into the next one.
    size_t pos = 0;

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

    // Start from a known state. Without this, buf could contain leftover
    // bytes from an earlier use and the invariant buf[len] == '\0' would
    // not hold on the first iteration.
    buf[0] = '\0';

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
            if (len == 0)
                return NULL;
            // Otherwise return what we have so far.
            break;
        }

        /*
            ---- Enter (\r or \n) --------------------------------------------
            Terminals and keyboards differ on which one Enter sends, so accept
            both. The newline itself is not stored in the buffer.
        */
        if (c == '\r' || c == '\n')
        {
            // Terminate before drawing, lcd_putstr needs a string. This is
            // already true by the invariant, but being explicit is cheap.
            buf[len] = '\0';
            // Final redraw so the finished line is left on screen. We pass
            // len, not pos, so the cursor ends up after the last character
            // even if Enter was pressed with the cursor in the middle.
            // Whatever the caller prints next then starts in a sensible place.
            redraw_input(buf, len);
            break;
        }

        // ---- Backspace (0x08) or Delete (0x7F) ---------------------------
        // Different keyboards and terminals send one or the other for the
        // key that deletes the previous character, so handle both.
        //
        // Note this deletes the character BEFORE the cursor (index pos - 1),
        // not the last character in the line. With the cursor at the end
        // those are the same thing, which is why the old end-only version
        // worked until the cursor could move.
        if (c == '\b' || c == 0x7F)
        {
            // Only delete if there is something before the cursor. This also
            // keeps pos from wrapping below zero (it is unsigned), and it
            // means Backspace at the very start of the line does nothing
            // even when the line has text after the cursor.
            if (pos > 0)
            {
                // Editing a recalled entry turns it into the live line, so
                // leave browse mode. Otherwise the next Down press would
                // jump relative to the old history position and throw the
                // edit away.
                hist_pos = -1;

                /*
                    Close the gap: slide everything from the cursor onward
                    one place to the left, on top of the character being
                    deleted.

                      before: H e l l o \0      pos = 3 (cursor between l and l)
                      copy:   source = buf + 3  ("lo\0")
                              dest   = buf + 2
                      after:  H e l o \0 \0     len and pos each drop by 1

                    The byte count is len - pos + 1. The "+ 1" carries the
                    '\0' terminator along with the text, so we do not have to
                    re-terminate by hand.

                    memmove, not memcpy: the source and destination overlap,
                    and memcpy is undefined behavior for overlapping ranges.
                    memmove is defined to copy as if through a temporary.
                */
                memmove(buf + pos - 1, buf + pos, len - pos + 1);

                pos--;
                len--;
                redraw_input(buf, pos);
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
                        buf[len] = '\0';
                        load_line(live, sizeof(live), buf);
                    }

                    hist_pos++;

                    // Fetch the entry into scratch space, then copy it into
                    // buf. Copying into buf matters: Enter returns buf, and
                    // backspace edits buf, so buf has to hold the recalled
                    // text. Update len so it matches the new length.
                    hrb_get(hb, hist_pos, line, sizeof(line));
                    len = load_line(buf, size, line);

                    // Put the cursor at the end of the recalled line. That
                    // is where the user will most likely want to keep typing,
                    // and it restores the invariant pos <= len (the new line
                    // may be shorter than the old cursor position).
                    pos = len;
                    redraw_input(buf, pos);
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
                    len = load_line(buf, size, line);
                    pos = len; // cursor to the end, as for Up
                    redraw_input(buf, pos);
                }
                else if (hist_pos == 0)
                {
                    // We were on the newest entry, so going further down
                    // means leaving the history. Bring back the line the
                    // user was typing before they pressed Up.
                    hist_pos = -1;
                    len = load_line(buf, size, live);
                    pos = len; // cursor to the end of the restored line
                    redraw_input(buf, pos);
                }
                // If hist_pos is already -1 we are on the live line and
                // there is nothing newer to show, so Down does nothing.
            }

            // The arrow key has been handled. Without this continue, the
            // code would fall through to the isprint() check below.
            continue;
        }

        // ---- Cursor movement: 0xB4 = Left, 0xB7 = Right -------------------
        //
        // We deliberately do NOT touch hist_pos here. Looking at a recalled
        // entry and moving around in it is not an edit, so the user can
        // still press Up or Down afterwards and carry on browsing.
        if (c == 0xB4)
        {
            // Left: step back one character, unless already at the start.
            // Stopping at 0 also keeps pos (unsigned) from wrapping around.
            if (pos > 0)
            {
                pos--;
                lcd_move_cursor(INPUT_COLUMN + (int)pos, INPUT_ROW);
                redraw_input(buf, pos);
            }
            continue;
        }
        if (c == 0xB7)
        {
            // Right: step forward one character, unless already at the end.
            // pos == len is the furthest the cursor may go: that is the spot
            // just after the last character, where new text is appended.
            // Going past it would put the cursor over the '\0' and beyond.
            if (pos < len)
            {
                pos++;
                lcd_move_cursor(INPUT_COLUMN + (int)pos, INPUT_ROW);
                redraw_input(buf, pos);
            }
            continue;
        }
        // ---- Function keys ------------------------------------------------
        // F1-F4 show a screen and then restore the input line and cursor.
        // Their codes are not printable, so the isprint() test below drops them.
        // F1: help
        if (c == 0x81)
        {
            help_screen();
            lcd_move_cursor(INPUT_COLUMN + (int)pos, INPUT_ROW);
            redraw_input(buf, pos);
        }
        // F2: dice terms
        if (c == 0x82)
        {
            dice_screen();
            lcd_scroll_up();
            lcd_move_cursor(INPUT_COLUMN + (int)pos, INPUT_ROW);
            redraw_input(buf, pos);
        }
        // F3: math functions
        if (c == 0x83)
        {
            func_screen();
            lcd_scroll_up();
            lcd_move_cursor(INPUT_COLUMN + (int)pos, INPUT_ROW);
            redraw_input(buf, pos);
        }
        // F4: roll history
        if (c == 0x84)
        {
            show_history();
            lcd_scroll_up();
            lcd_move_cursor(INPUT_COLUMN + (int)pos, INPUT_ROW);
            redraw_input(buf, pos);
        }
        /*
            Exit to the shell based on what kind of chip is
            being used.
        */
        if (c == 0x85)
        {
#if PICO_RP2350 // Exit to shell on RP2350 based boards
            picocalc_shell_exit();
#elif PICO_RP2040 // Exit to shell on RP2040 based boards
            exit_to_picocalc_menu();
#endif
        } // End of call to exit
        /*
            --- Take Screenshot ---
            Take screenshot.  The screenshot get saved in
            SD:/screenshots/<PICO_PROGRAM_NAME>-<nnn>.bmp
        */
        // F7: screenshot
        if (c == 0x87)
        {
            char saved[80];
            lcd_screenshot(PICO_PROGRAM_NAME, saved, sizeof(saved));
            continue;
        }
        // F8: clear
        if (c == 0x88)
        {
            // Wipe the scrolling area.
            lcd_scroll_clear();
            continue;
        }
        // F9: verbose
        if (c == 0x89)
        {
            /*
                Toggle verbose mode and refresh the header label. The
                typed text is passed along so "verb" can trigger the
                easter egg.
            */
            *verbose = !*verbose;
            char blank[64] = "";
            status_bar(blank, *verbose);
            redraw_input(buf, pos); // put the cursor back where it was
            continue;
        }

        /*
            ---- Everything else ---------------------------------------------
            Ignore anything that isn't a printable character (space through
            '~'): Tab, Escape, other control codes and non-ASCII bytes are
            silently dropped instead of being stored in the buffer.
            (isprint() is safe here because c is a valid unsigned-char value
            by this point; EOF was handled above.)
        */
        if (!isprint(c))
            continue;

        /*
            Buffer full: leave room for the '\0' and ignore extra characters.
            The user can still backspace or press Enter. This compares the
            line LENGTH, not the cursor, because inserting in the middle
            makes the line one character longer just like appending does.
        */
        if (len >= size - 1)
            continue;

        // Typing on a recalled entry turns it into the live line, so leave
        // browse mode (same reason as in the backspace branch above).
        hist_pos = -1;

        /*
            Make room: slide everything from the cursor onward one place to
            the right, so the character at pos has a free slot to go into.

              before: H e l o \0        pos = 3, user types 'l'
              copy:   source = buf + 3  ("o\0")
                      dest   = buf + 4
              after:  H e l _ o \0      slot 3 is free (its old 'o' moved on)
              store:  H e l l o \0

            As in backspace, len - pos + 1 includes the '\0' terminator, and
            memmove is required because the ranges overlap. When the cursor is
            at the end (pos == len) this copies just the terminator, which is
            the same as the old plain append.

            The room is guaranteed: the full-buffer check above ensured
            len + 1 <= size - 1, so the moved terminator lands inside buf.
        */
        memmove(buf + pos + 1, buf + pos, len - pos + 1);

        // Store the new character in the freed slot and advance. The cursor
        // moves right with it, so the user keeps typing "after" what they
        // just typed.
        buf[pos] = (char)c;
        pos++;
        len++;

        // The line is already terminated (the memmove moved the old
        // terminator), so it can be drawn straight away.
        redraw_input(buf, pos);
    }

    // Reached on Enter or on EOF with partial input. Terminate again for
    // the EOF case, which did not terminate above. (By the invariant this is
    // already true, but it keeps the "always terminated" promise obvious.)
    buf[len] = '\0';
    return buf;
}