/*
 * macropad.c - key, rotary encoder and OLED status display for the
 *              Adafruit MacroPad RP2040 (Pico SDK + u8g2)
 *
 * What it does:
 *   - Drives the 128x64 SH1106 OLED over hardware SPI through u8g2.
 *   - Polls the 12 key switches and the encoder's push switch, with a
 *     simple debounce.
 *   - Counts rotary encoder movement using GPIO interrupts and a
 *     quadrature lookup table.
 *   - Lights a NeoPixel under each key, brighter while it is held.
 *   - Shows one status screen: a box per key (filled while pressed), the
 *     roll being built, and its total.
 *
 * Controls:
 *   keys 1-9      choose the die (coin, d4 ... d100)
 *   encoder turn  choose how many dice (1-20)
 *   + / - keys    keep the current term and add or subtract another
 *   R key         roll
 *   encoder click reset
 *
 * Overall structure:
 *   1. Pin definitions and encoder interrupt handler
 *   2. u8g2 glue code (SPI transfer and GPIO/delay callbacks)
 *   3. Drawing helpers
 *   4. main(): setup, then a polling loop that redraws only on change
 */

#include <stdarg.h> // va_list, for our printf-style drawing helper
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>  // vsnprintf()
#include <string.h> // strlen()

/* Pico SDK */
#include "hardware/pio.h"
#include "hardware/spi.h"
#include "hardware/sync.h" // save_and_disable_interrupts(), restore_interrupts()
#include "pico/stdlib.h"

/* OLED drivers */
#include "u8g2.h"

/* MacroPad UI */
#include "dice_icons.h"
#include "ws2812.pio.h" // Generated at build time from ws2812.pio

/* DiceCalc */
#include "dice_expr.h"

/* ------------------------------------------------------------------------
 * Pin definitions
 * ------------------------------------------------------------------------ */

// OLED wiring. spi1 on the RP2040 uses GPIO 26 for SCK and 27 for MOSI.
// CS, DC and RST are plain GPIOs that we toggle ourselves.
#define OLED_SPI spi1
#define OLED_CS 22   // chip select (active low)
#define OLED_RST 23  // display reset
#define OLED_DC 24   // data/command select: 0 = command, 1 = data
#define OLED_SCK 26  // SPI clock
#define OLED_MOSI 27 // SPI data out

// Rotary encoder pins. "u" suffix makes them unsigned, matching the
// "uint gpio" parameters of the Pico SDK functions.
// Verify ROTA, ROTB, and ENCODER_SW against your MacroPad revision pinout.
#define ENC_A_PIN 17u // encoder channel A
#define ENC_B_PIN 18u // encoder channel B
#define ENC_SW_PIN 0u // encoder push switch

// The encoder cycles through positions 0 .. ENC_POSITIONS-1 and wraps around
// at both ends (0 to 19 here). Position + 1 is the number of dice.
#define ENC_POSITIONS MAX_DICE

// GPIO numbers for the 12 key switches, in key order (key 1 is index 0).
// Each switch connects its pin to ground when pressed.
static const uint8_t KEY_PINS[12] = {1u, 2u, 3u, 4u,  5u,  6u,
                                     7u, 8u, 9u, 10u, 11u, 12u};

// The 12 NeoPixels are chained on one data pin and are RGB, not RGBW.
#define NEOPIXEL_PIN 19
#define NUM_PIXELS 12
#define IS_RGBW false

// Set in main() but not read anywhere yet.
uint8_t old_roll_count;
uint8_t old_die;

#define MAX_DICE 20    /* most dice allowed in one term ex. 20d12 */
#define DETAIL_LEN 256 /* size of the breakdown buffer, including the '\0' */

/*
    Every die we support. The enum value is an index into the die_sides and
    die_names tables below, so keep all three in sync. DIE_COUNT is not
    a die: it is always last and is simply how many dice there are.
    */
typedef enum
{
    COIN,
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

/* ------------------------------------------------------------------------
 * Die definitions
 * ------------------------------------------------------------------------ */

/*
 * The DieType enum is defined above. Its values double as indexes into the
 * two tables below, so the enum and both tables must stay in sync.
 * DIE_COUNT is always last: it isn't a die, it's just how many dice there
 * are (used for array sizes and loop bounds).
 */

/*
 * Number of faces for each die, indexed by DieType.
 * Designated initializers ([COIN] = 2) mean the order here doesn't matter
 * and a missing entry would be zero.
 */
const uint8_t die_sides[DIE_COUNT] = {[COIN] = 2, [D4] = 4,   [D6] = 6,
                                      [D8] = 8,   [D10] = 10, [D12] = 12,
                                      [D16] = 16, [D20] = 20, [D100] = 100};

/*
 * Notation for each die, used to build the text given to dice_eval().
 * "const char *const" means neither the strings nor the pointers can change,
 * so the whole table can live in flash instead of using precious RAM.
 */
const char *const die_names[DIE_COUNT] = {
    [COIN] = "c",  [D4] = "d4",   [D6] = "d6",   [D8] = "d8",  [D10] = "d10",
    [D12] = "d12", [D16] = "d16", [D20] = "d20", [D100] = "d%"};

/*
    Color setup for the neopixels in the keys
*/

// Same packing as urgb_u32(), but usable in static initializers
// WS2812 LEDs expect green, red, blue order in the top 24 bits.
#define URGB(r, g, b)                                                          \
    (((uint32_t)(g) << 24) | ((uint32_t)(r) << 16) | ((uint32_t)(b) << 8))

#define OFF URGB(0, 0, 0)
#define WHITE URGB(8, 8, 8)
#define BRIGHT_WHITE URGB(48, 48, 48)

// Idle colors: 12 hues spaced around the color wheel
#define RED URGB(32, 0, 0)
#define ORANGE URGB(32, 8, 0)
#define YELLOW URGB(32, 24, 0)
#define LIME URGB(16, 32, 0)
#define GREEN URGB(0, 32, 0)
#define MINT URGB(0, 32, 16)
#define CYAN URGB(0, 24, 32)
#define AZURE URGB(0, 10, 32)
#define BLUE URGB(0, 0, 32)
#define PURPLE URGB(16, 0, 32)
#define MAGENTA URGB(32, 0, 32)
#define PINK URGB(32, 0, 16)

// Pressed colors: same hues, 2.25x brighter
#define BRIGHT_RED URGB(72, 0, 0)
#define BRIGHT_ORANGE URGB(72, 18, 0)
#define BRIGHT_YELLOW URGB(72, 54, 0)
#define BRIGHT_LIME URGB(36, 72, 0)
#define BRIGHT_GREEN URGB(0, 72, 0)
#define BRIGHT_MINT URGB(0, 72, 36)
#define BRIGHT_CYAN URGB(0, 54, 72)
#define BRIGHT_AZURE URGB(0, 22, 72)
#define BRIGHT_BLUE URGB(0, 0, 72)
#define BRIGHT_PURPLE URGB(36, 0, 72)
#define BRIGHT_MAGENTA URGB(72, 0, 72)
#define BRIGHT_PINK URGB(72, 0, 36)

// Colour of each key when released, in key order.
static const uint32_t key_colors[NUM_PIXELS] = {
    RED,    CYAN,   PURPLE, // keys 1 2 3
    LIME,   PINK,   GREEN,  // keys 4 5 6
    BLUE,   YELLOW, AZURE,  // keys 7 8 9
    ORANGE, MINT,   MAGENTA // keys + 0 -
};

// Colour of each key while held.
static const uint32_t key_bright_colors[NUM_PIXELS] = {
    BRIGHT_RED,    BRIGHT_CYAN,   BRIGHT_PURPLE, // keys 1 2 3
    BRIGHT_LIME,   BRIGHT_PINK,   BRIGHT_GREEN,  // keys 4 5 6
    BRIGHT_BLUE,   BRIGHT_YELLOW, BRIGHT_AZURE,  // keys 7 8 9
    BRIGHT_ORANGE, BRIGHT_MINT,   BRIGHT_MAGENTA // keys + 0 -
};

// Label drawn in each on-screen box. R is "roll".
const char *keys[NUM_PIXELS] = {"C",  "4",  "6", "8", "10", "12",
                                "16", "20", "%", "+", "R",  "-"};

// Queue one colour for the PIO; waits if its FIFO is full.
static inline void put_pixel(PIO pio, uint sm, uint32_t pixel_grb)
{
    pio_sm_put_blocking(pio, sm, pixel_grb);
}

/* ------------------------------------------------------------------------
 * Rotary encoder state and interrupt handler
 * ------------------------------------------------------------------------ */

// Running total of encoder movement in raw quadrature steps. Written from
// the interrupt handler and read from the main loop, so it must be
// volatile: otherwise the compiler may cache it in a register and the main
// loop would never see updates.
static volatile int32_t encoder_steps = 0;

// The previous two-bit encoder state, (A << 1) | B. The handler compares it
// against the new state to work out which way the encoder turned.
static volatile int8_t prev_ab = 0;

/*
 * Quadrature state transition table.
 *
 * An encoder's A and B outputs go through a Gray-code sequence as it turns:
 *     00 -> 01 -> 11 -> 10 -> 00 ... (one direction)
 *     00 -> 10 -> 11 -> 01 -> 00 ... (the other direction)
 * Only one bit changes per step. We pack the old and new states into a
 * 4-bit index, (prev_ab << 2) | curr_ab, and look up the result:
 *     +1 or -1 : a valid step in one direction or the other
 *      0       : no change, or an impossible jump (both bits changed at
 *                once), which is almost certainly contact bounce, so we
 *                ignore it
 */
static const int8_t QUAD_TABLE[16] = {0, 1, -1, 0,  -1, 0,  0, 1,
                                      1, 0, 0,  -1, 0,  -1, 1, 0};

/*
 * GPIO interrupt handler, called on every rising or falling edge of A or B.
 *
 * It keeps interrupt time short: read both pins, look up the step, update
 * the counter. The parameters are required by the callback signature but we
 * don't need them, because we re-read both pins ourselves.
 */
static void encoder_irq_callback(uint gpio, uint32_t events)
{
    (void)gpio;   // unused: avoids "unused parameter" warnings
    (void)events; // unused

    // Read the current level of both channels (1 = high, 0 = low).
    uint8_t a = gpio_get(ENC_A_PIN) ? 1u : 0u;
    uint8_t b = gpio_get(ENC_B_PIN) ? 1u : 0u;

    // Pack into the 2-bit state, build the table index, and accumulate.
    uint8_t curr_ab = (a << 1) | b;
    uint8_t idx = (prev_ab << 2) | curr_ab;
    encoder_steps += QUAD_TABLE[idx];
    // Remember this state for the next edge.
    prev_ab = curr_ab;
}

/* ------------------------------------------------------------------------
 * u8g2 display glue
 *
 * u8g2 is hardware independent. It talks to the display only through two
 * callback functions that we supply, one for sending bytes and one for
 * GPIO pins and delays. Both are written in terms of Pico SDK calls below.
 * ------------------------------------------------------------------------ */

// The display object. u8g2 keeps all its state (including the framebuffer)
// in here, and every u8g2_* call takes a pointer to it.
static u8g2_t u8g2;

/*
 * 1. Byte transfer callback: u8g2 calls this to send data over SPI.
 *
 *   msg     : what u8g2 wants us to do (a U8X8_MSG_BYTE_* code)
 *   arg_int : a number whose meaning depends on msg
 *   arg_ptr : a pointer whose meaning depends on msg
 *
 * Returns 1 if we handled the message, 0 if we don't know it.
 */
uint8_t u8x8_byte_pico_hw_spi(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int,
                              void *arg_ptr)
{
    switch (msg)
    {
    case U8X8_MSG_BYTE_SEND:
        // Send arg_int bytes starting at arg_ptr. Blocks until done.
        spi_write_blocking(OLED_SPI, (uint8_t *)arg_ptr, arg_int);
        break;

    case U8X8_MSG_BYTE_INIT:
        // One-time SPI setup: start the peripheral at 4 MHz and hand the
        // SCK and MOSI pins over to it. (Default SPI mode 0 is what the
        // SH1106 expects.)
        spi_init(OLED_SPI, 4 * 1000 * 1000); // 4 MHz
        gpio_set_function(OLED_SCK, GPIO_FUNC_SPI);
        gpio_set_function(OLED_MOSI, GPIO_FUNC_SPI);
        break;

    case U8X8_MSG_BYTE_SET_DC:
        // Tell the display whether the next bytes are commands (0) or
        // pixel data (1).
        gpio_put(OLED_DC, arg_int);
        break;

    case U8X8_MSG_BYTE_START_TRANSFER:
        // Select the display: CS is active low.
        gpio_put(OLED_CS, 0);
        break;

    case U8X8_MSG_BYTE_END_TRANSFER:
        // Deselect the display.
        gpio_put(OLED_CS, 1);
        break;

    default:
        return 0; // message not handled
    }
    return 1;
}

/*
 * 2. GPIO and delay callback: u8g2 calls this to set up pins, wait, and
 *    drive the CS, DC and reset lines.
 *
 * Same parameters and return value as the byte callback above.
 */
uint8_t u8x8_gpio_and_delay_pico(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int,
                                 void *arg_ptr)
{
    switch (msg)
    {
    case U8X8_MSG_GPIO_AND_DELAY_INIT:
        // Configure the control pins as outputs with sensible idle levels.
        gpio_init(OLED_CS);
        gpio_set_dir(OLED_CS, GPIO_OUT);
        gpio_put(OLED_CS, 1); // idle high = display deselected

        gpio_init(OLED_DC);
        gpio_set_dir(OLED_DC, GPIO_OUT);

        gpio_init(OLED_RST);
        gpio_set_dir(OLED_RST, GPIO_OUT);
        gpio_put(OLED_RST, 1); // high = display out of reset
        break;

    case U8X8_MSG_DELAY_MILLI:
        // Wait arg_int milliseconds.
        sleep_ms(arg_int);
        break;

    case U8X8_MSG_DELAY_10MICRO:
        // Wait arg_int units of 10 microseconds.
        sleep_us(10 * arg_int);
        break;

    case U8X8_MSG_DELAY_100NANO:
        // Wait roughly 100 ns. A single nop is about the shortest delay we
        // can make, and the display timing is not that strict.
        __asm volatile("nop");
        break;

    case U8X8_MSG_GPIO_CS:
        // u8g2 wants to set the chip select line directly.
        gpio_put(OLED_CS, arg_int);
        break;

    case U8X8_MSG_GPIO_DC:
        // u8g2 wants to set the data/command line directly.
        gpio_put(OLED_DC, arg_int);
        break;

    case U8X8_MSG_GPIO_RESET:
        // u8g2 wants to set the reset line directly.
        gpio_put(OLED_RST, arg_int);
        break;

    default:
        return 0; // message not handled
    }
    return 1;
}

/* ------------------------------------------------------------------------
 * Drawing helpers
 * ------------------------------------------------------------------------ */

/*
 * printf for u8g2: format a string and draw it at (x, y).
 *
 * u8g2 has no printf of its own, only u8g2_DrawStr(). Note that y is the
 * text BASELINE (the bottom of the letters), not the top. Output longer
 * than the 64-byte buffer is truncated, never overflowed.
 */
void u8g2_printf(u8g2_t *u8g2, u8g2_uint_t x, u8g2_uint_t y, const char *fmt,
                 ...)
{
    char buf[64]; // Adjust size based on max string length
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args); // bounded, so no overflow
    va_end(args);

    u8g2_DrawStr(u8g2, x, y, buf);
}

/*
 * Convert the raw quadrature count into a position from 0 to ENC_POSITIONS-1.
 *
 * One physical click (detent) is 4 raw steps on a typical 20-detent encoder.
 * Two details matter for turning it counter-clockwise past zero:
 *   - Plain "steps / 4" rounds toward zero, which would make the detent
 *     around 0 seven steps wide. We round down (floor) instead, so every
 *     detent is exactly 4 steps wide in both directions.
 *   - C's "%" can return a negative number for negative input, so a
 *     negative result is shifted up by ENC_POSITIONS to wrap 0 -> 19.
 */

static int encoder_position(int32_t steps)
{
    int32_t detents =
        (steps >= 0) ? (steps / 4) : -((-steps + 3) / 4); // floor(steps / 4)
    int32_t pos = detents % ENC_POSITIONS;
    if (pos < 0)
        pos += ENC_POSITIONS;
    return (int)pos;
}

/*
 * Move the encoder to position p. encoder_steps counts raw steps (4 per
 * click), so position p is p * 4. Interrupts are disabled while writing
 * because the encoder handler also modifies encoder_steps.
 */
static void set_encoder_position(int p)
{
    uint32_t save = save_and_disable_interrupts();
    encoder_steps = p * 4;
    restore_interrupts(save);
}

// Draw the complete status screen: all 12 keys, the encoder switch, and the
// encoder count. Called whenever anything changes, so everything is always
// visible at once.
//
// Layout (128x64, 6x10 font):
//
//   +---------------------------------+
//   | [C ] [4 ] [6 ] | Roll:          |
//   | [8 ] [10] [12] | 1c             |
//   | [16] [20] [% ] | Sum:           |
//   | [+ ] [R ] [- ] | 0              |
//   +---------------------------------+
//
//   left  : 3 columns x 4 rows of key boxes (filled box = pressed)
//   x=66  : vertical divider
//   right : the roll text and the sum of the last roll
// static void draw_screen(const bool key_down[12], int32_t rolls, int32_t die,
//                         int result)
static void draw_screen(const bool key_down[12], char compound_roll[16],
                        char rollstring[16], int result)
{
    // u8g2 draws into a RAM framebuffer; nothing reaches the display until
    // u8g2_SendBuffer() at the end. Start each frame from a blank buffer.
    u8g2_ClearBuffer(&u8g2);
    u8g2_SetFont(&u8g2, u8g2_font_6x10_tf); // 6 px wide, 10 px tall characters
    u8g2_DrawFrame(&u8g2, 0, 0, 128, 64);   // border around the whole screen

    // ---- Left side: Keypad, 12 key boxes, 3 columns x 4 rows ------
    // Keys are numbered across each row, so key 1-3 are the top row.
    for (int i = 0; i < 12; i++)
    {
        int x = 4 + (i % 3) * 20; // 20 px pitch, 18 px wide boxes
        int y = 3 + (i / 3) * 15; // 15 px pitch, 13 px tall boxes

        /*
            Center the label in the 18 px box: one digit is 6 px wide
            (6 px margin each side), two digits are 12 px (3 px each side).
        */
        int label_x = x + (6 / strlen(keys[i]));
        int label_y = y + 10; // text baseline, near the bottom of the box

        if (key_down[i])
        {
            /*
                Pressed: solid box with the number cut out of it. White
                text on a white box would be invisible, so temporarily draw in
                the background color (0), then switch back (1).
            */
            u8g2_DrawBox(&u8g2, x, y, 18, 13);
            /* draw the number in the background color */
            u8g2_SetDrawColor(&u8g2, 0);
            u8g2_printf(&u8g2, label_x, label_y, "%s", keys[i]);
            u8g2_SetDrawColor(&u8g2, 1);
        }
        else
        {
            // Released: outline only, with a normal number inside.
            u8g2_DrawFrame(&u8g2, x, y, 18, 13);
            u8g2_printf(&u8g2, label_x, label_y, "%s", keys[i]);
        }
    }

    /* ---- Divider between Keypad and Roll ---- */
    u8g2_DrawVLine(&u8g2, 66, 3, 58); // x, y, length

    /* ---- Right side: Roll ---- */

    u8g2_printf(&u8g2, 70, 12, "Roll:");
    char roll[16];
    snprintf(roll, sizeof(roll), "%s%s", compound_roll, rollstring);
    u8g2_printf(&u8g2, 70, 24, "%s", roll);
    u8g2_printf(&u8g2, 70, 48, "Sum:");
    u8g2_printf(&u8g2, 70, 60, "%d", result);

    // Push the finished framebuffer to the display over SPI.
    u8g2_SendBuffer(&u8g2);
}

// Send all 12 colours. The order of sending selects the LED.
static void light_up_keys(PIO pio, uint sm, const bool key_down[12])
{
    for (int i = 0; i < NUM_PIXELS; i++)
        put_pixel(pio, sm, key_down[i] ? key_bright_colors[i] : key_colors[i]);
}

// Block until a complete press and release. (Not currently called.)
static void wait_for_encoder_click(void)
{
    // If the switch is already held (for example, it was down at power-up),
    // wait for it to be let go first, so only a fresh click counts.
    while (!gpio_get(ENC_SW_PIN)) // active low: 0 means pressed
        sleep_ms(10);

    // Wait for the press...
    while (gpio_get(ENC_SW_PIN))
        sleep_ms(10);

    // ...then wait for the release. The short delay afterwards lets any
    // bounce on release settle before the main loop starts reading the switch.
    while (!gpio_get(ENC_SW_PIN))
        sleep_ms(10);
    sleep_ms(10);
}

// Title, a row of die icons and the firmware version.
void splash_screen(void)
{
    // Draw test screen (splash). Drawing happens in the RAM buffer;
    // SendBuffer makes it visible.
    u8g2_ClearBuffer(&u8g2);
    u8g2_DrawFrame(&u8g2, 0, 0, 128, 64);
    u8g2_SetFont(&u8g2, u8g2_font_adventurer_tr);
    u8g2_DrawStr(&u8g2, 26, 16, "Dice-O-Pad");
    u8g2_DrawXBM(&u8g2, 4, 22, d4_outline_w, d4_outline_h, d4_outline_bits);
    u8g2_DrawXBM(&u8g2, 24, 22, d6_outline_w, d6_outline_h, d6_outline_bits);
    u8g2_DrawXBM(&u8g2, 44, 22, d8_outline_w, d8_outline_h, d8_outline_bits);
    u8g2_DrawXBM(&u8g2, 64, 22, d10_outline_w, d10_outline_h, d10_outline_bits);
    u8g2_DrawXBM(&u8g2, 84, 22, d12_outline_w, d12_outline_h, d12_outline_bits);
    u8g2_DrawXBM(&u8g2, 104, 22, d20_outline_w, d20_outline_h,
                 d20_outline_bits);
    u8g2_SetFont(&u8g2, u8g2_font_6x10_tf);
    char version_string[8];
    snprintf(version_string, sizeof(version_string), "v%s",
             PICO_PROGRAM_VERSION_STRING);
    u8g2_DrawStr(&u8g2, 4, 60, version_string);
    u8g2_SendBuffer(&u8g2);
}

/*
 * One-time hardware setup: NeoPixels, OLED (showing the splash), key and
 * encoder pins, and the encoder interrupts.
 *
 *   pio, sm  PIO block and state machine that drive the NeoPixels
 *   offset   where the ws2812 program was loaded
 */
void macropad_init(PIO pio, uint8_t sm, uint8_t offset)
{
    // Setup NeoPixels
    ws2812_program_init(pio, sm, offset, NEOPIXEL_PIN, 800000, IS_RGBW);

    // ---- Display setup ---------------------------------------------------
    // Initialize U8g2 with full 1024-byte framebuffer (_f). The Setup
    // function is specific to our display controller and size, and it wires
    // in our two callbacks above.
    u8g2_Setup_sh1106_128x64_noname_f(
        &u8g2,
        U8G2_R0, // Rotation: U8G2_R0 (normal), U8G2_R2 (180 deg)
        u8x8_byte_pico_hw_spi, u8x8_gpio_and_delay_pico);

    u8g2_InitDisplay(
        &u8g2); // Runs init sequence (display starts in sleep mode)
    u8g2_SetPowerSave(&u8g2, 0); // Wakes up display

    splash_screen();

    // Blank the buffer for later. The splash stays visible on the display
    // because we have not sent this empty buffer.
    u8g2_ClearBuffer(&u8g2);

    // Light up the keys in their own colors
    for (int i = 0; i < NUM_PIXELS; i++)
    {
        put_pixel(pio, sm, key_colors[i]);
    }

    // ---- Input pin setup -------------------------------------------------
    // Initialize 12 direct key switch pins (active-low with pull-up).
    // Pull-up holds the pin high when the key is up; pressing connects it
    // to ground, so "pressed" reads as 0.
    for (int i = 0; i < 12; i++)
    {
        gpio_init(KEY_PINS[i]);
        gpio_set_dir(KEY_PINS[i], GPIO_IN);
        gpio_pull_up(KEY_PINS[i]);
    }

    // Initialize encoder push switch (active-low with pull-up)
    gpio_init(ENC_SW_PIN);
    gpio_set_dir(ENC_SW_PIN, GPIO_IN);
    gpio_pull_up(ENC_SW_PIN);

    // Initialize rotary encoder A and B channels with pull-ups
    gpio_init(ENC_A_PIN);
    gpio_set_dir(ENC_A_PIN, GPIO_IN);
    gpio_pull_up(ENC_A_PIN);

    gpio_init(ENC_B_PIN);
    gpio_set_dir(ENC_B_PIN, GPIO_IN);
    gpio_pull_up(ENC_B_PIN);

    // Record the encoder's starting state so the first interrupt has a
    // valid "previous" value to compare against.
    prev_ab = ((gpio_get(ENC_A_PIN) ? 1u : 0u) << 1) |
              (gpio_get(ENC_B_PIN) ? 1u : 0u);

    // ---- Encoder interrupts ----------------------------------------------
    // Interrupt on both edges of A and of B. The SDK has one shared
    // callback per core, so we register it with the first call (pin A) and
    // the second call (pin B) simply enables the same callback for that pin.
    gpio_set_irq_enabled_with_callback(ENC_A_PIN,
                                       GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL,
                                       true, &encoder_irq_callback);
    gpio_set_irq_enabled(ENC_B_PIN, GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL,
                         true);
}

/* ------------------------------------------------------------------------
 * Main program
 * ------------------------------------------------------------------------ */

int main(void)
{
    stdio_init_all(); // enable USB/UART serial (printf output, if wanted)

    PIO pio = pio0;
    uint8_t sm = 0;
    uint8_t offset = pio_add_program(pio, &ws2812_program);

    macropad_init(pio, sm, offset);

    // ---- Main loop state -------------------------------------------------
    // The main loop keeps its own copy of everything shown on screen, so it
    // can tell when something changed.
    bool key_down[12] = {false}; // debounced state of each key (true = held)
    bool sw_down = false;        // debounced state of the encoder switch
    int pos = 0;                 // last encoder position (0-19) we drew
    bool dirty = true; // true = screen needs redrawing; start true to draw once
                       // at startup
    // compound_roll holds the stored first term and operator, e.g. "2d6+".
    // rollstring holds the term being chosen, e.g. "1d8".
    char compound_roll[64] = "";
    char rollstring[64] = "";
    uint8_t roll_count = 1;
    uint8_t die = 0;
    old_roll_count = roll_count;
    old_die = die;
    double result = 0;
    char expanded[128];
    // Only one extra term can be added until the next reset.
    bool compound = false;
    encoder_steps = 0;
    // Not used yet.
    bool roll_count_selected = false;

    // Let the splash screen show for a moment before the status screen replaces
    // it

    sleep_ms(3000);

    while (true)
    {
        snprintf(rollstring, sizeof(rollstring), "%d%s", roll_count,
                 die_names[die]);

        // ---- Keys ---------------------------------------------------------
        // Poll 12 keys with simple debounce. Mechanical switches bounce for
        // a few ms when pressed or released. So when a key's state differs
        // from what we recorded, wait 10 ms and read it again; only accept
        // the change if it is still different. (The wait blocks the loop
        // briefly, which is fine at this scale.)
        for (int i = 0; i < 12; i++)
        {
            bool down = !gpio_get(KEY_PINS[i]); // active low: 0 means pressed
            if (down != key_down[i])
            {
                sleep_ms(10);
                down = !gpio_get(KEY_PINS[i]);
                if (down != key_down[i])
                {
                    key_down[i] = down;
                    // The first DIE_COUNT keys select a die type.
                    if (i < DIE_COUNT)
                    {
                        die = i;
                    }
                    dirty = true;
                }
            }
        }

        // ---- Encoder push switch -----------------------------------------
        // Poll encoder push switch with debounce (same idea as the keys).
        bool sw = !gpio_get(ENC_SW_PIN);
        if (sw != sw_down)
        {
            // Wait for the press...
            while (gpio_get(ENC_SW_PIN))
                sleep_ms(10);

            // ...then wait for the release. The short delay afterwards lets any
            // bounce on release settle before the main loop starts reading the
            // switch.
            while (!gpio_get(ENC_SW_PIN))
                sleep_ms(10);
            sleep_ms(10);

            // Reset everything to the starting roll of one coin.
            strcpy(compound_roll, "");
            roll_count = 1;
            die = 0;
            encoder_steps = 0;
            set_encoder_position(0);
            result = 0;
            snprintf(rollstring, sizeof(rollstring), "%d%s", roll_count,
                     die_names[die]);
            compound = false;
            dirty = true;
        }

        // ---- Encoder rotation --------------------------------------------
        // Read quadrature count (4 raw edges per detent on 20-detent encoders).
        // The interrupt handler can change encoder_steps at any moment, so
        // briefly disable interrupts while we copy it. That guarantees we
        // get a consistent value.
        uint32_t save = save_and_disable_interrupts();
        int32_t now = encoder_steps;
        restore_interrupts(save);

        // Only redraw when the position (one click) changes, not on every
        // raw step.
        int new_pos = encoder_position(now);
        if (new_pos != pos)
        {
            pos = new_pos;
            dirty = true;
            roll_count = pos + 1;
            snprintf(rollstring, sizeof(rollstring), "%d%s", roll_count,
                     die_names[die]);
        }

        // ---- Redraw -------------------------------------------------------
        // Redraw once per pass, only if something changed. Sending the whole
        // framebuffer over SPI is the slowest thing we do, so skipping
        // unchanged frames keeps the loop responsive.
        if (dirty)
        {
            // R (index 10): evaluate the whole roll. On error result is unchanged.
            if (key_down[10])
            {
                char roll[16];
                snprintf(roll, sizeof(roll), "%s%s", compound_roll, rollstring);

                dice_status_t s =
                    dice_eval(roll, &result, expanded, sizeof(expanded));
            }
            // + (index 9) or - (index 11): store the current term.
            if (key_down[9] || key_down[11])
            {
                if (!compound)
                {
                    compound = !compound;
                    if (key_down[9])
                    {
                        snprintf(compound_roll, sizeof(compound_roll), "%d%s%c",
                                 roll_count, die_names[die], '+');
                    }
                    else if (key_down[11])
                    {
                        snprintf(compound_roll, sizeof(compound_roll), "%d%s%c",
                                 roll_count, die_names[die], '-');
                    }
                }
            }
            draw_screen(key_down, compound_roll, rollstring, result);
            light_up_keys(pio, sm, key_down);
            dirty = false;
        }

        // Short pause so the loop doesn't spin at full speed. This also sets
        // the polling rate to roughly 200 passes per second.
        sleep_ms(5);
    }
}