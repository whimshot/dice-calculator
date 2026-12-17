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

const uint16_t white = RGB(224, 224, 224);
const uint16_t mustard = RGB(225, 173, 1);            // verbose output
const uint16_t spring_bouquet = RGB(109, 206, 135);   // roll definitions
const uint16_t dusty_red = RGB(238, 75, 43);          // roll total
const uint16_t muted_bright_blue = RGB(80, 150, 235); // prompt
const uint16_t dusty_purple = RGB(130, 95, 135);      // history screen
const uint16_t mauve = RGB(224, 176, 255);

const uint8_t WIDE_SCREEN = 64;
const uint8_t NARROW_SCREEN = 40;
const uint8_t MAX_INLINE_DETAIL_LENGTH = 32;
const uint8_t SCROLL_BOTTOM = 26;

/*
    History Buffer

    Store a history of past rolls
*/
HistoryRingBuffer hb;

const char *responses[] = {"Say What!?!", "NOPE!", "Are you kidding?!",
                           "Touch Grass!", "Um, No!"};

// Structure to hold each parsed token
#define MAX_TOKENS 24
#define TOKEN_LEN 96

typedef struct
{
    char value[TOKEN_LEN];
    int is_operator;
} Token;

typedef struct
{
    const char *command;
    const char *explanation;
} Help;

static const Help help[] = {{"h, help", "This text."},
                            {"hist, history", "Past rolls."},
                            {"v, verbose", "Verbose output."},
                            {"scr, screenshot", "Take a screenshot"},
                            {"exit, quit", "Exit to loader."},
                            {"clr, clear", "Clear screen"},
                            {"", ""}};

#define PAIR_COUNT (sizeof(help) / sizeof(help[0]))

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
                if (len < TOKEN_LEN - 1)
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

void help_screen(void)
{
    lcd_scroll_up();
    for (size_t i = 0; i < PAIR_COUNT; i++)
    {
        lcd_set_foreground(white);
        lcd_putstr(0, SCROLL_BOTTOM, help[i].command);
        lcd_set_foreground(white);
        lcd_putstr(16, SCROLL_BOTTOM, help[i].explanation);
        lcd_scroll_up();
    }
    lcd_set_foreground(white);
}

void show_history(void)
{
    lcd_set_foreground(mauve);
    char line[MAX_STRING_LEN];
    for (size_t i = hb.count - 1; hrb_get(&hb, i, line, sizeof(line)); i--)
    {
        char history_line[64];
        snprintf(history_line, sizeof(history_line), "%2zu %s", i, line);
        lcd_putstr(0, SCROLL_BOTTOM, history_line);
        lcd_scroll_up();
    }
    lcd_set_foreground(white);
    lcd_scroll_up();
}

void setup_split_screen(void)
{

    // 1. Freeze top text rows and bottom text rows (in pixels)
    uint16_t top_pixels = 2 * GLYPH_HEIGHT;
    uint16_t bottom_pixels = 3 * GLYPH_HEIGHT;
    lcd_set_foreground(white);
    lcd_solid_rectangle(white, 0, 290, 319, 1);
    lcd_solid_rectangle(white, 0, 16, 319, 1);
    lcd_define_scrolling(top_pixels, bottom_pixels);

    // 2. Draw static header (row 0) and footer (MAX_ROW - 1)
    lcd_set_foreground(muted_bright_blue);
    char topbar[64];
    snprintf(topbar, sizeof(topbar), "%s", PICO_PROGRAM_NAME);
    lcd_set_bold(true);
    lcd_putstr(0, 0, topbar);
    lcd_set_bold(false);
    snprintf(topbar, sizeof(topbar), "(v%s)", PICO_PROGRAM_VERSION_STRING);
    lcd_putstr(strlen(topbar) + 1, 0, topbar);
    char bottombar[40];
    snprintf(bottombar, sizeof(bottombar), "%s", "> ");
    lcd_putstr(0, MAX_ROW - 1, bottombar);
    lcd_set_foreground(white);
}

void verbose_status(char rollstring[64], bool verbose)
{
    /*
        Show whether we are in verbose mode.
    */
    char verbose_status[64] = "";
    int status_start_column;
    lcd_erase_line(0, 19, 39); // clear out the status portion of the top bar
    if (verbose && (strcmp(rollstring, "verb") == 0))
    {
        // Gen X Easter Egg
        strcpy(verbose_status, "VERB! That's What's Happening!");
        status_start_column = 64 - strlen(verbose_status);
        lcd_set_foreground(spring_bouquet);
    }
    else if (verbose)
    {
        strcpy(verbose_status, "Verbose");
        status_start_column = 64 - strlen(verbose_status);
        lcd_set_foreground(mustard);
    }
    lcd_set_font(&font_5x10);
    lcd_putstr(status_start_column, 0, verbose_status);
    lcd_set_foreground(white);
    lcd_set_font(&font_8x10);
}

/*
    Display the results of a roll: the expression, the total, and,
    in verbose mode, the individual die results.
*/
static void display_roll_result(const RollResult *r, bool verbose,
                                bool expanded)
{
    Token roll_definitions[MAX_TOKENS];
    Token roll_results[MAX_TOKENS];
    char total_formatted[40];
    int offset = 0;
    int num_results =
        parse_dice_expression(r->detail, roll_results, MAX_TOKENS);
    int num_definitions =
        parse_dice_expression(r->rollstring, roll_definitions, MAX_TOKENS);

    snprintf(total_formatted, sizeof(total_formatted), " = %d", r->total);

    /*
        Print the original string and the result
    */
    lcd_set_foreground(spring_bouquet);
    if (num_definitions == 1)
    {
        lcd_putstr(offset, SCROLL_BOTTOM, r->rollstring);
        if (verbose)
        {
            lcd_set_foreground(mustard);

            if ((strlen(r->rollstring) + strlen(r->detail) +
                 strlen(total_formatted)) < NARROW_SCREEN)
            {
                offset = NARROW_SCREEN -
                         (strlen(r->detail) + strlen(total_formatted));
                lcd_putstr(offset, SCROLL_BOTTOM, r->detail);
            }
            // else if ((strlen(r->detail) + strlen(total_formatted)) <
            //          NARROW_SCREEN)
            // {
            //     lcd_scroll_up();
            //     offset = NARROW_SCREEN -
            //              (strlen(r->detail) + strlen(total_formatted));
            //     lcd_putstr(offset, SCROLL_BOTTOM, r->detail);
            // }
            // else if (strlen(r->detail) < NARROW_SCREEN)
            // {
            //     lcd_scroll_up();
            //     offset = NARROW_SCREEN - strlen(r->detail);
            //     lcd_putstr(offset, SCROLL_BOTTOM, r->detail);
            //     lcd_scroll_up();
            // }
            else if (strlen(r->detail) <= NARROW_SCREEN)
            {
                offset = WIDE_SCREEN -
                         (strlen(r->detail) + strlen(total_formatted) + 4);
                lcd_set_font(&font_5x10);
                lcd_putstr(offset, SCROLL_BOTTOM, r->detail);
                lcd_set_font(&font_8x10);
            }
            else if (strlen(r->detail) > NARROW_SCREEN)
            {
                lcd_scroll_up();
                offset = WIDE_SCREEN -
                         (strlen(r->detail) + strlen(total_formatted) + 4);
                lcd_set_font(&font_5x10);
                lcd_putstr(offset, SCROLL_BOTTOM, r->detail);
                lcd_set_font(&font_8x10);
            }
            if (expanded)
            {
                lcd_scroll_up();
                lcd_putstr(offset, SCROLL_BOTTOM, r->generated);
                lcd_scroll_up();
            }
        }
        lcd_set_foreground(dusty_red);
        offset = NARROW_SCREEN - strlen(total_formatted);
        lcd_putstr(offset, SCROLL_BOTTOM, total_formatted);

        lcd_scroll_up();
        offset = 0;
    }
    else
    {
        char roll[64];
        char detail[64];
        memset(roll, 0, sizeof(roll));
        memset(detail, 0, sizeof(detail));
        for (int i = 0; i < num_definitions; i += 2)
        {
            lcd_set_foreground(spring_bouquet);

            if (i > 0)
            {
                snprintf(roll, sizeof(roll), "%s %s",
                         roll_definitions[i - 1].value,
                         roll_definitions[i].value);
                lcd_putstr(0, SCROLL_BOTTOM, roll);
                if (strlen(roll) >= 8)
                {
                    lcd_scroll_up();
                }
                if (verbose)
                {
                    lcd_set_foreground(mustard);
                    snprintf(detail, sizeof(detail), "%s %s",
                             roll_results[i - 1].value, roll_results[i].value);
                    if (strlen(detail) > MAX_INLINE_DETAIL_LENGTH)
                    {
                        lcd_set_font(&font_5x10);
                        offset = WIDE_SCREEN - strlen(detail);
                    }
                    else
                    {
                        lcd_set_font(&font_8x10);
                        offset = NARROW_SCREEN - strlen(detail);
                    }
                    if (expanded)
                    {
                        lcd_putstr(offset, SCROLL_BOTTOM, r->generated);
                        lcd_scroll_up();
                    }
                    lcd_putstr(offset, SCROLL_BOTTOM, detail);
                    lcd_set_font(&font_8x10);
                }
                if (i == num_definitions - 1) // last definition
                {
                    lcd_scroll_up();
                    offset = NARROW_SCREEN - strlen(total_formatted);
                    lcd_set_foreground(dusty_red);
                    lcd_putstr(offset, SCROLL_BOTTOM, total_formatted);
                }
                lcd_scroll_up();
            }
            else
            {
                snprintf(roll, sizeof(roll), "  %s", roll_definitions[i].value);
                lcd_putstr(0, SCROLL_BOTTOM, roll);
                if (verbose)
                {
                    lcd_set_foreground(mustard);
                    snprintf(detail, sizeof(detail), "%s",
                             roll_results[i].value);
                    if (strlen(detail) > MAX_INLINE_DETAIL_LENGTH)
                    {
                        lcd_set_font(&font_5x10);
                        offset = WIDE_SCREEN - strlen(detail);
                    }
                    else
                    {
                        lcd_set_font(&font_8x10);
                        offset = NARROW_SCREEN - strlen(detail);
                    }
                    if (expanded)
                    {
                        lcd_putstr(offset, SCROLL_BOTTOM, r->generated);
                        lcd_scroll_up();
                    }
                    lcd_putstr(offset, SCROLL_BOTTOM, detail);
                    lcd_set_font(&font_8x10);
                }
                lcd_scroll_up();
            }
            memset(roll, 0, sizeof(roll));
        }
    }
    lcd_set_foreground(white);
}

int main()
{
    picocalc_init();
    lcd_enable_cursor(false);
    sb_write_keyboard_backlight(255);
    sb_write_lcd_backlight(255);
    setup_split_screen();

    int SCROLL_BOTTOM = 26;
    bool expanded = false;
    bool verbose = false;
    char rollstring[64];

    hrb_init(&hb);
    hrb_push(&hb, "2d2 + 4d4 + 6d6 + 8d8 + 10d10");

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
            else if (strcmp(rollstring, "expanded") == 0)
            {
                // expanded turns verbose on/off as well
                expanded = !expanded;
                if (!verbose)
                {
                    verbose = !verbose;
                }
                continue;
            }
            else if (strcmp(rollstring, "bye") == 0 ||
                     strcmp(rollstring, "exit") == 0 ||
                     strcmp(rollstring, "quit") == 0)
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
                     strcmp(rollstring, "v") == 0)
            {
                verbose = !verbose;
                verbose_status(rollstring, verbose);
                continue;
            }
            else if (strcmp(rollstring, "history") == 0 ||
                     strcmp(rollstring, "hist") == 0)
            {
                show_history();
                continue;
            }
            else if (strcmp(rollstring, "help") == 0 ||
                     strcmp(rollstring, "h") == 0)
            {
                help_screen();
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

                display_roll_result(&r, verbose, expanded);

                memset(rollstring, 0, sizeof(rollstring));
                lcd_erase_line(MAX_ROW - 1, 1, 40);
            }
            else
            {
                lcd_set_foreground(spring_bouquet);
                lcd_putstr(0, SCROLL_BOTTOM, rollstring);
                char response[40];
                int selection =
                    get_rand_32() % (sizeof(responses) / sizeof(responses[0]));
                snprintf(response, sizeof(response), "%s",
                         responses[selection]);
                int offset = 40 - strlen(response);
                lcd_set_foreground(dusty_red);
                lcd_putstr(offset, SCROLL_BOTTOM, response);
                lcd_scroll_up();
                lcd_set_foreground(white);
            }
            lcd_scroll_up();
            lcd_erase_line(MAX_ROW - 1, 1, 39);
        }
    }
}