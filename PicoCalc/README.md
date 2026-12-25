# DiceCalc for the PicoCalc

The [ClockworkPi PicoCalc](https://www.clockworkpi.com/picocalc) front end. Type
a dice expression, press Enter, and read the total on the 320x320 LCD.
Expressions are evaluated by `dice_eval()`; the notation is described in
[`dice_expr.md`](../dice_expr.md).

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
