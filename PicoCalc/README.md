# DiceCalc for the PicoCalc

The [ClockworkPi PicoCalc](https://www.clockworkpi.com/picocalc) front end. Type
a dice expression, press Enter, and read the total on the 320x320 LCD.
Expressions are evaluated by `dice_eval()`; the notation is described in
[`dice_expr.md`](../dice_expr.md).

**Simplified *(Original)*** Format

$4\text{d}6 - 2\text{d}4$

![Simplified Format 4d6-2d4](../images/4d6-2d4.png)

$$
4\text{d}6 - 2\text{d}4  \stackrel{\text{roll}}{\rightarrow} 8 - 3 \stackrel{tinyexpr}{=} 5
$$

**Complex *(Fancy)*** Format

Rolls like this $4\text{d}6\text{dl}1 + 2 * 2 - 1\text{d}4$ are now possible.

![Complex Format 4d6dl1 + 2 * 2 - 1d4](../images/4d6dl1.png)

$$
4\text{d}6\text{dl}1 + 2 * 2 - 1\text{d}4 \stackrel{\text{roll}}{\rightarrow} (12) + 2 * 2 - (3)
\stackrel{\text{tinyexpr}}{=} 13
$$

Or this sqrt(8d%) * ln(5d8)

![Square Root - Natural Log sqrt(8d%) * ln(5d8)](../images/sqrt.png)

$$
\sqrt{8\text{d}\char37} * \ln(5\text{d}8)
\stackrel{\text{roll}}{\rightarrow}
\sqrt{342} * \ln(18)
\stackrel{\text{tinyexpr}}{=} 53.4523
$$

or even this ncr(4d6, 3d4) *(combinations of n choose r or nCr)*

![Combinations sample image](../images/ncr.png)

$$
\binom{4\text{d}6}{3\text{d}4} \stackrel{\text{roll}}{\rightarrow} \binom{15}{9} \stackrel{\text{tinyexpr}}{=} 5005
$$

## Screen

- **Header:** program name and version, plus `Verbose` when verbose output is on.
- **Middle:** scrolling results. Expressions too long for one line are split,
  one term per line.
- **Bottom:** the `>` prompt and the function key bar.

Input that can't be evaluated gets a short (and sassy) reply and the error
description.

## Keys

| Function Key  | Action                                           |
|---------------|--------------------------------------------------|
| `F1`          | Help                                             |
| `F2`          | Dice terms (Up/Down scroll, Esc returns)         |
| `F3`          | Math functions (Up/Down scroll, Esc returns)     |
| `F4`          | Show past rolls (`0` is the newest)              |
| `F5`          | Exit to the loader                               |
| `F7`          | Save a screenshot to `SD:/screenshots`           |
| `F8`          | Clear the scrolling area                         |
| `F9`          | Toggle verbose output (shows what was rolled)    |
| Left / Right  | Move the cursor                                  |
| Up / Down     | Browse history                                   |
| Backspace     | Delete the character before the cursor           |

## Typed commands

| Command           | Action                   |
|-------------------|--------------------------|
| `verb`            | Toggle verbose output    |
| `bootsel` or `bs` | Reboot into BOOTSEL mode |

## History

The last 32 successful rolls are kept in RAM, so they are lost at power-off. An
immediate repeat is not stored again. Pressing Down past the newest entry
restores the line you were typing. History starts with one example roll.

## Files

| File                      | Role                                              |
|---------------------------|---------------------------------------------------|
| `picocalc.c` / `.h`       | `main()`, screen layout, commands, result display |
| `read_line.c` / `.h`      | Line editor and function key handling             |
| `history.c` / `.h`        | History ring buffer                               |
| `help.c` / `.h`           | Help, dice term and function screens              |

## Building

From the repository root (see the [main README](../README.md#5-building) for
prerequisites):

```sh
cmake -S . -B build -DPICO_BOARD=pico2
cmake --build build -j
```

Other supported boards are `pico2_w`, `pimoroni_pico_plus2_rp2350` and
`pimoroni_pico_plus2_w_rp2350` (the default). Copy `build/DiceCalc.uf2` to the
board in BOOTSEL mode.
