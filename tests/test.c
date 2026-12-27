
#include "../dice_expr.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void dice_seed(uint32_t s);

static dice_status_t run(const char *e, double *r)
{
    char ex[128] = "";
    dice_status_t s = dice_eval(e, r, ex, sizeof ex);
    return s;
}

static void show(const char *e)
{
    char ex[128] = "";
    double r = 0;
    dice_status_t s = dice_eval(e, &r, ex, sizeof ex);
    if (s) // roll returned an error, show error
    {
        printf("%-24s %-4s %s\n", e, s ? "ERR" : "ok", dice_status_str(s));
    }
    else // rull succeeded, show result
    {
        printf("%-24s %-4s expanded=%-24s => %g\n", e, s ? "ERR" : "ok", ex, r);
    }
}

static void stats(const char *e, int n, double lo, double hi)
{
    double r, sum = 0, mn = 1e9, mx = -1e9;
    for (int i = 0; i < n; i++)
    {
        if (run(e, &r))
        {
            printf("%s: unexpected error\n", e);
            exit(1);
        }
        sum += r;
        if (r < mn)
            mn = r;
        if (r > mx)
            mx = r;
    }
    printf("%10s -> %6s%-10.3f %6s%-6g %6s%-6g %-14s\n", e, "mean = ", sum / n,
           "min = ", mn, "max = ", mx,
           (mn >= lo && mx <= hi) ? "in range" : "OUT OF RANGE!");
    if (mn < lo || mx > hi)
        exit(1);
}

int main(void)
{
    dice_seed(time(NULL));
    puts("--- samples ---");
    const char *ok[] = {"2d6+3",
                        "(2d6)*2 - floor(1d4/2)",
                        "(4d4!)^(2d6)",
                        "2d20kh1ma15 + 4",
                        "2d6%3",
                        "3d6!!p>5",
                        "3d6>3!",
                        "4D6DL1",
                        "4d6r1mi2dl1",
                        "4dF+2",
                        "5 - 2d6",
                        "8d10>6f1",
                        "d%",
                        "fac(d12)",
                        "npr(d256, d8)",
                        "sqrt(16)+1d1",
                        "sqrt(4d6)+2d4",
                        "10",
                        NULL};
    for (int i = 0; ok[i]; i++)
    {
        show(ok[i]);
    }
    puts("--- errors ---");
    const char *bad[] = {"4d6k1", "4d6kh9",    "4d6dl4", "1d6r<=6",
                         "1d1!",  "1d6mi5ma2", "4d6f1",  "4d6>3f>2",
                         "4d",    "4d6 +",     "0d6",    "4d6kh3kl1",
                         "d0",    NULL};
    for (int i = 0; bad[i]; i++)
    {
        show(bad[i]);
    }
    puts("--- statistics (200k rolls) ---");
    stats("4d6dl1", 200000, 3, 18); /* expected mean ~12.24 */
    stats("1d6!", 200000, 1, 1e9);  /* expected mean 4.2    */
    stats("1d6!!", 200000, 1, 1e9); /* expected mean 4.2    */
    stats("4dF", 200000, -4, 4);    /* expected mean 0      */
    stats("3d6mi2", 200000, 6, 18);
    stats("3d6ma5", 200000, 3, 15);
    stats("10d10>=8", 200000, 0, 10);     /* expected mean 3.0    */
    stats("10d10>=8f1", 200000, -10, 10); /* expected mean 2.0    */
    stats("d%", 200000, 1, 100);
    stats("2d20kh1", 200000, 1, 20); /* expected mean ~13.82 */
    stats("4d6r1", 200000, 4, 24);   /* expected mean 16.0   */
    stats("100d1000", 200000, 100, 1e5);
    puts("all good");
    return 0;
}
