#include <ctype.h>  // isalnum()
#include <stdio.h>  // printf(), vsnprintf()
#include <string.h> // fgets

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

#include "PicoCalc/history.h"
#include "dice.h" // DieType, RollResult, MAX_DICE, DETAIL_LEN, roll()
#include "read_line.h"

volatile bool user_interrupt = false;

uint16_t white = RGB(224, 224, 224);
uint16_t mustard = RGB(225, 173, 1);
uint16_t spring_bouquet = RGB(109, 206, 135);
uint16_t dusty_red = RGB(238, 75, 43);
uint16_t muted_bright_blue = RGB(80, 150, 235);
uint16_t dusty_purple = RGB(130, 95, 135);

bool VERBOSE_OUTPUT = false;

/*
    History Buffer

    Store a history of past rolls
*/

HistoryRingBuffer hb;

const char *responses[] = {"Say What!?!", "NOPE!", "Are you kidding?!",
                           "Touch Grass!", "Um, No?"};

// Structure to hold each parsed token
typedef struct
{
    char value[128];
    int is_operator; // 1 for '+' or '-', 0 for dice/numbers
} Token;

int parse_dice_expression(const char *expr, Token *tokens, int max_tokens)
{
    int count = 0;
    const char *p = expr;

    while (*p != '\0' && count < max_tokens)
    {
        // 1. Skip any whitespace
        if (isspace((unsigned char)*p))
        {
            p++;
            continue;
        }

        // 2. Check for operators (+ or -)
        if (*p == '+' || *p == '-')
        {
            tokens[count].value[0] = *p;
            tokens[count].value[1] = '\0';
            tokens[count].is_operator = 1;
            count++;
            p++;
        }
        // 3. Otherwise, read a dice specification (e.g., "4d3") or flat
        // modifier (e.g., "5")
        else if (isalnum((unsigned char)*p))
        {
            int len = 0;
            // Read until we hit whitespace, an operator, or the end of the
            // string
            while (*p != '\0' && !isspace((unsigned char)*p) && *p != '+' &&
                   *p != '-')
            {
                if (len < 128)
                {
                    tokens[count].value[len++] = *p;
                }
                p++;
            }
            tokens[count].value[len] = '\0';
            tokens[count].is_operator = 0;
            count++;
        }
        // 4. Skip unexpected characters
        else
        {
            p++;
        }
    }

    return count;
}

void setup_split_screen(void)
{

    // 1. Freeze top 1 text row and bottom 1 text row (in pixels)
    uint16_t top_pixels = 2 * GLYPH_HEIGHT;
    uint16_t bottom_pixels = 3 * GLYPH_HEIGHT;
    lcd_set_foreground(white);
    lcd_solid_rectangle(white, 0, 290, 319, 1);
    lcd_solid_rectangle(white, 0, 16, 319, 1);
    lcd_define_scrolling(top_pixels, bottom_pixels);

    // 2. Draw static header (row 0) and footer (MAX_ROW)
    char topbar[64];
    snprintf(topbar, sizeof(topbar), "%s (v%s)", PICO_PROGRAM_NAME,
             PICO_PROGRAM_VERSION_STRING);
    lcd_putstr(0, 0, topbar);
    char bottombar[40];
    snprintf(bottombar, sizeof(bottombar), "%s", "> ");
    lcd_set_foreground(muted_bright_blue);
    lcd_putstr(0, MAX_ROW - 1, bottombar);
    lcd_set_foreground(white);
}

int main()
{
    picocalc_init();
    lcd_enable_cursor(false);
    sb_write_keyboard_backlight(255);
    sb_write_lcd_backlight(255);
    setup_split_screen();
    int bottom_scroll_row = 26;

    char rollstring[64];

    hrb_init(&hb);

    while (true)
    {
        memset(rollstring, 0, sizeof(rollstring));

        lcd_erase_line(MAX_ROW - 1, 1, 39);
        lcd_erase_line(MAX_ROW - 1, 3, 39);

        if (read_line(rollstring, sizeof(rollstring), &hb))
        {
            if (strcmp(rollstring, "bootsel") == 0 ||
                strcmp(rollstring, "bs") == 0)
            {
                // reboot into BOOTSEL mode
                reset_usb_boot(0, 0);
            }
            else if (strcmp(rollstring, "bye") == 0 ||
                     strcmp(rollstring, "exit") == 0 ||
                     strcmp(rollstring, "quit") == 0 ||
                     strcmp(rollstring, "loader") == 0)
            {
                // leave your loop / quit
                picocalc_shell_exit();
            }
            else if (strcmp(rollstring, "screenshot") == 0 ||
                     strcmp(rollstring, "scr") == 0)
            {
                /*
                    Clear out the command line before taking
                    the screenshot.
                */
                lcd_erase_line(MAX_ROW - 1, 1, 39);
                char *saved;
                lcd_screenshot(PICO_PROGRAM_NAME, saved, sizeof(saved));
                continue;
            }
            else if (strcmp(rollstring, "clr") == 0 ||
                     strcmp(rollstring, "cls") == 0 ||
                     strcmp(rollstring, "clear") == 0)
            {
                lcd_scroll_clear();
                continue;
            }
            else if (strcmp(rollstring, "verbose") == 0 ||
                     strcmp(rollstring, "verb") == 0 ||
                     strcmp(rollstring, "ver") == 0 ||
                     strcmp(rollstring, "vrb") == 0 ||
                     strcmp(rollstring, "v") == 0)
            {
                /*
                    Turn verbose output on and off. Show or don't show
                    the individual rolls for each die.
                */
                VERBOSE_OUTPUT = !VERBOSE_OUTPUT;
                char verbose_status[64] = "";
                int status_start_column;
                lcd_erase_line(
                    0, 19, 39); // clear out the status portion of the top bar
                if (VERBOSE_OUTPUT && (strcmp(rollstring, "verb") == 0 ||
                                       strcmp(rollstring, "vrb") == 0))
                {
                    /*
                        Gen X Easter Egg
                    */
                    strcpy(verbose_status, "VERB! That's What's Happening!");
                    status_start_column = 64 - strlen(verbose_status);
                    lcd_set_font(&font_5x10);
                    lcd_set_foreground(spring_bouquet);
                    lcd_putstr(status_start_column, 0, verbose_status);
                    lcd_set_foreground(white);
                    lcd_set_font(&font_8x10);
                }
                else if (VERBOSE_OUTPUT)
                {
                    strcpy(verbose_status, "Verbose");
                    status_start_column = 64 - strlen(verbose_status);

                    lcd_set_font(&font_5x10);
                    lcd_set_foreground(mustard);
                    lcd_putstr(56, 0, verbose_status);
                    lcd_set_foreground(white);
                    lcd_set_font(&font_8x10);
                }
                continue;
            }
            else if (strcmp(rollstring, "history") == 0 ||
                     strcmp(rollstring, "hist") == 0 ||
                     strcmp(rollstring, "h") == 0)
            {
                lcd_set_foreground(dusty_purple);
                char line[MAX_STRING_LEN];
                for (size_t i = hb.count - 1;
                     hrb_get(&hb, i, line, sizeof(line)); i--)
                {
                    char history_line[64];
                    snprintf(history_line, sizeof(history_line), "%2zu %s", i,
                             line);
                    lcd_putstr(1, bottom_scroll_row, history_line);
                    lcd_scroll_up();
                }
                lcd_set_foreground(white);
                continue;
            }

            RollResult r;

            if (roll(rollstring, &r))
            {
                // Skip empty lines, and skip repeats of the most recent entry.
                char newest[MAX_STRING_LEN];
                bool is_repeat = hrb_get(&hb, 0, newest, sizeof(newest)) &&
                                 strcmp(newest, rollstring) == 0;

                if (rollstring[0] != '\0' && !is_repeat)
                    hrb_push(&hb, rollstring);

                char total[40];
                char total_formatted[40];
                Token roll_definitions[20];
                Token roll_results[20];
                int num_results =
                    parse_dice_expression(r.detail, roll_results, 64);

                int num_definitions =
                    parse_dice_expression(r.rollstring, roll_definitions, 64);

                snprintf(total_formatted, sizeof(total_formatted), "= %-5d",
                         r.total);
                /*
                    Print the original string
                */
                lcd_set_foreground(spring_bouquet);
                if (strlen(r.rollstring) < 16 && !VERBOSE_OUTPUT)
                {
                    char roll_formatted[40];
                    snprintf(roll_formatted, sizeof(roll_formatted), "%-16s",
                             r.rollstring);
                    lcd_putstr(1, bottom_scroll_row, roll_formatted);
                    lcd_set_foreground(dusty_red);
                    lcd_putstr(34, bottom_scroll_row, total_formatted);
                    lcd_scroll_up();
                }
                else if (strlen(r.rollstring) < 16 && VERBOSE_OUTPUT)
                {
                    char roll_formatted[40];
                    snprintf(roll_formatted, sizeof(roll_formatted), "%-38s",
                             r.rollstring);
                    lcd_putstr(1, bottom_scroll_row, roll_formatted);
                    lcd_scroll_up();
                }
                else
                {
                    char operator_string[8];
                    char token_string[64];
                    memset(operator_string, 0, sizeof(operator_string));
                    for (int i = 0; i < num_definitions; i += 2)
                    {
                        if (i > 0)
                        {
                            snprintf(token_string, sizeof(token_string),
                                     "%s %-5s", roll_definitions[i - 1].value,
                                     roll_definitions[i].value);
                            lcd_putstr(0, bottom_scroll_row, token_string);
                            if (i == num_definitions - 1 &&
                                !VERBOSE_OUTPUT) // last roll definitions
                            {
                                lcd_set_foreground(dusty_red);
                                lcd_putstr(34, bottom_scroll_row,
                                           total_formatted);
                            }
                            lcd_scroll_up();
                            memset(token_string, 0, sizeof(token_string));
                            memset(operator_string, 0, sizeof(operator_string));
                        }
                        else
                        {
                            snprintf(token_string, sizeof(token_string),
                                     "%-1s %-5s", "",
                                     roll_definitions[i].value);
                            lcd_putstr(0, bottom_scroll_row, token_string);
                            lcd_scroll_up();
                            memset(token_string, 0, sizeof(token_string));
                            memset(operator_string, 0, sizeof(operator_string));
                        }
                    }
                }
                /*
                    Print out the individual rolls
                */
                if (VERBOSE_OUTPUT)
                {
                    lcd_set_foreground(mustard);
                    char operator_string[8];
                    char token_string[64];
                    char token_final[64];
                    int start_column = 0;

                    memset(operator_string, 0, sizeof(operator_string));
                    for (int i = 0; i < num_results; i++)
                    {
                        lcd_set_foreground(mustard);
                        if (roll_results[i].is_operator)
                        {
                            strcpy(operator_string, roll_results[i].value);
                        }
                        else if (i > 0)
                        {
                            snprintf(token_string, sizeof(token_string),
                                     "%s %s", operator_string,
                                     roll_results[i].value);
                            if (strlen(token_string) > 38)
                            {
                                snprintf(token_final, sizeof(token_final),
                                         "%63s", token_string);
                                lcd_set_font(&font_5x10);
                            }
                            else
                            {
                                snprintf(token_final, sizeof(token_final),
                                         "%*s", strlen(token_string), token_string);
                                start_column = 40 - strlen(token_string);
                                lcd_set_font(&font_8x10);
                            }
                            lcd_putstr(start_column, bottom_scroll_row, token_final);
                            lcd_scroll_up();
                            lcd_set_font(&font_8x10);
                            memset(token_string, 0, sizeof(token_string));
                            memset(token_final, 0, sizeof(token_final));
                            memset(operator_string, 0, sizeof(operator_string));
                        }
                        else
                        {
                            if (strlen(roll_results[i].value) > 38)
                            {
                                snprintf(token_string, sizeof(token_final),
                                         "%63s", roll_results[i].value);
                                lcd_set_font(&font_5x10);
                            }
                            else
                            {
                                snprintf(token_string, sizeof(token_final),
                                         "%39s", roll_results[i].value);
                                lcd_set_font(&font_8x10);
                            }
                            lcd_putstr(0, bottom_scroll_row, token_string);
                            lcd_scroll_up();
                            lcd_set_font(&font_8x10);
                            memset(token_string, 0, sizeof(token_string));
                            memset(operator_string, 0, sizeof(operator_string));
                        }
                    }
                    lcd_set_foreground(dusty_red);
                    lcd_putstr(34, bottom_scroll_row, total_formatted);
                    lcd_scroll_up();
                }
                lcd_set_foreground(white);
                memset(rollstring, 0, sizeof(rollstring));
                lcd_erase_line(MAX_ROW - 1, 1, 40);
            }
            else
            {
                lcd_set_foreground(spring_bouquet);
                lcd_putstr(1, bottom_scroll_row, rollstring);
                lcd_scroll_up();
                char response[40];
                int selection =
                    get_rand_32() % (sizeof(responses) / sizeof(responses[0]));
                snprintf(response, sizeof(response), "%39s",
                         responses[selection]);
                lcd_set_foreground(mustard);
                lcd_putstr(0, bottom_scroll_row, response);
                lcd_scroll_up();
                lcd_set_foreground(white);
            }
            lcd_scroll_up();
            lcd_erase_line(MAX_ROW - 1, 1, 39);
        }
    }
}