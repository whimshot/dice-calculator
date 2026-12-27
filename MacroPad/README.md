# DiceCalc for the MacroPad RP2040 (*Dice-O-Pad*)

The [Adafruit MacroPad RP2040](https://www.adafruit.com/product/5128) front end,
shown on the splash screen as ***Dice-O-Pad***.

## Using it

1. Press a die key to choose the die.
2. Turn the knob to set how many to roll (1 to 20, wrapping around).
3. Press `R` to roll. The sum appears on the OLED.

Key layout, as drawn on the OLED:

|        |       |       |
|--------|-------|-------|
| C(oin) | (d)4  | (d)6  |
| (d)8   | (d)10 | (d)12 |
| (d)16  | (d)20 | (d)%  |
| `+`    | `R`   | `-`   |

The d100 key is labelled `%` and the coin key `C`. The `+` and `-` keys and the
knob's push switch have no function yet. Each key has its own color and
brightens while held.

## Hardware pins

| Function               | GPIO         |
|------------------------|--------------|
| Keys 1-12              | 1-12         |
| Encoder A / B / switch | 17 / 18 / 0  |
| NeoPixels              | 19           |
| OLED CS / RST / DC     | 22 / 23 / 24 |
| OLED SCK / MOSI (spi1) | 26 / 27      |

The OLED is a 128x64 SH1106 driven by [u8g2](https://github.com/olikraus/u8g2).

## Files

| File           | Role                                                   |
|----------------|--------------------------------------------------------|
| `macropad.c`   | `main()`, keys, encoder, OLED and LEDs                 |
| `dice_icons.h` | Die bitmaps for the splash screen                      |
| `ws2812.pio`   | PIO program for the NeoPixels                          |

## Building

From the repository root (see the [main README](../README.md#5-building) for
prerequisites):

```sh
cmake -S . -B build-macropad \
-DPICO_BOARD=adafruit_macropad_rp2040
cmake --build build-macropad -j
```

To flash, hold the knob down (it is the BOOT button) while pressing reset, then
copy `build-macropad/DiceCalc.uf2` to the drive that appears.
