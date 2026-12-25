# A (not always so simple) Dice Roll Calculator

A small, dependency-light dice roller for the
[ClockworkPi](https://www.clockworkpi.com/)
[PicoCalc](https://www.clockworkpi.com/picocalc) and the
[Adafruit MacroPad RP2040](https://www.adafruit.com/product/5128), written in C
on the [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk).

![Simple Dice Roll Calculator screen shot](images/DiceCalc-001.bmp)

**Simplified *(Original)*** Format

$4\text{d}6 - 2\text{d}4$

![Simplified Format 4d6-2d4](images/4d6-2d4.png)

$$
4\text{d}6 - 2\text{d}4  \stackrel{\text{roll}}{\rightarrow} 8 - 3 \stackrel{tinyexpr}{=} 5
$$

**Complex *(Fancy)*** Format

Rolls like this $4\text{d}6\text{dl}1 + 2 * 2 - 1\text{d}4$ are now possible.

![Complex Format 4d6dl1 + 2 * 2 - 1d4](images/4d6dl1.png)

$$
(4\text{d}6\text{dl}1 + 2) * 2 - 1\text{d}4 \stackrel{\text{roll}}{\rightarrow} ((12) + 2) * 2 - (3)
\stackrel{\text{tinyexpr}}{=} 13
$$

Or this sqrt(8d%) * ln(5d8)

![Square Root - Natural Log sqrt(8d%) * ln(5d8)](images/sqrt.png)

$$
\sqrt{8\text{d}\char37} * \ln(5\text{d}8)
\stackrel{\text{roll}}{\rightarrow}
\sqrt{342} * \ln(18)
\stackrel{\text{tinyexpr}}{=} 43.4523
$$

or even this ncr(4d6, 3d4) *(combinations of n choose r or nCr)*

![Combinations sample image](images/ncr.png)

$$
\binom{4\text{d}6}{3\text{d}4} \stackrel{\text{roll}}{\rightarrow} \binom{15}{9} \stackrel{\text{tinyexpr}}{=} 5005
$$

You type an arithmetic expression with dice in it, and you get the total plus
the expanded expression (in verbose mode) that shows what was rolled.

- [1. Project status](#1-project-status)
- [2. Dice notation](#2-dice-notation)
  - [2.1. Dice terms](#21-dice-terms)
  - [2.2. Examples](#22-examples)
  - [2.3. Limits and errors](#23-limits-and-errors)
  - [2.4. Legacy `roll()` notation](#24-legacy-roll-notation)
- [3. Using the evaluator from C](#3-using-the-evaluator-from-c)
- [4. Hardware targets](#4-hardware-targets)
  - [4.1. PicoCalc](#41-picocalc)
  - [4.2. MacroPad RP2040](#42-macropad-rp2040)
- [5. Building](#5-building)
  - [5.1. Prerequisites](#51-prerequisites)
  - [5.2. Configure and build](#52-configure-and-build)
- [6. Host tests](#6-host-tests)
- [7. Releases](#7-releases)
- [8. Repository layout](#8-repository-layout)
- [9. Third-party code](#9-third-party-code)
- [10. Ideas for extending it](#10-ideas-for-extending-it)
- [11. License](#11-license)

## 1. Project status

The project is moving from a hand-written parser to a new evaluator:

| Module                        | Role                                                                                 |
|-------------------------------|--------------------------------------------------------------------------------------|
| `dice_expr.c` / `dice_expr.h` | **New.** Full notation, arithmetic via tinyexpr. See [`dice_expr.md`](dice_expr.md). |
| `dice.c` / `dice.h`           | **Legacy.** The original parser: `+`/`-` only, `kh`/`kl`, `RollResult` breakdown.    |

Both are compiled into the firmware. At the moment the PicoCalc and MacroPad
front ends still call the legacy `roll()`; `dice_eval()` is built in and covered
by the host tests, but is not wired into the user interfaces yet. Everything in
[section 2](#2-dice-notation) describes `dice_eval()`. The legacy notation is
summarised in [section 2.4](#24-legacy-roll-notation).

## 2. Dice notation

`dice_eval()` finds each dice term, rolls it, replaces it with the result in
parentheses, and hands the rest to [tinyexpr](https://github.com/codeplea/tinyexpr).
Anything tinyexpr understands works around dice: parentheses, `+ - * / ^ %`,
`floor()`, `sqrt()`, and so on.

Notation is case-insensitive and follows Roll20, Foundry and Avrae conventions.

### 2.1. Dice terms

| Syntax                     | Meaning                                              | Example           |
|----------------------------|------------------------------------------------------|-------------------|
| `NdS`                      | Roll N dice with S sides (N defaults to 1)           | `3d6`, `d20`      |
| `d%`                       | Percentile die (`d100`)                              | `d%`              |
| `NdF`                      | Fudge dice: each die is -1, 0 or +1                  | `4dF`             |
| `khN` / `klN`              | Keep the highest / lowest N dice                     | `2d20kh1`         |
| `dhN` / `dlN`              | Drop the highest / lowest N dice                     | `4d6dl1`          |
| `!`                        | Explode on the maximum face                          | `3d6!`            |
| `!COND`                    | Explode on a condition                               | `3d6!>5`          |
| `!!`                       | Compounding explode                                  | `3d6!!`           |
| `!p`                       | Penetrating explode (each extra roll reduced by 1)   | `3d6!p`           |
| `rCOND`                    | Reroll while the condition matches                   | `4d6r1`, `4d6r<=2`|
| `roCOND`                   | Reroll once only                                     | `4d6ro1`          |
| `miN` / `maN`              | Clamp each die to a minimum / maximum                | `4d6mi2`, `3d8ma6`|
| `>N` `>=N` `<N` `<=N` `=N` | Count successes                                      | `8d10>=7`         |
| `fCOND`                    | Failures subtract from the success count             | `8d10>6f1`        |

A **COND** is an optional comparator (`<`, `<=`, `>`, `>=`, `=`) followed by a
number; a bare number means "equals", so `r1` is `r=1`. Modifiers can be written
in any order, but each kind may appear once per term.

Inside a term the order is always: reroll, explode, clamp, keep/drop, then sum
(or count successes).

### 2.2. Examples

| Input                      | What it does                                         |
|----------------------------|------------------------------------------------------|
| `d20 + 5`                  | One d20 plus 5                                       |
| `4d6dl1`                   | Ability score: roll 4d6, drop the lowest             |
| `2d20kh1 + 4`              | Advantage                                            |
| `8d10>=7`                  | Number of dice showing 7 or more                     |
| `8d10>6f1`                 | Successes on 7+, each 1 subtracts one                |
| `3d6!!p>5`                 | Compounding, penetrating explosions, count 6 and up  |
| `(2d6)*2 - floor(1d4/2)`   | Arithmetic around dice                               |
| `sqrt(16) + 1d1`           | tinyexpr functions work too                          |

### 2.3. Limits and errors

| Constant       | Default | Purpose                                      |
|----------------|---------|----------------------------------------------|
| `MAX_DICE`     | 100     | Dice per term                                |
| `MAX_SIDES`    | 1000    | Sides per die                                |
| `MAX_EXPLODE`  | 100     | Extra rolls from explosions per term         |
| `MAX_REROLL`   | 100     | Reroll attempts per die                      |
| `MAX_TERM_LEN` | 48      | Longest dice term, in characters             |

Errors come back as a `dice_status_t`: `DICE_ERR_SYNTAX`, `DICE_ERR_RANGE`,
`DICE_ERR_LOOP` (a condition that matches every face, like `1d6r<=6`),
`DICE_ERR_OVERFLOW` and `DICE_ERR_EXPR`. The full notation rules, gotchas and
error table live in [`dice_expr.md`](dice_expr.md).

### 2.4. Legacy `roll()` notation

The legacy parser in `dice.c` is what the front ends use today.

- `NdS`, `d%`, `c` / `coin` (a d2), `kh` / `kl` with an optional count, and
  integer constants.
- Terms are chained with `+` and `-` only, left to right. No `*`, `/`,
  parentheses or unary minus.
- Only dice in the `DieType` table are accepted: `COIN`, `D4`, `D6`, `D8`,
  `D10`, `D12`, `D16`, `D20` and `D100`. Anything else (`d7`) is a parse error.
- Up to 12 dice per term (`MAX_DICE`), numbers up to 100000.
- `roll()` returns `1` on success and `0` on a parse error, and fills in a
  `RollResult` (`total`, `detail`, `rollstring`, `generated`, `base`).

## 3. Using the evaluator from C

```c
#include "dice_expr.h"

double result;
char   expanded[128];

dice_status_t s = dice_eval("4d6kh3+2", &result, expanded, sizeof expanded);
if (s == DICE_OK)
    printf("%s = %g\n", expanded, result);        // (12)+2 = 14
else
    printf("error: %s\n", dice_status_str(s));
```

- `expanded` is optional; pass `NULL` to skip it.
- On error `result` is left untouched.
- `dice_eval()` is **not reentrant**. It uses static working storage because the
  default Pico stack is too small for the dice pool, so don't call it from two
  cores at once.
- Randomness comes from `get_rand_32()` with rejection sampling, so there is no
  modulo bias.

## 4. Hardware targets

### 4.1. PicoCalc

Runs on a Raspberry Pi Pico 2 (or Pimoroni Pico Plus 2 / Plus 2 W) in the
PicoCalc. Type an expression on the keyboard and press Enter; the result is drawn
on the 320x320 LCD.

| Function Key | What it does                                          |
|--------------|-------------------------------------------------------|
| `F1`         | Show the help text                                    |
| `F2`         | Dice Terms.                                           |
| `F3`         | Math Functions.                                       |
| `F4`         | Show past rolls                                       |
| `F5`         | Exit to the loader                                    |
| `F7`         | Save a screenshot to `SD:/screenshots` on the SD card |
| `F8`         | Clear the screen                                      |
| `F9`         | Toggle verbose output                                 |

Line editing: Left and Right move the cursor, Backspace deletes, and Up and Down
walk through the history of earlier lines (empty lines and immediate repeats are
not stored).

### 4.2. MacroPad RP2040

Runs on the Adafruit MacroPad RP2040 with its 128x64 OLED. One key per die
selects the die type, the rotary encoder sets how many dice to roll, and a
dedicated roll key (index 10 in `MacroPad/macropad.c`) rolls them. The result is
shown on the OLED and the key LEDs light as keys are pressed.

## 5. Building

### 5.1. Prerequisites

- [Pico SDK](https://github.com/raspberrypi/pico-sdk) (the project is set up for
  2.3.1), with `PICO_SDK_PATH` set, or the Raspberry Pi Pico VS Code extension.
- `cmake` 3.13+ and the `arm-none-eabi` GCC toolchain.
- The git submodules:

```sh
git clone --recurse-submodules <repo-url>
# or, in an existing checkout:
git submodule update --init --recursive
```

The submodules are `external/u8g2`, `external/picocalc-text-starter` and
`external/picocalc-extras`. tinyexpr, tiny-regex-c and `picocalc_shell.h` are
vendored in `external/`.

### 5.2. Configure and build

The board you pass as `PICO_BOARD` picks the front end:

| `PICO_BOARD`                   | Target                                                      |
|--------------------------------|-------------------------------------------------------------|
| `pico2`                        | [ClockworPi PicoCalc](https://www.clockworkpi.com/picocalc) |
| `pico2_w`                      | [ClockworPi PicoCalc](https://www.clockworkpi.com/picocalc) |
| `pimoroni_pico_plus2_rp2350`   | [ClockworPi PicoCalc](https://www.clockworkpi.com/picocalc) |
| `pimoroni_pico_plus2_w_rp2350` | [ClockworPi PicoCalc](https://www.clockworkpi.com/picocalc) |
| `adafruit_macropad_rp2040`     | [Adafruit MacroPad](https://www.adafruit.com/product/5128)  |

The default is `pimoroni_pico_plus2_w_rp2350`.

```sh
mkdir build
cd build
cmake -DPICO_BOARD=pico2 ..
make -j
```

This produces `DiceCalc.uf2`. Hold BOOTSEL while connecting the board (on the
PicoCalc, the `bootsel` command also works), then copy the `.uf2` to the drive
that appears. USB serial is enabled and UART output is off.

Notes:

- The firmware is built with `PICO_STACK_SIZE=0x1000`.
- The PicoCalc build uses `lcd.patch` against the PicoCalc text-starter
  drivers' `lcd.c` (fixes for scroll-region blitting). Apply it inside
  `external/picocalc-text-starter` if your checkout does not already have it.

## 6. Host tests

`tests/test.c` runs sample expressions, error cases and 200,000-roll statistical
checks (for example, `4d6dl1` should average about 12.24 and `1d6!` about 4.2).
It builds on a normal PC with no Pico SDK, using a seeded generator so runs are
repeatable:

```sh
pushd tests
gcc -DDICE_HOST_TEST -I.. -I../external/tinyexpr -I../external/tiny-regex-c \
    test.c ../dice_expr.c ../external/tiny-regex-c/re.c \
    ../external/tinyexpr/tinyexpr.c -lm -o dtest
./dtest
```

The last line should be `all good`. `-DDICE_HOST_TEST` swaps the Pico RNG for a
deterministic xorshift generator, so never define it in a firmware build.

## 7. Releases

Publishing a GitHub release runs `.github/workflows/release.yml`. It builds
firmware for `adafruit_macropad_rp2040`, `pico2` and
`pimoroni_pico_plus2_rp2350`, and attaches each `.uf2` to the release named with
the tag and board, for example `DiceCalc-v1.0.20-pico2.uf2`. Bump the version in
`CMakeLists.txt` (`pico_set_program_version`) before tagging.

## 8. Repository layout

```text
dice_expr.c/.h      New evaluator (tiny-regex-c + tinyexpr)
dice_expr.md        Full notation and API reference for dice_expr
dice.c/.h           Legacy parser and roller
PicoCalc/           PicoCalc UI, line editor (read_line) and history ring buffer
MacroPad/           MacroPad UI, die icons, WS2812 PIO program
tests/test.c        Host-side tests for dice_expr
external/           tinyexpr, tiny-regex-c, picocalc-shell, plus submodules
images/             Screenshots
THOUGHTS.md         Design notes
lcd.patch           Patch for the PicoCalc LCD driver
CMakeLists.txt      Pico SDK build for both targets
```

## 9. Third-party code

- [picocalc-extras](https://github.com/ctorkildson-netizen/picocalc-extras) for screenshots.
- [picocalc-text-starter](https://github.com/BlairLeduc/picocalc-text-starter)
  LCD control and display commands.
- [picocalc-shell](https://github.com/BlairLeduc/picocalc-shell) only
  `picocalc_shell.h`, taken under the MIT licence (see
  `external/picocalc-shell/README.md`).
- [tiny-regex-c](https://github.com/kokke/tiny-regex-c)
- [tinyexpr](https://github.com/codeplea/tinyexpr), Zlib license.
- [u8g2](https://github.com/olikraus/u8g2) for the MacroPad OLED.

Check each project's repository for its license terms before redistributing.

## 10. Ideas for extending it

- [x] ~~Wire `dice_eval()` into the front ends and retire `dice.c`.~~
  - [x] ~~PicoCalc~~
  - [x] ~~MacroPad~~
- [ ] Bring back the ~~`c`~~ / `coin` aliases in the new evaluator.
  - [x] ~~`c`~~
  - [ ] `coin`
- [ ] Use individual rolls of the form $k$b$n$ to generate
  an integer of the form $(\overline{d_k d_{k-1} \ldots d_2 d_1 d_0})_n$,
  a $k$ digit number of base $n$. $3\text{b}6$ would produce a 3-digit
  base-6 integer. See `THOUGHTS.md`.

## 11. License

[![CC BY-NC-SA 4.0][cc-by-nc-sa-image]][cc-by-nc-sa]

This work is licensed under a
[Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International License][cc-by-nc-sa].

[cc-by-nc-sa]: https://creativecommons.org/licenses/by-nc-sa/4.0/
[cc-by-nc-sa-image]: https://licensebuttons.net/l/by-nc-sa/4.0/88x31.png
