/*
    detail.c - implementation of the roll detail buffer. See detail.h for what
               it is for and how to call it.

    The buffer is a fixed array plus a count of the characters in it:

        index:   0   1   2   3   4   5   6   7  ...  255
        buffer:  d   6   [   4   ,  \0   ?   ?  ...   ?
                                     ^
                                     used = 5 (the next append starts here)

    Invariant, true between calls:

        used < DETAIL_SIZE   and   buffer[used] == '\0'
*/
#include <stdarg.h> /* va_list, va_start, va_end */
#include <stdio.h>  /* vsnprintf() */

#include "detail.h"

/*
    "static" at file scope hides these from other source files. Static storage
    also starts out as all zeros, so the buffer is already a valid empty string
    before the first roll_detail_reset().
*/
static char buffer[DETAIL_SIZE]; /* the recorded text                    */
static size_t used = 0;          /* characters stored, excluding the '\0' */

void roll_detail_reset(void)
{
    /*
        There is no need to clear the whole array. Ending the string at
        position 0 is enough, and later appends overwrite the old bytes.
    */
    used = 0;
    buffer[0] = '\0';
}

void rmit(const char *fmt, ...)
{
    /*
        Space remaining, including the byte for the terminator. The invariant
        makes this at least 1, so the subtraction cannot wrap around.
    */
    size_t left = sizeof(buffer) - used;

    /*
        rmit() takes a variable number of arguments, so it cannot pass them to
        snprintf() directly. va_start() collects everything after fmt into ap,
        and vsnprintf() is the version of snprintf() that accepts it.

        vsnprintf() writes at most "left" bytes, including the '\0'. With
        left == 1 (buffer full) it writes only the '\0'.
    */
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buffer + used, left, fmt, ap);
    va_end(ap); /* every va_start() needs a matching va_end() */

    /*
        A negative result means formatting failed. The buffer contents at the
        write position are then unreliable, so restore the terminator there
        and leave "used" unchanged.
    */
    if (n < 0)
    {
        buffer[used] = '\0';
        return;
    }

    /*
        n is the number of characters the full text NEEDS (without the '\0'),
        which can be more than were written. If it fit, advance by n. If it
        was cut off, only left - 1 characters were stored, so advance by that.
        Adding n blindly would push "used" past the end of the array.
    */
    used += (size_t)n < left ? (size_t)n : left - 1;
}

const char *get_roll_detail(void)
{
    /* "const" in the return type stops callers editing the text. */
    return buffer;
}
