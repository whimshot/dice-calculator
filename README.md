# A (not always so simple) Dice Roll Calculator

A small, dependency-light parser and roller for standard RPG dice notation,
written in C for the [ClockworkPi](https://www.clockworkpi.com/)
[PicoCalc](https://www.clockworkpi.com/picocalc) powered by a
[Raspberry Pi](https://www.raspberrypi.com/)
[Pico](https://www.raspberrypi.com/products/raspberry-pi-pico-2/).

![Simple Dice Roll Calculator screen shot](images/DiceCalc-001.bmp)

```text
4d6kh3+2   ->   D6[5,2,6,3]kh3 + 2 = 16
```

It returns both the total and a readable breakdown of every die rolled.

## 1. Supported notation

| Syntax       | Meaning                                              |
|--------------|------------------------------------------------------|
| `d20`        | One twenty-sided die (the count defaults to 1)       |
| `2d6`        | Two six-sided dice, summed                           |
| `d%`         | Percentile die, same as `d100`                       |
| `c` & `coin` | Coin flip, same as `d2`                              |
| `4d6kh3`     | Roll 4d6, keep the highest 3                         |
| `2d20kl1`    | Roll 2d20, keep the lowest 1                         |
| `4d6kh`      | A bare `kh` / `kl` keeps 1 die                       |
| `3`          | Plain numbers work as constants                      |
| `2d6+3`      | Terms can be chained with `+` and `-`                |
| `1d8+1d6-2`  | Any mix of dice and constants                        |

Whitespace is ignored. The `d` and `k` can be upper or lower case, but the `h` / `l` after `k` must be lowercase.

### 1.1. Supported dice

Only dice defined in the `DieType` table are accepted:

| Name   | Sides |
|--------|-------|
| `COIN` | 2     |
| `D4`   | 4     |
| `D6`   | 6     |
| `D8`   | 8     |
| `D10`  | 10    |
| `D12`  | 12    |
| `D20`  | 20    |
| `D100` | 100   |

Anything else (`d7`, `d30`, ...) is a parse error, not a surprise result. A coin flip is `d2`, shown as `COIN[1]` or `COIN[2]`.

### 1.2. Limits

- Up to **12 dice** per term (`MAX_DICE`).
- Numbers above 100000 are rejected.
- The breakdown string is capped at 128 bytes (`DETAIL_LEN`) and is silently truncated if an expression is longer. The total is unaffected.

## 2. Usage

```c
RollResult r;
if (roll("4d6kh3+2", &r))
    printf("%s = %d\n", r.detail, r.total);
else
    printf("parse error\n");
```

`roll()` returns `1` on success and `0` on a parse error. On error, `r.total` is left untouched, so check the return value before reading it.

```c
typedef struct {
    int  total;               // final numeric result
    char detail[DETAIL_LEN];  // e.g. "D6[4,2] + 3"
} RollResult;
```

## 3. Building

The code depends on `pico_stdlib` and `pico_rand`. A minimal `CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.13)

# Set your board before including the SDK, e.g. pico2, pico2_w, pico_w
# set(PICO_BOARD pico2)

include(pico_sdk_import.cmake)
project(dice C CXX ASM)
pico_sdk_init()

add_executable(dice dice.c)
target_link_libraries(dice pico_stdlib pico_rand)

# Send printf over USB serial
pico_enable_stdio_usb(dice 1)
pico_enable_stdio_uart(dice 0)

pico_add_extra_outputs(dice)
```

Then:

```sh
mkdir build && cd build
cmake ..
make
```

Copy the resulting `dice.uf2` to the board while it is in BOOTSEL mode, and open the USB serial port to see the output.

## 4. How it works

The parser is a small recursive-descent parser. Each grammar rule below maps to one function: `expression` is `roll()`, `term` is `term()`, and `number` is `number()`.

### 4.1. Grammar

EBNF notation: `[ ]` optional, `{ }` zero or more, `|` alternative.

```ebnf
expression = term { addop term } ws ;
addop      = ws ( "+" | "-" ) ;

term       = ws ( dice | constant ) ;
constant   = number ;

dice       = [ count ] dieletter sides [ keep ] ;
count      = number ;
dieletter  = "d" | "D" ;
sides      = ( ws number ) | "%" ;
keep       = ( "k" | "K" ) ( "h" | "l" ) [ number ] ;

number     = digit { digit } ;
digit      = "0" | "1" | "2" | "3" | "4" | "5" | "6" | "7" | "8" | "9" ;
ws         = { " " | "\t" | "\n" | "\v" | "\f" | "\r" } ;
```

### 4.2. Semantics

| Rule             | Meaning                                                                      |
|------------------|------------------------------------------------------------------------------|
| `constant`       | Its own value.                                                               |
| `dice`           | Roll `count` dice (default 1) of the given size, then sum them (see `keep`). |
| `keep`           |                                                                              |
| `k`eep `h`ighest | `kh K` sums the highest `K` dice.                                            |
| `k`eep `l`owest  | `kl K` sums the lowest `K` dice.                                             |
| Rols to `K`eep   | `K` defaults to 1 and is clamped to `count`. `K` = 0 sums nothing.           |
| `sides` `%`      | Shorthand for 100, so `d%` is `d100`.                                        |
| `expression`     | Terms are added or subtracted strictly left to right.                        |

### 4.3. Whitespace and case

- Whitespace is allowed before a term, around `+` and `-`, and at the end of the expression.
- Whitespace is also allowed between the `d` and a numeric side count, so `2d 6` is legal.
- Whitespace is **not** allowed between the count and the `d` (`2 d6`), before `%`, before `k` (`d6 kh`), or between `kh`/`kl` and its number (`kh 3`).
- `d` and `k` may be upper or lower case. The `h` / `l` after `k` must be lower case.

### 4.4. Constraints

These are parse errors:

- Any number above 100000.
- A dice count of 0 or more than `MAX_DICE` (100).
- A side count that is not in the `DieType` table, such as `d7`.
- Characters left over after the expression, such as the `x` in `3d6x`.

### 4.5. Examples

| Input                  | Result                                           |
|------------------------|--------------------------------------------------|
| $\text{d}20$           | Valid: one $\text{d}20$                          |
| $2\text{d}6 + 3$       | Valid                                            |
| $4\text{D}6\text{Kh}3$ | Valid (`D` and `K` may be upper case)            |
| $4\text{d}6\text{kh}$  | Valid: keeps the single highest die              |
| $2\text{d }6$          | Valid (whitespace after `d` is allowed)          |
| d%                     | Valid: same as `d100`                            |
| $0\text{d}6$           | Error: count must be at least 1                  |
| $\text{d}7$            | Error: no such die                               |
| $2 \text{d}6$          | Error: whitespace before `d`                     |
| $4\text{d}6\text{KH}3$ | Error: `H` must be lower case                    |
| $3\text{d}6\text{x}$   | Error: trailing character                        |
| $-1\text{d}6$          | Error: no unary minus                            |

### 4.6. How the pieces fit together

- `term()` parses one dice roll or constant, rolls the dice, and sums them. For `kh`/`kl` it sorts a copy of the rolls and sums the top or bottom `K`.
- `roll()` evaluates the `+`/`-` chain left to right and rejects trailing garbage such as `3d6x`.
- A reverse lookup (`die_from_sides`) maps the number after `d` to a `DieType`, which is how unsupported dice get rejected.
- Randomness comes from `get_rand_32()`. `roll_die()` uses rejection sampling over the full 32-bit range, so there is no modulo bias.

## 5. Adding a die

Add an entry to the `DieType` enum (before `DIE_COUNT`) and to both the `die_sides` and `die_names` tables. The parser picks it up automatically.

## 6. Notes

- The parser keeps its state in file-level statics, so it is **not re-entrant**. Don't call `roll()` from two cores or threads at once.
- Evaluation is strictly left to right; there is no `*`, `/`, or parentheses.

## 7. Ideas for extending it

- Drop modifiers (`dl`, `dh`)
- Exploding dice (`!`), with a depth cap
- Rerolls (`r`) and success counting (`>`)
- Multiplication and parentheses via an extra `factor` level in the grammar
- ~~Aliases like *coin* or *c* for *d2*~~
- Use individual rolls to generate an integer of the form
  $(d_k \ldots d_3 d_2 d_1)_n$ where $n$ = die sides. $3\text{d}6$ would
  generate a 3 digit integer of base 6.
