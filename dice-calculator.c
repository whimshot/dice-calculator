#include <stdio.h>  // printf(), vsnprintf()
#include <string.h> // fgets
#include <ctype.h>  // isalnum()

#include "pico/rand.h"   // get_rand_32(): hardware-seeded random numbers
#include "pico/stdlib.h" // stdio_init_all(), sleep_ms()
#include "pico/bootrom.h"

#include "drivers/picocalc.h"
#include "drivers/lcd.h"
#include "drivers/font.h"
#include "drivers/keyboard.h"
#include "drivers/southbridge.h"

#include "third_party/picocalc-shell/picocalc_shell.h"

#include "dice.h" // DieType, RollResult, MAX_DICE, DETAIL_LEN, roll()
#include "read_line.h"

volatile bool user_interrupt = false;

/* ------------------------------------------------------------------------
 * Demo
 * ------------------------------------------------------------------------ */

#include "pico/stdlib.h"
#include "lcd.h"
#include "font.h"

uint16_t white = RGB(255, 255, 255);
uint16_t mustard = RGB(225, 173, 1);
uint16_t spring_bouquet = RGB(109, 206, 135);

void setup_split_screen(void)
{

    // 1. Freeze top 1 text row and bottom 1 text row (in pixels)
    uint16_t top_pixels = 2 * GLYPH_HEIGHT;
    uint16_t bottom_pixels = 3 * GLYPH_HEIGHT;
    lcd_solid_rectangle(white, 0, 290, 319, 1);

    lcd_define_scrolling(top_pixels, bottom_pixels);

    // 2. Draw static header (row 0) and footer (MAX_ROW)
    char topbar[40];
    snprintf(topbar, sizeof(topbar), "%39s", "Simple Dice Roll Calculator");
    lcd_set_underscore(true);
    lcd_set_bold(true);
    lcd_putstr(0, 0, topbar);
    lcd_set_underscore(false);
    char bottombar[40];
    snprintf(bottombar, sizeof(bottombar), "%-39s", ">");
    lcd_putstr(0, 31, bottombar);
    lcd_set_bold(false);
}

int main()
{
    picocalc_init();
    stdio_init_all(); // bring up USB/UART serial so printf works

    lcd_enable_cursor(false);
    // lcd_move_cursor(1, MAX_ROW);
    sb_write_keyboard_backlight(255);
    sb_write_lcd_backlight(255);
    setup_split_screen();
    int bottom_scroll_row = 26;

    char rollstring[64];

    while (true)
    {
        memset(rollstring, 0, sizeof(rollstring));

        lcd_erase_line(MAX_ROW, 1, 39);
        if (read_line(rollstring, sizeof(rollstring)))
        {
            if (strcmp(rollstring, "bootsel") == 0)
            {
                // reboot into BOOTSEL mode
                reset_usb_boot(0, 0);
            }
            else if (strcmp(rollstring, "exit") == 0)
            {
                // leave your loop / quit
                picocalc_shell_exit();
            }

            RollResult r;
            int die_index = get_rand_32() % DIE_COUNT;
            int sides = die_sides[die_index];
            int rolls = get_rand_32() % (DIE_COUNT / 2);

            rolls = (rolls < 1) ? 1 : rolls;

            char random_roll[64];
            snprintf(random_roll, sizeof(random_roll), "%dd%d", rolls, sides);
            // lcd_scroll_up();
            // if (strcmp(rollstring, "bootsel"))
            // {
            //     reset_usb_boot(0, 0);
            // }
            if (roll(rollstring, &r))
            {
                char detail_formatted[40];
                char total[40];
                char total_formatted[40];
                char roll_formatted[40];

                snprintf(roll_formatted, sizeof(roll_formatted), "%-39s", r.rollstring);
                snprintf(detail_formatted, sizeof(detail_formatted), "%39s", r.detail);
                snprintf(total, sizeof(total), "= %d", r.total);
                snprintf(total_formatted, sizeof(total_formatted), "%39s", total);

                lcd_set_foreground(spring_bouquet);
                lcd_putstr(1, bottom_scroll_row, roll_formatted);
                lcd_scroll_up();
                lcd_set_foreground(mustard);
                lcd_putstr(0, bottom_scroll_row, detail_formatted);
                lcd_scroll_up();
                lcd_putstr(0, bottom_scroll_row, total_formatted);
                lcd_scroll_up();
                lcd_set_foreground(white);
                memset(rollstring, 0, sizeof(rollstring));
                lcd_erase_line(MAX_ROW, 1, 39);
            }
            else
            {
                lcd_set_foreground(spring_bouquet);
                lcd_putstr(1, bottom_scroll_row, rollstring);
                lcd_scroll_up();
            }
            lcd_erase_line(MAX_ROW, 1, 39);
        }
    }
}