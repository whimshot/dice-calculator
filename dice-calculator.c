#include <stdio.h>   // printf(), vsnprintf()

#include "pico/rand.h"    // get_rand_32(): hardware-seeded random numbers
#include "pico/stdlib.h"  // stdio_init_all(), sleep_ms()

#include "dice.h"         // DieType, RollResult, MAX_DICE, DETAIL_LEN, roll()


/* ------------------------------------------------------------------------
 * Demo
 * ------------------------------------------------------------------------ */

int main()
{
    stdio_init_all(); // bring up USB/UART serial so printf works

    while (true)
    {
        // Older test code: printed one raw random number per die type.
        // Kept for reference, handy when checking the hardware RNG.
        // printf("%12s %6s %-8s\n", "32bit Random", "Die", "Roll");
        // printf("%12s %6s %-8s\n", "------------", "-----", "----");
        // for (int i = 0; i < DIE_COUNT; i++)
        // {
        //     uint32_t r32 = get_rand_32();
        //     char *die_name = die_names[i];
        //     int roll = r32 % die_sides[i];
        //     if (die_sides[i] == 2) printf("%12u %6s %-8s\n", r32, die_name, roll ? "Heads" : "Tails");
        //     else printf("%12u %6s %-8d\n", r32, die_name, roll);
        // }

        // Roll once a second and print the breakdown and total.
        RollResult r;
        if (roll("4d6kh3+2", &r))
            printf("%s = %d\n", r.detail, r.total); /* D6[5,2,6,3]kh3 + 2 = 16 */
        sleep_ms(1000);
        printf("\n");
    }
}