/*
 * dice.c - RPG dice notation parser and roller for the RP2350 (Pico SDK)
 *
 * Understands expressions like:
 *     d20          one twenty-sided die (count defaults to 1)
 *     2d6+3        two six-sided dice plus 3
 *     4d6kh3       roll 4d6, keep the highest 3
 *     2d20kl1-1    roll 2d20, keep the lowest 1, subtract 1
 *     d%           percentile die (same as d100)
 *     c or coin    coin flip (same as d2)
 *     1d8+1d6+2    several terms chained with + and -
 *
 * Only dice that exist in the DieType table are accepted, so "d7" is an
 * error rather than a surprise.
 *
 * ------------------------------------------------------------------------
 * Grammar (EBNF: [ ] optional, { } zero or more, | alternative)
 * ------------------------------------------------------------------------
 *
 *     expression = term { addop term } ws ;
 *     addop      = ws ( "+" | "-" ) ;
 *
 *     term       = ws ( dice | constant ) ;
 *     constant   = number ;
 *
 *     dice       = [ count ] dieletter sides [ keep ] ;
 *     count      = number ;
 *     dieletter  = "d" | "D" ;
 *     sides      = ( ws number ) | "%" ;
 *     keep       = ( "k" | "K" ) ( "h" | "l" ) [ number ] ;
 *
 *     number     = digit { digit } ;
 *     digit      = "0" | "1" | "2" | "3" | "4" | "5" | "6" | "7" | "8" | "9" ;
 *     ws         = { " " | "\t" | "\n" | "\v" | "\f" | "\r" } ;
 *
 * Lexical notes
 *   - Whitespace is allowed before a term, around + and -, after the
 *     expression, and between the "d" and a numeric SIDES ("2d 6" is legal).
 *     It is NOT allowed between COUNT and "d", before "%", before "k", or
 *     between "kh"/"kl" and its number.
 *   - "d" and "k" may be upper or lower case; the "h" / "l" after "k" must
 *     be lower case.
 *   - There is no unary minus, "*", "/" or parentheses.
 *
 * Semantics
 *   - constant   : its own value.
 *   - dice       : roll COUNT dice (COUNT defaults to 1). With no keep
 *                  clause all of them are summed. With "kh K" the highest
 *                  K are summed, with "kl K" the lowest K. K defaults to 1
 *                  and is clamped to COUNT; K = 0 sums nothing.
 *   - "d%"       : shorthand for "d100".
 *   - expression : terms are added or subtracted strictly left to right.
 *
 * Static constraints (violations are parse errors)
 *   - Every NUMBER must be <= 100000.
 *   - COUNT must be in 1..MAX_DICE.
 *   - SIDES must match a die in the DieType table (e.g. 2, 4, 6, 8, 10, 12,
 *     20, 100); anything else, such as "d7", is rejected.
 *   - No characters may remain after the expression.
 */

#include <ctype.h>  // isspace(), isdigit()
#include <stdint.h> // uint32_t, UINT32_MAX
#include <stdio.h>  // printf(), vsnprintf()
#include <stdlib.h> // qsort()
#include <string.h> // strcpy()

#include "pico/rand.h"   // get_rand_32(): hardware-seeded random numbers
#include "pico/stdlib.h" // stdio_init_all(), sleep_ms()

#include "dice.h" // DieType, RollResult, MAX_DICE, DETAIL_LEN, roll()

/* ------------------------------------------------------------------------
 * Die definitions
 * ------------------------------------------------------------------------ */

/*
 * The DieType enum lives in dice.h. Its values double as indexes into the
 * two tables below, so the enum and both tables must stay in sync.
 * DIE_COUNT is always last: it isn't a die, it's just how many dice there
 * are (used for array sizes and loop bounds).
 */

/*
 * Number of faces for each die, indexed by DieType.
 * Designated initializers ([COIN] = 2) mean the order here doesn't matter
 * and a missing entry would be zero (which would break roll_die).
 */
const int die_sides[DIE_COUNT] = {[COIN] = 2, [D4] = 4,   [D6] = 6,
                                  [D8] = 8,   [D10] = 10, [D12] = 12,
                                  [D16] = 16, [D20] = 20, [D100] = 100};

/*
 * Display name for each die, used in the roll breakdown, e.g. "D6[4,2]".
 * "const char *const" means neither the strings nor the pointers can change,
 * so the whole table can live in flash instead of using precious RAM.
 */
const char *const die_names[DIE_COUNT] = {
    [COIN] = "coin", [D4] = "d4",   [D6] = "d6",
    [D8] = "d8",     [D10] = "d10", [D12] = "d12",
    [D16] = "d16",   [D20] = "d20", [D100] = "d100"};

char digits[16] = {'0', '1', '2', '3', '4', '5', '6', '7',
                   '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'};

/* ------------------------------------------------------------------------
 * Parser state
 * ------------------------------------------------------------------------
 */

/* MAX_DICE, DETAIL_LEN and RollResult are defined in dice.h.
 * Note MAX_DICE sizes two int arrays that live on the stack in term(). */

/*
 * Parser state is kept in file-level statics so the small parsing functions
 * don't need to pass it around. The trade-off: this code is not re-entrant,
 * so don't call roll() from two threads/cores at once.
 */
static const char *p; // parse cursor: points at the next unread character
static int ok;        // starts at 1; any function sets it to 0 on a parse error
static char *out;     // write cursor into the detail buffer
static size_t out_left; // bytes still free in the detail buffer
static char *gen;       // write individual digits for an int as string
static size_t gen_left; // bytes still free in the generated buffer

/*
    ------------------------------------------------------------------------
    String helper
    ------------------------------------------------------------------------
*/

void to_uppercase(char *str)
{
    for (int i = 0; str[i] != '\0'; i++)
    {
        // Cast to unsigned char to avoid undefined behavior with negative char
        // values
        str[i] = toupper((unsigned char)str[i]);
    }
}

/* ------------------------------------------------------------------------
 * Output helper
 * ------------------------------------------------------------------------ */

/* Tells the compiler this works like printf so it can check format strings. */
static void emit(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void gmit(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>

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

/* ------------------------------------------------------------------------
 * Low-level parsing helpers
 * ------------------------------------------------------------------------ */

/* Advance the cursor past any whitespace. */
static void skip(void)
{
    while (isspace(
        (unsigned char)*p)) // cast avoids undefined behaviour for chars > 127
        p++;
}

/*
 * Parse an unsigned decimal number at the cursor and return it.
 * Sets ok = 0 if there is no digit here, or if the value gets absurdly
 * large (the guard stops int overflow on input like "99999999999d6").
 */
static int number(void)
{
    int n = 0;
    skip();
    if (!isdigit((unsigned char)*p))
    {
        ok = 0;
        return 0;
    }
    while (isdigit((unsigned char)*p))
    {
        n = n * 10 + (*p++ - '0'); // append the next digit
        if (n > 100000)
        {
            ok = 0;
            return 0;
        } /* overflow guard */
    }
    return n;
}

/*
 * Reverse lookup: given a face count (e.g. 20), find which DieType has it.
 * Returns the DieType index, or -1 if we have no such die. This is what
 * rejects things like "d7".
 */
static int die_from_sides(int sides)
{
    for (int i = 0; i < DIE_COUNT; i++)
        if (die_sides[i] == sides)
            return i;
    return -1;
}

/* ------------------------------------------------------------------------
 * Random numbers
 * ------------------------------------------------------------------------ */

/*
 * Roll one die and return 1..sides.
 *
 * Plain "r % sides" is slightly biased: if the random range isn't an exact
 * multiple of 'sides', the low results come up a touch more often. To fix
 * that we compute 'limit', the largest multiple of 'sides' that fits in the
 * 32-bit range, and throw away (re-roll) anything at or above it. What's
 * left maps onto 0..sides-1 perfectly evenly.
 *
 * Note this uses the full 32-bit range that get_rand_32() produces, not
 * RAND_MAX (which is only 31 bits and would reject about half of all draws).
 */
static int roll_die(DieType t)
{
    uint32_t sides = (uint32_t)die_sides[t];
    uint32_t limit = UINT32_MAX - (UINT32_MAX % sides); // remove modulo bias
    uint32_t r;
    do
    {
        r = get_rand_32(); // 32 random bits from the hardware
    } while (r >= limit); // reject values in the biased tail and try again
    // 0..sides-1 is the raw face. Normal dice shift it to 1..sides; a coin
    // keeps 0..1 where 0 is tails and 1 is heads.
    int face = (int)(r % sides);
    return (t == COIN) ? face : face + 1;
}

/* qsort comparator: ascending order for ints. */
static int cmp_int(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

/* ------------------------------------------------------------------------
 * Grammar: term
 * ------------------------------------------------------------------------ */

/*
 * If the text at the cursor is exactly 'word' (case-insensitive), consume
 * it and return 1. Otherwise leave the cursor alone and return 0.
 * 'word' must be lower case.
 */
static int match_word(const char *word)
{
    const char *q = p;
    while (*word)
    {
        if (tolower((unsigned char)*q) != *word)
            return 0;
        q++;
        word++;
    }
    p = q;
    return 1;
}

/*
 * Parse and evaluate one term: either a plain number ("3") or a dice roll
 * ("2d6", "d20", "4d6kh3"). Appends a description of what happened to the
 * detail buffer and returns the term's numeric value.
 */
static int term(void)
{
    skip();

    int sides = 2;

    // Leading count. If there isn't one, "d20" means "1d20".
    int has_count = isdigit((unsigned char)*p);
    int count = has_count ? number() : 1;
    if (!ok)
        return 0;

    int type;
    if (match_word("coin") || match_word("c")) // "coin" must be tried first
    {
        type = COIN; // shorthand for d2
    }
    else if (*p == 'd' || *p == 'D')
    {
        p++; // consume the 'd'

        if (*p == '%')
        {
            p++;
            sides = 100;
        }
        else
            sides = number();
        if (!ok)
            return 0;

        type = die_from_sides(sides);
    }
    else
    {
        // No 'd' and no coin keyword: this is either a plain constant or
        // no term at all.
        if (!has_count)
        {
            ok = 0;
            return 0;
        }
        emit("%d", count);
        gmit("%c", digits[count]);
        return count;
    }

    /*
        Validate: the die must exist in our table and the count must be sane.
        for % die the max count is smaller than others.

    */
    if (type < 0 || count < 1 || count > MAX_DICE)
    {
        ok = 0;
        return 0;
    }

    // Roll every die. 'rolls' keeps the original order (for display);
    // 'sorted' is a copy we can sort for keep-highest / keep-lowest.
    int rolls[MAX_DICE], sorted[MAX_DICE];
    emit("%s[", die_names[type]);
    for (int i = 0; i < count; i++)
    {
        rolls[i] = sorted[i] = roll_die((DieType)type);
        if (i)
            emit(",");
        if (type == COIN)
        {
            emit("%c", rolls[i] ? 'H' : 'T'); // 1 = heads, 0 = tails
            gmit("%d", rolls[i]);
        }
        else
        {
            emit("%d", rolls[i]);
            gmit("%c", digits[rolls[i] - 1]);
        }
    }
    emit("]");

    // Optional keep modifier: "kh3" = keep highest 3, "kl" = keep lowest 1.
    // Default is to keep everything. 'high' remembers which direction.
    int keep = count, high = 1;
    if ((*p == 'k' || *p == 'K') && (p[1] == 'h' || p[1] == 'l'))
    {
        high = (p[1] == 'h');
        p += 2; // consume "kh" or "kl"
        // A bare "kh" with no number means keep 1 (the classic advantage roll).
        keep = isdigit((unsigned char)*p) ? number() : 1;
        if (!ok)
            return 0;
        if (keep > count) // can't keep more dice than we rolled
            keep = count;
        emit("k%c%d", high ? 'h' : 'l', keep);
    }

    // Sort ascending, then sum a window of 'keep' dice from the top end
    // (keep highest) or the bottom end (keep lowest).
    qsort(sorted, count, sizeof sorted[0], cmp_int);
    int sum = 0, start = high ? count - keep : 0;
    for (int i = start; i < start + keep; i++)
        sum += sorted[i];
    return sum;
}

/* ------------------------------------------------------------------------
 * Grammar: expr (public entry point)
 * ------------------------------------------------------------------------ */

/*
 * Parse and evaluate a full dice expression.
 *
 *   expr : the text to parse, e.g. "4d6kh3+2"
 *   res  : filled in with the total and the breakdown on success
 *
 * Returns 1 on success, 0 on a parse error (res->total is then untouched).
 */
int roll(const char *expr, RollResult *res)
{
    // Reset parser state for this call.
    p = expr;
    ok = 1;
    out = res->detail;
    out_left = DETAIL_LEN;
    res->detail[0] = '\0';
    gen = res->generated;
    gen_left = sizeof(res->generated);
    res->generated[0] = '\0';
    snprintf(res->rollstring, sizeof res->rollstring, "%s", expr);
    ;

    // The first term, then any number of "+ term" / "- term" after it.
    // Evaluation is strictly left to right, which is all + and - need.
    int total = term();
    for (skip(); ok && (*p == '+' || *p == '-'); skip())
    {
        char op = *p++;
        emit(" %c ", op); // show the operator in the breakdown
        int v = term();
        total += (op == '+') ? v : -v;
    }

    // If anything is left over (e.g. "3d6x"), the input wasn't valid.
    if (*p != '\0')
        ok = 0;
    if (ok)
        res->total = total;
    return ok;
}