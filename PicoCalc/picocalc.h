#pragma once
#ifndef PICOCALC_H
#define PICOCALC_H
#ifdef __cplusplus
extern "C" {
#endif

/*
    PicoCalc dice roller: user interface

    This file is the front end for a dice-notation roller running on the
    ClockworkPi PicoCalc. It reads a line of text from the keyboard, either
    handles it as a built-in command (help, history, verbose, ...) or hands it
    to roll() in dice.c to be evaluated as a dice expression such as
    "2d6 + 4", and then draws the result on the 320x320 LCD.

    Screen layout (see setup_split_screen()):
        rows 0-1        frozen header: program name, version, "Verbose" flag
        rows 2..N-4     scrolling output area (new lines are drawn at
                        SCROLL_BOTTOM, then the region is scrolled up)
        last 3 rows     frozen footer containing the "> " input prompt
*/

#include "pico/bootrom.h"
#include "pico/rand.h"   // get_rand_32(): hardware-seeded random numbers
#include "pico/stdlib.h" // stdio_init_all(), sleep_ms()

#include "drivers/font.h"
#include "drivers/keyboard.h"
#include "drivers/lcd.h"
#include "drivers/picocalc.h"
#include "drivers/southbridge.h"

#include "screenshot/lcdshot.h"
#include "third_party/picocalc-shell/picocalc_shell.h"

#include "dice.h" // DieType, RollResult, MAX_DICE, DETAIL_LEN, roll()
#include "dice_expr.h"
#include "PicoCalc/history.h"

#define SCREEN_HEIGHT 320
#define SCREEN_WIDTH 320

/*
    Color palette. RGB() packs 8-bit red/green/blue values into the 16-bit
    (RGB565) pixel format the LCD uses. The trailing comments say where each
    color is used.
*/
extern const uint16_t white;
extern const uint16_t mustard;
extern const uint16_t spring_bouquet;
extern const uint16_t dusty_red;
extern const uint16_t muted_bright_blue;
extern const uint16_t dusty_purple;
extern const uint16_t mauve;
extern const uint16_t light_grey;

/*
    Layout constants, all measured in character cells:

    WIDE_SCREEN                 columns available with the small 5x10 font
    NARROW_SCREEN               columns available with the normal 8x10 font
    MAX_INLINE_DETAIL_LENGTH    longest verbose detail string that is still
                                drawn in the normal font on a multi-term roll
    SCROLL_BOTTOM               the text row where new output is drawn before
                                the scrolling region is scrolled up
*/
extern const uint8_t WIDE_SCREEN;
extern const uint8_t NARROW_SCREEN;
extern const uint8_t MAX_INLINE_DETAIL_LENGTH;
extern const uint8_t SCROLL_BOTTOM;
extern const uint8_t SCROLL_TOP;
extern const uint8_t INPUT_START_COLUMN;

void status_bar(char rollstring[64], bool verbose);

#endif // PICOCALC_H