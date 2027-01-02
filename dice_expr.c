/*
 * dice_expr.c - dice-notation front end for tinyexpr, using tiny-regex-c.
 *
 * Overview
 * --------
 * dice_eval() turns an expression such as
 *
 *     "(4d6dl1 + 2) * 2 - 1d4"
 *
 * into plain arithmetic by finding every dice term, rolling it, and
 * substituting the result in parentheses:
 *
 *     "((15) + 2) * 2 - (3)"
 *
 * That string is then evaluated by tinyexpr, so everything tinyexpr supports
 * (parentheses, + - * / ^ %, floor(), sqrt(), ...) works around dice for free.
 *
 * Supported dice notation (case-insensitive), roughly Roll20 / Foundry / Avrae:
 *
 *   NdS            roll N dice with S sides (N optional; S may be % or F)
 *   NdF            fudge dice: each die is -1, 0 or +1
 *   khN klN        keep highest / lowest N
 *   dhN dlN        drop highest / lowest N
 *   !  !!  !p !!p  explode / compounding / penetrating (optional condition)
 *   rCOND roCOND   reroll / reroll once
 *   miN maN        clamp each die to a minimum / maximum
 *   >N >=N <N <=N =N   count successes (comparator required)
 *   fCOND          failures subtract from the success count
 *
 * A COND is an optional comparator (< <= > >= =) followed by a number;
 * a bare number means "equals".
 *
 * Order of operations inside one term (independent of how the modifiers were
 * written):
 *
 *   reroll -> explode -> clamp -> keep/drop -> sum (or count successes)
 */
#include "dice_expr.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "re.h"       /* tiny-regex-c */
#include "tinyexpr.h" /* tinyexpr     */

#include "detail.h"
#include "detail_table.h"

/* ========================================================================== */
/* Random numbers                                                             */
/* ========================================================================== */

#ifdef DICE_HOST_TEST
/*
 * Host-side unit tests only (build with -DDICE_HOST_TEST): a tiny xorshift32
 * generator so test runs are repeatable. Never used in the firmware build.
 */
static uint32_t rng_state = 2463534242u;

void dice_seed(uint32_t s)
{
    rng_state = s ? s : 1u;
} /* 0 would lock xorshift */

static uint32_t rand32(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}
#else
/* On the Pico: hardware-seeded random numbers from the SDK. */
#include "pico/rand.h"
static uint32_t rand32(void)
{
    return get_rand_32();
}
#endif

/*
 * Uniform integer in [lo, hi] with no modulo bias.
 *
 * "r % span" alone would favour small values whenever 2^32 isn't a multiple of
 * span, so we throw away any draw at or above the largest multiple of span and
 * draw again (rejection sampling). The expected number of draws is ~1.
 */
static int rand_range(int lo, int hi)
{
    uint32_t span = (uint32_t)(hi - lo) + 1u;
    uint32_t limit = (0xFFFFFFFFu / span) * span; /* largest multiple of span */
    uint32_t r;
    do
    {
        r = rand32();
    } while (r >= limit);
    return lo + (int)(r % span);
}

/* ========================================================================== */
/* Limits                                                                     */
/* ========================================================================== */

/* Safety caps. They keep memory bounded and stop runaway explosions/rerolls. */
#define MAX_DICE 100    /* dice per term                                   */
#define MAX_SIDES 1000  /* sides per die                                   */
#define MAX_EXPLODE 100 /* total extra rolls from explosions per term      */
#define MAX_REROLL 100  /* reroll attempts per die                         */
#define MAX_POOL (MAX_DICE + MAX_EXPLODE) /* worst-case dice in a term   */
#define MAX_TERM_LEN 48 /* longest dice term we will parse, in characters  */

/* ========================================================================== */
/* Term description                                                           */
/* ========================================================================== */

/* Comparison operators usable in a condition: = < <= > >= */
typedef enum
{
    CMP_EQ,
    CMP_LT,
    CMP_LE,
    CMP_GT,
    CMP_GE
} cmp_op_t;

/* A condition such as ">=5". `set` is false when no condition was given. */
typedef struct
{
    bool set;
    cmp_op_t op;
    int val;
} cond_t;

/* Which keep/drop modifier a term has (at most one). */
typedef enum
{
    KD_NONE,
    KEEP_HI,
    KEEP_LO,
    DROP_HI,
    DROP_LO
} keepdrop_t;

/* Everything parse_term() learns about one dice term. */
typedef struct
{
    int count, sides;       /* "4d6": count = 4, sides = 6                */
    bool fudge;             /* dF: faces are -1, 0, +1 (sides is set to 3)*/
    keepdrop_t kd;          /* kh / kl / dh / dl, or KD_NONE              */
    int kd_n;               /* how many dice to keep or drop              */
    bool explode;           /* "!" present                                */
    bool compound;          /* "!!": extra rolls add to the same die      */
    bool penetrate;         /* "!p": each extra roll has 1 subtracted     */
    cond_t ex;              /* explode condition (default: max face)      */
    bool reroll;            /* "r" or "ro" present                        */
    bool reroll_once;       /* "ro": reroll at most once per die          */
    cond_t rr;              /* reroll condition                           */
    bool has_min, has_max;  /* "mi" / "ma" present                        */
    int min, max;           /* clamp bounds                               */
    cond_t succ, fail;      /* success / failure counting conditions      */
    char raw[MAX_TERM_LEN]; /* the original text of the term              */
} term_t;

/* Does value v satisfy condition c? */
static bool cond_match(const cond_t *c, int v)
{
    switch (c->op)
    {
    case CMP_EQ:
        return v == c->val;
    case CMP_LT:
        return v < c->val;
    case CMP_LE:
        return v <= c->val;
    case CMP_GT:
        return v > c->val;
    case CMP_GE:
        return v >= c->val;
    }
    return false;
}

/* ========================================================================== */
/* Parsing a single term                                                      */
/* ========================================================================== */

/*
 * Parse an unsigned decimal integer at *p and advance *p past it.
 * Returns false if there is no digit, or if the number is absurdly large
 * (the cap also prevents int overflow).
 */
static bool parse_int(const char **p, int *out)
{
    if (!isdigit((unsigned char)**p))
        return false;
    long v = 0;
    while (isdigit((unsigned char)**p))
    {
        v = v * 10 + (**p - '0');
        if (v > 100000)
            return false;
        (*p)++;
    }
    *out = (int)v;
    return true;
}

/*
 * Parse a condition like "<=3", ">5", "=2" or a bare "4" (meaning "=4").
 *
 *   need_cmp: a comparator character is mandatory (used for success counting,
 *             where a bare number would be ambiguous).
 *   need_val: a number must follow. When false, a lone "!" is allowed to mean
 *             "explode on the default condition" and leaves c->set false.
 */
static bool parse_cond(const char **p, cond_t *c, bool need_cmp, bool need_val)
{
    bool has_cmp = true;
    c->op = CMP_EQ;
    switch (**p)
    {
    case '<':
        (*p)++;
        if (**p == '=')
        {
            c->op = CMP_LE;
            (*p)++;
        }
        else
            c->op = CMP_LT;
        break;
    case '>':
        (*p)++;
        if (**p == '=')
        {
            c->op = CMP_GE;
            (*p)++;
        }
        else
            c->op = CMP_GT;
        break;
    case '=':
        (*p)++;
        c->op = CMP_EQ;
        break;
    default:
        has_cmp = false;
        break;
    }
    if (need_cmp && !has_cmp)
        return false;
    if (parse_int(p, &c->val))
    {
        c->set = true;
        return true;
    }
    /* No number: OK only for a bare "!" - a comparator with no number is not.
     */
    return !has_cmp && !need_val;
}

/*
 * Decode one NUL-terminated dice term (as found by the regex) into *t.
 * Returns false on any syntax error. Range checks live in validate().
 */
static bool parse_term(const char *s, term_t *t)
{
    const char *p = s;
    memset(t, 0, sizeof *t);
    strcpy(t->raw, s); // store the original text for error messages and verbose output
    t->count = 1; /* "d20" means "1d20"       */

    /* Dice count (optional). */
    if (isdigit((unsigned char)*p) && !parse_int(&p, &t->count))
        return false;

    /* The 'd'. */
    /*
     * 'd' introduces ordinary dice. 'c' is a coin flip: a two-sided die, so
     * each coin is worth 1 or 2. No sides follow a 'c'.
     */
    if (tolower((unsigned char)*p) != 'd' && tolower((unsigned char)*p) != 'c')
        return false;

    if (tolower((unsigned char)*p) == 'c')
    {
        t->sides = 2;
        p++;
    }
    else
    {
        p++;

        /* Sides: a number, '%' (= 100) or 'F' (fudge). */
        if (*p == '%')
        {
            t->sides = 100;
            p++;
        }
        else if (tolower((unsigned char)*p) == 'f')
        {
            t->fudge = true;
            t->sides = 3;
            p++;
        }
        else if (!parse_int(&p, &t->sides))
            return false;
    }
    /*
     * Modifiers, in any order. Each branch consumes exactly its own text; any
     * character we don't recognise makes the whole term invalid.
     */
    while (*p)
    {
        char c = (char)tolower((unsigned char)p[0]);
        char n = (char)tolower((unsigned char)p[1]);

        if ((c == 'k' || c == 'd') && (n == 'h' || n == 'l'))
        {
            /* kh/kl/dh/dl N - only one keep/drop modifier per term. */
            if (t->kd != KD_NONE)
                return false;
            bool hi = (n == 'h');
            t->kd = (c == 'k') ? (hi ? KEEP_HI : KEEP_LO)
                               : (hi ? DROP_HI : DROP_LO);
            p += 2;
            if (!parse_int(&p, &t->kd_n))
                return false;
        }
        else if (c == '!')
        {
            /* ! [!] [p] [COND] */
            if (t->explode)
                return false;
            t->explode = true;
            p++;
            if (*p == '!')
            {
                t->compound = true;
                p++;
            }
            if (tolower((unsigned char)*p) == 'p')
            {
                t->penetrate = true;
                p++;
            }
            if (!parse_cond(&p, &t->ex, false, false))
                return false;
        }
        else if (c == 'r')
        {
            /* r[o] COND */
            if (t->reroll)
                return false;
            t->reroll = true;
            p++;
            if (tolower((unsigned char)*p) == 'o')
            {
                t->reroll_once = true;
                p++;
            }
            if (!parse_cond(&p, &t->rr, false, true))
                return false;
        }
        else if (c == 'm' && (n == 'i' || n == 'a'))
        {
            /* mi N / ma N */
            int v;
            p += 2;
            if (!parse_int(&p, &v))
                return false;
            if (n == 'i')
            {
                t->has_min = true;
                t->min = v;
            }
            else
            {
                t->has_max = true;
                t->max = v;
            }
        }
        else if (c == 'f')
        {
            /* f COND - only meaningful together with a success condition.
             * (Fudge 'F' was already consumed in the sides position above.) */
            if (t->fail.set)
                return false;
            p++;
            if (!parse_cond(&p, &t->fail, false, true))
                return false;
        }
        else if (c == '<' || c == '>' || c == '=')
        {
            /* Success condition: comparator is required. */
            if (t->succ.set)
                return false;
            if (!parse_cond(&p, &t->succ, true, true))
                return false;
        }
        else
        {
            return false;
        }
    }
    return true;
}

/* ========================================================================== */
/* Validation                                                                 */
/* ========================================================================== */

/* True if condition c matches every face of the die (=> would loop forever). */
static bool cond_covers_all(const term_t *t, const cond_t *c)
{
    int lo = t->fudge ? -1 : 1;
    int hi = t->fudge ? 1 : t->sides;
    for (int v = lo; v <= hi; v++)
        if (!cond_match(c, v))
            return false;
    return true;
}

/*
 * Semantic checks that the parser can't do: ranges, impossible combinations,
 * and conditions that would make explode/reroll run forever. Also fills in the
 * default explode condition ("!" alone = explode on the maximum face).
 */
static dice_status_t validate(term_t *t)
{
    int lo = t->fudge ? -1 : 1;
    int hi = t->fudge ? 1 : t->sides;

    if (t->count < 1 || t->count > MAX_DICE)
        return DICE_ERR_RANGE;
    if (t->sides < 1 || t->sides > MAX_SIDES)
        return DICE_ERR_RANGE;

    /* Keep needs 1..count dice; drop must leave at least one die. */
    if (t->kd == KEEP_HI || t->kd == KEEP_LO)
    {
        if (t->kd_n < 1 || t->kd_n > t->count)
            return DICE_ERR_RANGE;
    }
    else if (t->kd != KD_NONE)
    {
        if (t->kd_n >= t->count)
            return DICE_ERR_RANGE;
    }

    if (t->explode)
    {
        if (!t->ex.set)
        { /* bare "!" = explode on max face */
            t->ex.set = true;
            t->ex.op = CMP_EQ;
            t->ex.val = hi;
        }
        if (cond_covers_all(t, &t->ex))
            return DICE_ERR_LOOP;
    }

    /* "ro" always terminates after one reroll, so only "r" needs the check. */
    if (t->reroll && !t->reroll_once && cond_covers_all(t, &t->rr))
        return DICE_ERR_LOOP;

    if (t->has_min && t->has_max && t->min > t->max)
        return DICE_ERR_RANGE;

    /* Failures only make sense as a deduction from a success count. */
    if (t->fail.set && !t->succ.set)
        return DICE_ERR_SYNTAX;

    /* A single face must not count as both a success and a failure. */
    if (t->succ.set && t->fail.set)
        for (int v = lo; v <= hi; v++)
            if (cond_match(&t->succ, v) && cond_match(&t->fail, v))
                return DICE_ERR_RANGE;

    return DICE_OK;
}

/* ========================================================================== */
/* Rolling a single term                                                      */
/* ========================================================================== */

/*
 * The dice currently in play. Static rather than a local array because the
 * Pico SDK's default stack is only 2 KB and this is up to MAX_POOL ints.
 * (This is also why dice_eval() is not reentrant.)
 */
static int pool[MAX_POOL];

/* Roll one die of the term's type: 1..sides, or -1..+1 for fudge dice. */
static int roll_die(const term_t *t)
{
    return t->fudge ? rand_range(-1, 1) : rand_range(1, t->sides);
}

/* Validate, roll and reduce one term to a single integer in *out. */
static dice_status_t eval_term(term_t *t, int *out, detail_table *dt)
{
    dice_status_t st = validate(t);
    if (st != DICE_OK)
        return st;

    /* Initial roll. n tracks how many dice are in the pool (it can grow). */
    int n = t->count;
    for (int i = 0; i < n; i++)
        pool[i] = roll_die(t);

    /*
        1. Rerolls. "r" repeats while the condition holds (capped); "ro" does
       one reroll and keeps whatever comes up, even if it matches again.
     */
    if (t->reroll)
    {
        for (int i = 0; i < n; i++)
        {
            int tries = 0;
            while (cond_match(&t->rr, pool[i]))
            {
                pool[i] = roll_die(t);
                if (t->reroll_once || ++tries >= MAX_REROLL)
                    break;
            }
        }
    }

    /*
        2. Explosions. Each original die keeps rolling while its latest *raw*
        roll matches the condition (also when penetrating, where the value
        added is raw - 1 but the explode check still uses the raw roll).
            !!  compounding: extra rolls are added to the same die.
            !   standard:    each extra roll becomes a new die in the pool.
        MAX_EXPLODE bounds the total extra rolls for the whole term.
    */
    if (t->explode)
    {
        int extra = 0;
        for (int i = 0; i < t->count; i++)
        {
            int raw = pool[i];
            while (cond_match(&t->ex, raw) && extra < MAX_EXPLODE)
            {
                raw = roll_die(t);
                extra++;
                int val = raw - (t->penetrate ? 1 : 0);
                if (t->compound)
                    pool[i] += val;
                else
                    pool[n++] = val;
            }
        }
    }

    /*
        3. Per-die clamp. Done after explosions so "ma5!" on a d6 still explodes
        (the explode check above used the unclamped roll).
     */
    for (int i = 0; i < n; i++)
    {
        if (t->has_min && pool[i] < t->min)
            pool[i] = t->min;
        if (t->has_max && pool[i] > t->max)
            pool[i] = t->max;
    }

    /*
        4. Keep / drop. Sort ascending (insertion sort; n <= 200), then select a
        window [from, to) of the sorted pool.
    */
    for (int i = 1; i < n; i++)
    {
        int v = pool[i], j = i - 1;
        while (j >= 0 && pool[j] > v)
        {
            pool[j + 1] = pool[j];
            j--;
        }
        pool[j + 1] = v;
    }
    int from = 0, to = n;
    switch (t->kd)
    {
    case KEEP_HI:
        from = n - t->kd_n;
        break; /* top N                        */
    case KEEP_LO:
        to = t->kd_n;
        break; /* bottom N                     */
    case DROP_HI:
        to = n - t->kd_n;
        break; /* everything but the top N     */
    case DROP_LO:
        from = t->kd_n;
        break; /* everything but the bottom N  */
    case KD_NONE:
        break;
    }

    /*
        5. Reduce: either sum the kept dice, or (if a success condition was
        given) count successes and subtract failures.

        Record the counted dice, e.g. "d6[4,5,6]" (see detail.h).
    */
    int total = 0;
    roll_detail_reset();
    if (t->fudge)
    {
        rmit("df[");
    }
    else
    {
        rmit("d%d[", t->sides);
    }
    for (int i = from; i < to; i++)
    {
        if (t->succ.set)
        {
            if (cond_match(&t->succ, pool[i]))
            {
                total++;
                if (i == to - 1)
                {
                    rmit("%d", 1);
                }
                else
                {
                    rmit("%d,", 1);
                }
            }
            if (t->fail.set && cond_match(&t->fail, pool[i]))
            {
                total--;
                if (i == to - 1)
                {
                    rmit("%d", -1);
                }
                else
                {
                    rmit("%d,", -1);
                }
            }
        }
        else
        {
            total += pool[i];
            if (i == to - 1)
            {
                rmit("%d", pool[i]);
            }
            else
            {
                rmit("%d,", pool[i]);
            }
        }
    }
    rmit("]");
    const char *roll_detail = get_roll_detail();
    const char *addr = detail_table_set(dt, t->raw, (void *)roll_detail);
    *out = total;
    return DICE_OK;
}

/* ========================================================================== */
/* Public API                                                                 */
/* ========================================================================== */

/*
 * Pattern used to *locate* dice terms. tiny-regex-c has no groups, alternation,
 * counted repeats or case-insensitive mode, so this is deliberately permissive:
 * it only finds candidates, and parse_term() does the real validation.
 *
 *   \d*                optional dice count
 *   [dD]               the 'd'
 *   [0-9fF%]           first character of the sides: digit, F (fudge) or %
 *   [0-9a-zA-Z!<>=]*   modifier characters (stops at operators and spaces)
 *
 * Notes:
 *   - '%' is accepted only as the sides character, so "2d6%3" is a roll
 *     followed by a modulo rather than one bogus term.
 *   - No tinyexpr function or constant name contains the letter 'd', so this
 *     can't match inside "floor(", "sqrt(", "pi", etc.
 *   - The character classes count against MAX_CHAR_CLASS_LEN in re.c (default
 *     40). This pattern fits; raise the limit if you extend the classes.
 */
#define DICE_PATTERN "\\d*[dD][0-9fF%][0-9a-zA-Z!<>=]*"
#define COIN_PATTERN "\\d*[cC][0-9a-zA-Z!<>=]*"

/*
 * Find the next dice or coin term in s. Returns its offset and sets *mlen,
 * or returns -1 if there are none.
 */
static int find_term(const char *s, int *mlen)
{
    int dlen = 0;
    int didx = re_match(DICE_PATTERN, s, &dlen);

    int from = 0, clen = 0, cidx;
    while ((cidx = re_match(COIN_PATTERN, s + from, &clen)) >= 0)
    {
        cidx += from;
        const char *c = s + cidx + strspn(s + cidx, "0123456789");
        int next = tolower((unsigned char)c[1]);

        /* Skip the 'c' in tinyexpr names: cos, ceil, acos, fac, ncr */
        bool mid_name = cidx > 0 && isalpha((unsigned char)s[cidx - 1]);
        bool starts_name = isalpha(next) && !strchr("kdrmf", next);
        if (!mid_name && !starts_name)
            break;
        from = (int)(c - s) + 1;
    }

    if (cidx >= 0 && (didx < 0 || cidx < didx))
    {
        *mlen = clen;
        return cidx;
    }
    *mlen = dlen;
    return didx;
}
/*
 * Append n bytes of s to out (capacity cap, current length *len), keeping the
 * result NUL-terminated. Returns false instead of overflowing.
 */
/* ---- String helpers ---- */
static bool append(char *out, size_t cap, size_t *len, const char *s, size_t n)
{
    if (*len + n + 1 > cap)
        return false;
    memcpy(out + *len, s, n);
    *len += n;
    out[*len] = '\0';
    return true;
}

/* Map a status code to a short message shown to the user. */
const char *dice_status_str(dice_status_t s)
{
    switch (s)
    {
    case DICE_OK:
        return "ok";
    case DICE_ERR_SYNTAX:
        return "malformed dice term";
    case DICE_ERR_RANGE:
        return "dice value out of range";
    case DICE_ERR_LOOP:
        return "condition matches every face (an infinite loop)";
    case DICE_ERR_OVERFLOW:
        return "expression too long";
    case DICE_ERR_EXPR:
        return "invalid arithmetic expression";
    }
    return "unknown error";
}

/* The library entry point. Contract is documented in dice_expr.h. */
dice_status_t dice_eval(const char *input, double *result, char *expanded,
                        size_t expanded_len, detail_table *dt)
{
    static char local[256]; /* fallback when the caller passes no buffer   */
    char *buf = expanded ? expanded : local;
    size_t cap = expanded ? expanded_len : sizeof(local);
    size_t len = 0;

    if (cap == 0)
    {
        return DICE_ERR_OVERFLOW;
    }
    buf[0] = '\0';

    /*
     * Walk the input. Each iteration: find the next dice term, copy the text
     * before it unchanged, then append the rolled result in parentheses.
     * (The parentheses keep "5-2d6" and "2d6^2" correct.)
     */
    const char *p = input;
    for (;;)
    {
        int mlen = 0;
        int idx = find_term(p, &mlen); /* idx = offset of match    */
        if (idx < 0 || mlen <= 0)
            break; /* no more dice terms       */

        /* Text before the term passes through untouched. */
        if (!append(buf, cap, &len, p, (size_t)idx))
        {
            return DICE_ERR_OVERFLOW;
        }

        /* Copy the term into its own NUL-terminated buffer for the parser. */
        if (mlen >= MAX_TERM_LEN)
        {
            return DICE_ERR_SYNTAX;
        }
        char termstr[MAX_TERM_LEN];
        memcpy(termstr, p + idx, (size_t)mlen);
        termstr[mlen] = '\0';

        term_t t;
        if (!parse_term(termstr, &t))
        {
            return DICE_ERR_SYNTAX;
        }

        int roll;
        dice_status_t st = eval_term(&t, &roll, dt);
        if (st != DICE_OK)
        {
            return st;
        }

        char num[16];
        int nl = snprintf(num, sizeof num, "(%d)", roll);
        if (!append(buf, cap, &len, num, (size_t)nl))
        {
            return DICE_ERR_OVERFLOW;
        }

        /* Continue in the *original* text, so results are never rescanned. */
        p += idx + mlen;
    }

    /* Whatever follows the last dice term. */
    if (!append(buf, cap, &len, p, strlen(p)))
    {
        return DICE_ERR_OVERFLOW;
    }

    /* Hand the now dice-free expression to tinyexpr. te_interp() sets `err` to
     * the 1-based error position (in the *expanded* string) on failure. */
    int err = 0;
    double v = te_interp(buf, &err);
    if (err)
    {
        return DICE_ERR_EXPR;
    }
    *result = v;
    return DICE_OK;
}