/*
    detail.h - the "roll detail" buffer: a text record of the dice behind a
               result.

    Purpose
    -------
    dice_eval() reduces each dice term to a single number. This module keeps a
    note of the values that went into that number, so they can be shown to the
    user. For example, rolling "2d6 + 1d8" might record:

        d6[4,5,]d8[7,]

    (The trailing commas come from the format strings in dice_expr.c.)

    How to use it
    -------------
        roll_detail_reset();                  // start a new record
        rmit("d%d[", 6);                 // append pieces as dice are counted
        rmit("%d,", 4);
        rmit("]");
        const char *text = get_roll_detail(); // "d6[4]"

    The storage is private to detail.c, so callers never allocate, assign or
    free anything.

    Limits
    ------
    - There is ONE buffer for the whole program. It is not thread-safe or safe
      to use from both cores, which matches dice_eval().
    - Text that does not fit is silently cut off. It never overflows.
*/
#pragma once /* include this header only once per source file */

#include <stddef.h> /* size_t */

/*
    Total size of the buffer in bytes. One byte is always used by the '\0'
    terminator, so at most DETAIL_SIZE - 1 (255) characters are kept. Raise it
    if long rolls are being cut off, at the cost of the same amount of RAM.
*/
#define DETAIL_SIZE 256

/*
    Discard everything recorded so far and leave an empty string.

    Call this once at the start of each expression, not before each term, so
    that all the terms of one expression end up in the same record.
*/
void roll_detail_reset(void);

/*
    Append formatted text to the record. Takes the same format string and
    arguments as printf().

    If only part of the text fits, that part is kept. Once the buffer is full,
    further calls add nothing until the next roll_detail_reset().

    The __attribute__ is a GCC/Clang feature that checks the arguments against
    the format string at compile time. In format(printf, 1, 2), parameter 1 is
    the format string and the arguments to check start at parameter 2.
*/
void rmit(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/*
    Return the START of the recorded text as a '\0'-terminated string. It is
    never NULL; with nothing recorded it is "".

    The pointer refers to the module's own buffer, so do not modify or free it.
    Its contents change on the next rmit() or roll_detail_reset(); copy the string
    if you need to keep it.
*/
const char *get_roll_detail(void);
