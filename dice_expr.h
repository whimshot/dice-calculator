/*
 * dice_expr.h - evaluate arithmetic expressions containing RPG dice notation.
 *
 * Example input:   "(4d6dl1 + 2) * 2 - 1d4"
 *
 * How it works (see README.md for the full story):
 *   1. tiny-regex-c locates each dice term in the input string.
 *   2. A small hand-written parser decodes the term's modifiers.
 *   3. The term is rolled and replaced by "(result)" in a working string.
 *   4. tinyexpr evaluates the resulting plain-arithmetic string.
 *
 * Dependencies: tiny-regex-c (re.c / re.h), tinyexpr (tinyexpr.c / .h), and
 * on the Pico, pico/rand.h for randomness.
 */
#ifndef DICE_EXPR_H
#define DICE_EXPR_H

#include <stddef.h>
#include <stdint.h>
#include "detail_table.h"

/* Result codes returned by dice_eval(). */
typedef enum {
    /* Anything other than DICE_OK means *result was not written. */
    DICE_OK = 0,        /* success                                              */
    DICE_ERR_SYNTAX,    /* malformed dice term, e.g. "4d6k1"                    */
    DICE_ERR_RANGE,     /* count/sides/keep/drop/clamp out of range             */
    DICE_ERR_LOOP,      /* reroll/explode condition matches every face          */
    DICE_ERR_OVERFLOW,  /* expansion buffer too small                           */
    DICE_ERR_EXPR       /* tinyexpr rejected the expanded expression            */
} dice_status_t;

/* Human-readable, static description of a status code (never NULL). */
const char *dice_status_str(dice_status_t s);

/*
 * Evaluate `input` and store the value in *result.
 *
 * `expanded` (optional, may be NULL) receives the string that was handed to
 * tinyexpr, e.g. "(11)+3". This is handy for showing the user what was rolled.
 * If `expanded` is NULL an internal 256-byte buffer is used instead, which also
 * caps the expanded length. On error the contents of `expanded` are partial and
 * *result is left untouched.
 *
 * Not thread-safe or reentrant: it uses static working storage (the Pico's
 * default stack is too small for the dice pool).
 */
dice_status_t dice_eval(const char *input, double *result,
                        char *expanded, size_t expanded_len, detail_table *dt);

#endif /* DICE_EXPR_H */