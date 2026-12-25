# dice_expr

A small C module that evaluates arithmetic expressions containing RPG dice
notation, for the Raspberry Pi Pico SDK. It replaces the earlier `dice.c`.

```c
double result;
char   expanded[128];

if (dice_eval("(4d6dl1 + 2) * 2 - 1d4", &result, expanded, sizeof expanded) == DICE_OK)
    printf("%s = %g\n", expanded, result);      // ((15) + 2) * 2 - (3) = 31
```

Because the dice are replaced by plain numbers and the rest is handed to
[tinyexpr](https://github.com/codeplea/tinyexpr), everything tinyexpr supports
works around dice too: parentheses, `+ - * / ^ %`, `floor()`, `sqrt()`, and so on.

## How it works

1. **Find.** [tiny-regex-c](https://github.com/kokke/tiny-regex-c) scans the
   input for dice terms using a permissive pattern.
2. **Parse.** A small hand-written parser decodes the term's count, sides and
   modifiers, and rejects malformed or out-of-range terms.
3. **Roll.** The term is rolled and reduced to one integer.
4. **Substitute.** The integer replaces the term in a working string, wrapped in
   parentheses so that `5-2d6` and `2d6^2` keep the right precedence.
5. **Evaluate.** tinyexpr evaluates the finished string.

Why isn't the whole grammar a regex? tiny-regex-c deliberately stays tiny: it has
no groups, no alternation, no `{n,m}` repeats and no case-insensitive mode. The
regex therefore only *locates* candidate terms, and the C parser does the real
validation. The locating pattern is:

```regex
\d*[dD][0-9fF%][0-9a-zA-Z!<>=]*
```

A few consequences worth knowing:

- `%` is only accepted as the sides character, so `2d6%3` is a roll followed by a
  modulo, not one bogus term.
- No tinyexpr function or constant contains the letter `d`, so the pattern never
  matches inside `floor(`, `sqrt(`, `pi`, and friends.
- Dice results are never rescanned, so they can't be mistaken for notation.
- Text that doesn't look like a dice term (for example `4d`) is passed through
  untouched and rejected by tinyexpr, giving `DICE_ERR_EXPR`.

## Notation

Notation is case-insensitive and follows Roll20, Foundry and Avrae conventions.

| Syntax                     | Meaning                                               | Example            |
|----------------------------|-------------------------------------------------------|--------------------|
| `NdS`                      | Roll N dice with S sides (N defaults to 1)            | `3d6`, `d20`       |
| `Nc`                       | Coin flip (N defaults to 1). Tails = 1, Heads = 2.    | `3c`               |
| `d%`                       | Percentile die (d100)                                 | `d%`               |
| `NdF`                      | Fudge dice: each die is -1, 0 or +1                   | `4dF`              |
| `khN` / `klN`              | Keep the highest / lowest N dice                      | `2d20kh1`          |
| `dhN` / `dlN`              | Drop the highest / lowest N dice                      | `4d6dl1`           |
| `!`                        | Explode on the maximum face                           | `3d6!`             |
| `!COND`                    | Explode on a condition                                | `3d6!>5`           |
| `!!`                       | Compounding explode (extra rolls add to the same die) | `3d6!!`            |
| `!p`                       | Penetrating explode (each extra roll is reduced by 1) | `3d6!p`            |
| `!!p`                      | Compounding and penetrating                           | `3d6!!p`           |
| `rCOND`                    | Reroll while the condition matches                    | `4d6r1`, `4d6r<=2` |
| `roCOND`                   | Reroll once only                                      | `4d6ro1`           |
| `miN` / `maN`              | Clamp each die to a minimum / maximum                 | `4d6mi2`, `3d8ma6` |
| `>N` `>=N` `<N` `<=N` `=N` | Count successes (comparator required)                 | `8d10>=7`          |
| `fCOND`                    | Failures subtract from the success count              | `8d10>6f1`         |

A **COND** is an optional comparator (`<`, `<=`, `>`, `>=`, `=`) followed by a
number. A bare number means "equals", so `r1` is the same as `r=1`.

Modifiers can be written in any order, but each kind may appear at most once per
term (so `4d6kh3kl1` is rejected).

### Order of operations

Inside one dice term the order is fixed, regardless of how the modifiers were
written:

```text
reroll  ->  explode  ->  clamp  ->  keep/drop  ->  sum (or count successes)
```

So `4d6dl1r1` and `4d6r1dl1` give the same result, and `4d6ma5!` still explodes
on a 6 (the explode check uses the unclamped roll, and the clamp is applied
afterwards).

### Success counting

Adding a success condition changes the term's result from a sum to a count:
`8d10>6` is the number of dice showing 7 or more. With `f`, matching dice subtract
one from the count: `8d10>6f1` can be negative. In `8d10>6 + 3` the 3 is added to
the success count.

`f` is only allowed together with a success condition, and a face may not match
both (so `4d6>3f>2` is rejected).

### Things to be aware of

- **Comparator after `!`.** A comparator directly after `!` always belongs to the
  explosion: `3d6!>3` means "explode on 4 or more". To explode on the maximum and
  also count successes, put the success condition first: `3d6>3!`.
- **Fudge dice.** A bare `!` explodes on +1 and `r1` rerolls +1, which is rarely
  what anyone means. It works, but think before combining. Negative clamp values
  (`mi-1`) are not supported.
- **Clamping is per die**, not on the final total. To clamp a total, use
  tinyexpr: for example `max(...)` isn't built in, so wrap with `floor`/`abs` as
  needed or clamp in your own code after `dice_eval()` returns.

## API

```c
dice_status_t dice_eval(const char *input, double *result,
                        char *expanded, size_t expanded_len);
const char   *dice_status_str(dice_status_t status);
```

- `result` receives the value on success.
- `expanded` is optional (pass `NULL` to skip). It receives the string handed to
  tinyexpr, such as `(11)+3`, which is useful for showing what was rolled. When
  `NULL`, an internal 256-byte buffer is used, which also caps the expression
  length.
- The function is **not reentrant**: it uses static working storage, because the
  Pico SDK's default stack (2 KB) is too small for the dice pool.

### Status codes

| Code                | Meaning                                                                       |
|---------------------|-------------------------------------------------------------------------------|
| `DICE_OK`           | Success                                                                       |
| `DICE_ERR_SYNTAX`   | Malformed dice term, such as `4d6k1`, or `f` without a success condition      |
| `DICE_ERR_RANGE`    | Count, sides, keep/drop or clamp out of range, such as `4d6kh9` or `0d6`      |
| `DICE_ERR_LOOP`     | A reroll or explode condition matches every face, such as `1d6r<=6` or `1d1!` |
| `DICE_ERR_OVERFLOW` | The expanded expression doesn't fit the buffer                                |
| `DICE_ERR_EXPR`     | tinyexpr rejected the arithmetic, such as `4d6 +`                             |

For `DICE_ERR_EXPR`, tinyexpr's error position refers to the *expanded* string,
not your original input.

### Limits

Defined at the top of `dice_expr.c`:

| Constant       | Default | Purpose                                         |
|----------------|---------|-------------------------------------------------|
| `MAX_DICE`     | 100     | Dice per term                                   |
| `MAX_SIDES`    | 1000.   | Sides per die                                   |
| `MAX_EXPLODE`  | 100     | Extra rolls from explosions per term (hard cap) |
| `MAX_REROLL`   | 100     | Reroll attempts per die (hard cap)              |
| `MAX_TERM_LEN` | 48      | Longest dice term, in characters                |

Conditions that would loop forever are rejected up front. The caps are a second
safety net.

## Randomness

On the Pico, rolls use `get_rand_32()` from `pico/rand.h`. Each roll uses
rejection sampling to avoid modulo bias, so every face is equally likely.

## Building

### Dependencies

Copy these into your project (or add them as submodules):

- `re.c`, `re.h` from [tiny-regex-c](https://github.com/kokke/tiny-regex-c)
- `tinyexpr.c`, `tinyexpr.h` from [tinyexpr](https://github.com/codeplea/tinyexpr)

Check each project's repository for its license terms before redistributing.

### Pico SDK (CMake)

```cmake
add_executable(dice_app
    main.c
    dice_expr.c
    re.c
    tinyexpr.c
)

target_link_libraries(dice_app pico_stdlib pico_rand m)
pico_add_extra_outputs(dice_app)
```

tinyexpr uses `malloc` and libm, which adds some flash usage on the RP2040.

### Host tests

`test.c` runs sample expressions, error cases and 200,000-roll statistical checks
(for example, `4d6dl1` should average about 12.24 and `1d6!` about 4.2). It uses a
seeded generator, so runs are repeatable:

```sh
gcc -DDICE_HOST_TEST test.c dice_expr.c re.c tinyexpr.c -lm -o dtest
./dtest
```

`-DDICE_HOST_TEST` swaps the Pico RNG for a deterministic xorshift generator. Never
define it in a firmware build.

## tiny-regex-c configuration

The locating pattern uses three character classes. Together they fit within
tiny-regex-c's default `MAX_CHAR_CLASS_LEN` of 40 in `re.c`. If you extend the
classes (for example, to allow more modifier letters), raise that constant.
