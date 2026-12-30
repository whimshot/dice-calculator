/*
    detail.c - implementation of the roll detail buffer (see detail.h).

    base_detail / base_detail_left are declared in detail.h but not defined
    here; the code that would use them (bmit) is commented out.
*/
#include <ctype.h>  // isspace(), isdigit()
#include <stdarg.h> // va_list, for our printf-style drawing helper
#include <stdio.h> // vsnpintf
#include <stdlib.h>

#include "detail.h"
#include "detail_table.h" // hash table for roll details

/* Bytes still free. 128 is the intended size of the caller's buffer. */
size_t roll_detail_left = 128;
/* Next byte to write. Starts as NULL until someone assigns a buffer. */
char *roll_detail; 

/* Tells the compiler this works like printf so it can check format strings. */
void rmit(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
// The disabled function below is a twin of rmit() for a second buffer.
// static void bmit(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/*
 * printf-style append to the roll detail buffer. Silently truncates when the
 * buffer is full, so a long expression can never overflow it.
 */
void rmit(const char *fmt, ...)
{
    // No room left (we always keep 1 byte for the '\0'), nothing to do.
    if (roll_detail_left <= 1)
        return;

    va_list ap;
    va_start(ap, fmt);
    // vsnprintf returns how many characters it WANTED to write, which can
    // be more than what actually fit.
    int n = vsnprintf(roll_detail, roll_detail_left, fmt, ap);
    va_end(ap);

    if (n < 0) // encoding error, ignore
        return;
    if ((size_t)n >=
        roll_detail_left) // output was cut short, clamp to what fit
        n = (int)roll_detail_left - 1;

    // Advance the write cursor so the next rmit() appends after this one.
    roll_detail += n;
    roll_detail_left -= n;
}

/*
 * printf-style append to the m digit base n detail buffer. Silently truncates
 * when the buffer is full, so a long expression can never overflow it.
 */
// static void bmit(const char *fmt, ...)
// {
//     // No room left (we always keep 1 byte for the '\0'), nothing to do.
//     if (base_detail_left <= 1)
//         return;

//     va_list ap;
//     va_start(ap, fmt);
//     // vsnprintf returns how many characters it WANTED to write, which can
//     // be more than what actually fit.
//     int n = vsnprintf(base_detail, base_detail_left, fmt, ap);
//     va_end(ap);

//     if (n < 0) // encoding error, ignore
//         return;
//     if ((size_t)n >=
//         base_detail_left) // output was cut short, clamp to what fit
//         n = (int)base_detail_left - 1;

//     // Advance the write cursor so the next bmit() appends after this one.
//     base_detail += n;
//     base_detail_left -= n;
// }

/*
 * Accessor for the detail buffer. Because rmit() advances roll_detail, this
 * returns the end of the text written so far. To read the text, keep your
 * own pointer to the start of the buffer.
 */
char *get_detail(void)
{
    return roll_detail;
}