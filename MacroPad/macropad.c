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
 *   - Shows everything on one status screen: a box per key (filled while
 *     pressed), the encoder switch state, and the encoder count.
 *
 * Overall structure:
 *   1. Pin definitions and encoder interrupt handler
 *   2. u8g2 glue code (SPI transfer and GPIO/delay callbacks)
 *   3. Drawing helpers
 *   4. main(): setup, then a polling loop that redraws only on change
 */

#include <stdarg.h> // va_list, for our printf-style drawing helper
#include <stdio.h>  // vsnprintf()
#include "hardware/pio.h"
#include "hardware/spi.h"
#include "hardware/sync.h" // save_and_disable_interrupts(), restore_interrupts()
#include "pico/stdlib.h"
#include "u8g2.h"
#include "ws2812.pio.h"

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

// GPIO numbers for the 12 key switches, in key order (key 1 is index 0).
// Each switch connects its pin to ground when pressed.
static const uint KEY_PINS[12] = {
    1u, 2u, 3u, 4u, 5u, 6u,
    7u, 8u, 9u, 10u, 11u, 12u};

#define NEOPIXEL_PIN 19
#define NUM_PIXELS 12
#define IS_RGBW false

/*
    Color setup for the neopixels in the keys
*/

static inline uint32_t urgb_u32(uint8_t r, uint8_t g, uint8_t b)
{
    return ((uint32_t)(g) << 24) |
           ((uint32_t)(r) << 16) |
           ((uint32_t)(b) << 8);
}

/*
    Set up some standard keypress light colors
*/

#define WHITE urgb_u32(8, 8, 8)
#define OFF urgb_u32(0, 0, 0)
#define RED urgb_u32(32, 0, 0)
#define GREEN urgb_u32(0, 32, 0)
#define BLUE urgb_u32(0, 0, 32)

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
static volatile uint8_t prev_ab = 0;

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
static const int8_t QUAD_TABLE[16] = {
    0, -1, 1, 0,
    1, 0, 0, -1,
    -1, 0, 0, 1,
    0, 1, -1, 0};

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
uint8_t u8x8_byte_pico_hw_spi(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr)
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
uint8_t u8x8_gpio_and_delay_pico(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr)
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
void u8g2_printf(u8g2_t *u8g2, u8g2_uint_t x, u8g2_uint_t y, const char *fmt, ...)
{
    char buf[64]; // Adjust size based on max string length
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args); // bounded, so no overflow
    va_end(args);

    u8g2_DrawStr(u8g2, x, y, buf);
}

// Draw the complete status screen: all 12 keys, the encoder switch, and the
// encoder count. Called whenever anything changes, so everything is always
// visible at once.
//
// Layout (128x64, 6x10 font):
//
//   +-----------------------------------------+
//   | [1 ] [2 ] [3 ] |  Encoder                |
//   | [4 ] [5 ] [6 ] |  SW: down               |
//   | [7 ] [8 ] [9 ] |  Raw:-12                |
//   | [10] [11] [12] |  Det:-3                 |
//   +-----------------------------------------+
//
//   left  : 3 columns x 4 rows of key boxes (filled box = pressed)
//   x=66  : vertical divider
//   right : encoder title, switch state, raw steps, detents
static void draw_screen(const bool key_down[12], bool sw_down, int32_t steps)
{
    // u8g2 draws into a RAM framebuffer; nothing reaches the display until
    // u8g2_SendBuffer() at the end. Start each frame from a blank buffer.
    u8g2_ClearBuffer(&u8g2);
    u8g2_SetFont(&u8g2, u8g2_font_6x10_tf); // 6 px wide, 10 px tall characters
    u8g2_DrawFrame(&u8g2, 0, 0, 128, 64);   // border around the whole screen

    // ---- Left side: 12 key boxes, 3 columns x 4 rows, numbered 1..12 ------
    // Keys are numbered across each row, so key 1-3 are the top row.
    for (int i = 0; i < 12; i++)
    {
        int x = 4 + (i % 3) * 20; // 20 px pitch, 18 px wide boxes
        int y = 3 + (i / 3) * 15; // 15 px pitch, 13 px tall boxes
        // Center the label in the 18 px box: one digit is 6 px wide
        // (6 px margin each side), two digits are 12 px (3 px each side).
        int label_x = x + (i + 1 < 10 ? 6 : 3);
        int label_y = y + 10; // text baseline, near the bottom of the box

        if (key_down[i])
        {
            // Pressed: solid box with the number cut out of it. White text
            // on a white box would be invisible, so temporarily draw in the
            // background color (0), then switch back (1).
            u8g2_DrawBox(&u8g2, x, y, 18, 13);
            u8g2_SetDrawColor(&u8g2, 0); // draw the number in the background color
            u8g2_printf(&u8g2, label_x, label_y, "%d", i + 1);
            u8g2_SetDrawColor(&u8g2, 1);
        }
        else
        {
            // Released: outline only, with a normal number inside.
            u8g2_DrawFrame(&u8g2, x, y, 18, 13);
            u8g2_printf(&u8g2, label_x, label_y, "%d", i + 1);
        }
    }

    // ---- Divider between keys and encoder data -----------------------------
    u8g2_DrawVLine(&u8g2, 66, 3, 58); // x, y, length

    // ---- Right side: encoder data ------------------------------------------
    // The right panel starts at x=70 and has room for about 9 characters
    // (6 px each) before it runs into the border. A raw count with more than
    // 4 digits would be clipped.
    u8g2_DrawStr(&u8g2, 70, 12, "Encoder");

    // Encoder switch state ("down" = held).
    u8g2_printf(&u8g2, 70, 26, "SW: %s", sw_down ? "down" : "up");

    // Encoder position. One physical click (detent) produces 4 raw steps on
    // a typical 20-detent encoder, hence the division by 4. (long) casts
    // match the %ld format regardless of how int32_t is defined.
    u8g2_printf(&u8g2, 70, 42, "Raw:%ld", (long)steps);
    u8g2_printf(&u8g2, 70, 56, "Det:%ld", (long)(steps / 4));

    // Push the finished framebuffer to the display over SPI.
    u8g2_SendBuffer(&u8g2);
}

static void light_up_keys(const bool key_down[12])
{
    PIO pio = pio0;
    uint sm = 0;
    uint offset = pio_add_program(pio, &ws2812_program);
    ws2812_program_init(pio, sm, offset, NEOPIXEL_PIN, 800000, IS_RGBW);

    for (int i = 0; i < NUM_PIXELS; i++)
    {
        if (key_down[i])
        {
            put_pixel(pio, sm, GREEN);
        }
        else
        {
            put_pixel(pio, sm, WHITE);
        }
    }
}

/* ------------------------------------------------------------------------
 * Main program
 * ------------------------------------------------------------------------ */

int main(void)
{
    stdio_init_all(); // enable USB/UART serial (printf output, if wanted)

    // Setup NeoPixels

    PIO pio = pio0;
    uint sm = 0;
    uint offset = pio_add_program(pio, &ws2812_program);
    ws2812_program_init(pio, sm, offset, NEOPIXEL_PIN, 800000, IS_RGBW);

    // ---- Display setup ---------------------------------------------------
    // Initialize U8g2 with full 1024-byte framebuffer (_f). The Setup
    // function is specific to our display controller and size, and it wires
    // in our two callbacks above.
    u8g2_Setup_sh1106_128x64_noname_f(
        &u8g2,
        U8G2_R0, // Rotation: U8G2_R0 (normal), U8G2_R2 (180 deg)
        u8x8_byte_pico_hw_spi,
        u8x8_gpio_and_delay_pico);

    u8g2_InitDisplay(&u8g2);     // Runs init sequence (display starts in sleep mode)
    u8g2_SetPowerSave(&u8g2, 0); // Wakes up display

    // Draw test screen (splash). Drawing happens in the RAM buffer;
    // SendBuffer makes it visible.
    u8g2_ClearBuffer(&u8g2);
    u8g2_DrawFrame(&u8g2, 0, 0, 128, 64);
    u8g2_SetFont(&u8g2, u8g2_font_ncenB08_tr);
    u8g2_DrawStr(&u8g2, 12, 24, "MacroPad RP2040");
    u8g2_SetFont(&u8g2, u8g2_font_6x10_tf);
    u8g2_DrawStr(&u8g2, 12, 44, "U8g2 + Pico SDK OK");
    u8g2_SendBuffer(&u8g2);

    // Blank the buffer for later. The splash stays visible on the display
    // because we have not sent this empty buffer.
    u8g2_ClearBuffer(&u8g2);

    // Light up the keys
    for (int i = 0; i < NUM_PIXELS; i++)
    {
        put_pixel(pio, sm, WHITE);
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
    gpio_set_irq_enabled_with_callback(
        ENC_A_PIN,
        GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL,
        true,
        &encoder_irq_callback);
    gpio_set_irq_enabled(ENC_B_PIN, GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL, true);

    // ---- Main loop state -------------------------------------------------
    // The main loop keeps its own copy of everything shown on screen, so it
    // can tell when something changed.
    bool key_down[12] = {false}; // debounced state of each key (true = held)
    bool sw_down = false;        // debounced state of the encoder switch
    int32_t steps = 0;           // last encoder count we drew
    bool dirty = true;           // true = screen needs redrawing; start true to draw once at startup

    // Let the splash screen show for a moment before the status screen replaces it
    sleep_ms(1000);

    while (true)
    {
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
                    dirty = true;
                }
            }
        }

        // ---- Encoder push switch -----------------------------------------
        // Poll encoder push switch with debounce (same idea as the keys).
        bool sw = !gpio_get(ENC_SW_PIN);
        if (sw != sw_down)
        {
            sleep_ms(10);
            sw = !gpio_get(ENC_SW_PIN);
            if (sw != sw_down)
            {
                sw_down = sw;
                dirty = true;
            }
        }

        // ---- Encoder rotation --------------------------------------------
        // Read quadrature count (4 raw edges per detent on 20-detent encoders).
        // The interrupt handler can change encoder_steps at any moment, so
        // briefly disable interrupts while we copy it. That guarantees we
        // get a consistent value.
        uint32_t save = save_and_disable_interrupts();
        int32_t now = encoder_steps;
        restore_interrupts(save);

        if (now != steps)
        {
            steps = now;
            dirty = true;
        }

        // ---- Redraw -------------------------------------------------------
        // Redraw once per pass, only if something changed. Sending the whole
        // framebuffer over SPI is the slowest thing we do, so skipping
        // unchanged frames keeps the loop responsive.
        if (dirty)
        {
            draw_screen(key_down, sw_down, steps);
            light_up_keys(key_down);
            dirty = false;
        }

        // Short pause so the loop doesn't spin at full speed. This also sets
        // the polling rate to roughly 200 passes per second.
        sleep_ms(5);
    }
}