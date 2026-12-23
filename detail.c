
#include <ctype.h>  // isspace(), isdigit()
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h> // va_list, for our printf-style drawing helper
#include <stdio.h> // vsnpintf

#include "detail.h"
#include "detail_table.h"

/* Tells the compiler this works like printf so it can check format strings. */
static void emit(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void gmit(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/*
 * printf-style append to the detail buffer. Silently truncates when the
 * buffer is full, so a long expression can never overflow it.
 */
static void emit(const char *fmt, ...)
{
    // No room left (we always keep 1 byte for the '\0'), nothing to do.
    if (out_left <= 1)
        return;

    va_list ap;
    va_start(ap, fmt);
    // vsnprintf returns how many characters it WANTED to write, which can
    // be more than what actually fit.
    int n = vsnprintf(out, out_left, fmt, ap);
    va_end(ap);

    if (n < 0) // encoding error, ignore
        return;
    if ((size_t)n >= out_left) // output was cut short, clamp to what fit
        n = (int)out_left - 1;

    // Advance the write cursor so the next emit() appends after this one.
    out += n;
    out_left -= n;
}

/*
 * printf-style append to the generated buffer. Silently truncates when the
 * buffer is full, so a long expression can never overflow it.  For sides
 * less than 11 this gives us an n digit integer of base sides.
 */
static void gmit(const char *fmt, ...)
{
    // No room left (we always keep 1 byte for the '\0'), nothing to do.
    if (gen_left <= 1)
        return;

    va_list bp;
    va_start(bp, fmt);
    // vsnprintf returns how many characters it WANTED to write, which can
    // be more than what actually fit.
    int n = vsnprintf(gen, gen_left, fmt, bp);
    va_end(bp);

    if (n < 0) // encoding error, ignore
        return;
    if ((size_t)n >= gen_left) // output was cut short, clamp to what fit
        n = (int)gen_left - 1;

    // Advance the write cursor so the next gmit() appends after this one.
    gen += n;
    gen_left -= n;
}
