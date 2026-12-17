/*
    dice.h - public interface for the RPG dice notation parser/roller

        Usage:
        RollResult r;
        if (roll("4d6kh3+2", &r))
            printf("%s = %d\n", r.detail, r.total);

        See README.md for the supported notation.
*/

#ifndef DICE_H
#define DICE_H

#ifdef __cplusplus
extern "C"
{
#endif

#define MAX_DICE 12   /* most dice allowed in one term ex. 12d12 */
#define DETAIL_LEN 256 /* size of the breakdown buffer, including the '\0' */

    /*
        Every die we support. The enum value is an index into the die_sides and
        die_names tables in dice.c, so keep all three in sync. DIE_COUNT is not
        a die: it is always last and is simply how many dice there are.
        */
    typedef enum
    {
        COIN,
        D2,
        D4,
        D6,
        D8,
        D10,
        D12,
        D16,
        D20,
        D100,
        DIE_COUNT
    } DieType;

    extern const int die_sides[DIE_COUNT];
    extern const char *const die_names[DIE_COUNT];

    /* What roll() hands back to the caller. */
    typedef struct
    {
        int total;                   // final numeric result */
        char detail[DETAIL_LEN];     // breakdown text, e.g. "D6[4,2] + 3" */
        char rollstring[DETAIL_LEN]; // Original string passed to roll()
        /*
            Where sides <= 8 store the individual rolls as a string
            4c ->  COIN[H,H,H,T] -> 1110 a random 4bit binary number.

            generated: stores the number generated
            base: stores the base of the number generated (no. of sides)
        */
        char generated[DETAIL_LEN];
        int base;
    } RollResult;

    /*
        Parse and evaluate a dice expression such as "2d6+3" or "4d6kh3".

            expr : the expression to evaluate
            res  : filled in with the total and breakdown on success

        Returns 1 on success, 0 on a parse error (res->total is then untouched).

        Not re-entrant: parser state lives in file-level statics, so don't call
        this from two cores or threads at once.
     */
    int roll(const char *expr, RollResult *res);

#ifdef __cplusplus
}
#endif

#endif /* DICE_H */