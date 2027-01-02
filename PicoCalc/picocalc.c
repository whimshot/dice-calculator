/*
    picocalc.c

    PicoCalc dice roller: user interface

    This file is the front end for a dice-notation roller running on the
    ClockworkPi PicoCalc. It reads a line of text from the keyboard, either
    handles it as a typed command (verb, bootsel) or hands it to dice_eval()
    in dice_expr.c to be evaluated as a dice expression such as
    "2d6 + 4", and then draws the result on the 320x320 LCD.

    Screen layout (see setup_split_screen()):
        rows 0-1        frozen header: program name, version, "Verbose" flag
        rows 2..N-4     scrolling output area (new lines are drawn at
                        SCROLL_BOTTOM, then the region is scrolled up)
        last 3 rows     frozen footer containing the "> " input prompt
*/

#include <ctype.h> // isalnum()
#include <stdint.h>
#include <stdio.h>  // printf(), vsnprintf()
#include <string.h> // fgets

/* pico SDK */
#include "hardware/structs/watchdog.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/rand.h"   // get_rand_32(): hardware-seeded random numbers
#include "pico/stdlib.h" // stdio_init_all(), sleep_ms()

/* PicoCalc UI */
#include "PicoCalc/history.h"
#include "PicoCalc/picocalc.h"
#include "PicoCalc/read_line.h"

/* picocalc-extras */
#include "screenshot/lcdshot.h"

/* picocalc-text-starter */
#include "drivers/font.h"
#include "drivers/keyboard.h"
#include "drivers/lcd.h"
#include "drivers/picocalc.h"
#include "drivers/southbridge.h"

/* DiceCalc */
#include "detail.h"
#include "detail_table.h"
#include "dice_expr.h"

/*
    Values the PicoCalc bootloader looks for in the watchdog scratch
    registers, which survive a reboot.
*/
#define PICOCALC_BL_MAGIC 0xe98cc638
#define BOOT_SD 1

// Leave a "boot from SD" request in the scratch registers, then reboot.
void exit_to_picocalc_menu(void)
{
    watchdog_hw->scratch[1] = BOOT_SD;
    watchdog_hw->scratch[2] = 0;
    watchdog_hw->scratch[0] = PICOCALC_BL_MAGIC;

    // Trigger an immediate watchdog reset
    watchdog_reboot(0, 0, 0);
    while (1)
    {
        tight_loop_contents();
    }
}

/*
    Flag shared with the keyboard/line-reading code. It is volatile because it
    may be set from an interrupt or from another driver's context. It is not
    used directly in this file.
*/
volatile bool user_interrupt = false;

/*
    Color palette. RGB() packs 8-bit red/green/blue values into the 16-bit
    (RGB565) pixel format the LCD uses. The trailing comments say where each
    color is used.
*/
const uint16_t white = RGB(224, 224, 224);
const uint16_t black = RGB(0, 0, 0);
const uint16_t mustard = RGB(225, 173, 1);            // verbose output
const uint16_t spring_bouquet = RGB(109, 206, 135);   // roll definitions
const uint16_t dusty_red = RGB(238, 75, 43);          // roll total
const uint16_t muted_bright_blue = RGB(80, 150, 235); // prompt
const uint16_t dusty_purple = RGB(130, 95, 135);      // history screen
const uint16_t mauve = RGB(224, 176, 255);            // history entries
const uint16_t light_grey = RGB(200, 200, 200);
const uint16_t dark_grey = RGB(32, 32, 32);

/*
    Layout constants, all measured in character cells:

    WIDE_SCREEN                 columns available with the small 5x10 font
    NARROW_SCREEN               columns available with the normal 8x10 font
    MAX_INLINE_DETAIL_LENGTH    longest verbose detail string that is still
                                drawn in the normal font on a multi-term roll
    SCROLL_BOTTOM               the text row where new output is drawn before
                                the scrolling region is scrolled up
*/
const uint8_t WIDE_SCREEN = 64;
const uint8_t NARROW_SCREEN = 40;
const uint8_t MAX_INLINE_DETAIL_LENGTH = 32;
const uint8_t SCROLL_BOTTOM = 26;
const uint8_t SCROLL_TOP = 2;
const uint8_t INPUT_START_COLUMN = 2;

/*
    History Buffer

    Store a history of past rolls. This is a ring buffer, so once it is full
    the oldest entry is overwritten by the newest one. Index 0 is always the
    most recent entry.
*/
HistoryRingBuffer hb;

/*
    Sassy replies shown when the input is not a command and not a valid dice
    expression. One is picked at random.
*/
const char *responses[] = {"Say What!?!", "NOPE!", "Are you kidding?!",
                           "Touch Grass!", "Um, No!"};

/*
    Token storage for splitting a dice expression into pieces.

    MAX_TOKENS  most tokens parse_dice_expression() will produce
    TOKEN_LEN   size of each token's text buffer, including the terminator
*/
#define MAX_TOKENS 64
#define TOKEN_LEN 128

/*
    One piece of a dice expression: either an operator ("+" or "-") or an
    operand such as "4d6" or "5".
*/
// (The first typedef below is the one in use.)
typedef struct
{
    char value[TOKEN_LEN];
    int is_operator; // 1 for "+" / "-", 0 for a dice spec or flat modifier
} Token;

// Same layout as Token; currently unused.
typedef struct
{
    char value[TOKEN_LEN];
    int is_operator; // 1 for "+" / "-", 0 for a dice spec or flat modifier
} EquationParts;

/*
    Split a dice expression into tokens.

    For "2d6 + 4 - 1d4" this produces:
        "2d6" "+" "4" "-" "1d4"
    so operands land on even indices and operators on odd indices.

    expr        the expression text (NUL terminated)
    tokens      caller-supplied array that receives the tokens
    max_tokens  capacity of the tokens array

    Returns the number of tokens written. Parsing stops early if the array
    fills up. Characters that are neither whitespace, operators, nor
    alphanumeric are silently skipped.
*/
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
        if (*p == '+' || *p == '-' || *p == '*' || *p == '/')
        {
            // An operator is a one-character token.
            tokens[count].value[0] = *p;
            tokens[count].value[1] = '\0';
            tokens[count].is_operator = 1;
            count++;
            p++;
        }
        /*
            3. Otherwise, read a dice specification (e.g., "4d3") or flat
            modifier (e.g., "5")
        */
        else if (!isspace((unsigned char)*p))
        {
            int len = 0;
            /*
                Read until we hit whitespace, an operator, or the end of the
                string
            */
            while (*p != '\0' && !isspace((unsigned char)*p) && *p != '+' &&
                   *p != '-' && *p != '*' && *p != '/')
            {
                /*
                    Copy only while there is room, leaving space for the NUL.
                    Anything longer than TOKEN_LEN - 1 is consumed but dropped.
                */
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

/*
    Set up the fixed parts of the screen: the header at the top, the footer
    with the prompt at the bottom, and the scrolling region in between.
*/
void setup_split_screen(void)
{

    // 1. Freeze top text rows and bottom text rows (in pixels)
    uint16_t top_pixels = 2 * GLYPH_HEIGHT;
    uint16_t bottom_pixels = 4 * GLYPH_HEIGHT;
    lcd_set_foreground(white);
    /*
        Horizontal rules: one under the header (y = top_pixels)
        and one above the prompt area (y = SCREEN_HEIGHT - bottom_pixels),
        each full width and 1 pixel tall.
    */
    uint8_t top_rule = top_pixels - 10;
    lcd_solid_rectangle(white, 0, top_rule, 319, 1);
    uint16_t bottom_rule = SCREEN_HEIGHT - bottom_pixels;
    lcd_solid_rectangle(white, 0, bottom_rule, SCREEN_WIDTH, 1);
    /*
        Everything between the frozen regions scrolls; the top and bottom
        bands stay put.
    */
    lcd_define_scrolling(top_pixels, bottom_pixels);

    // 2. Draw static header (row 0) and footer (INPUT_ROW)
    lcd_set_foreground(muted_bright_blue);
    char topbar[64];
    // Program name in bold, followed by the version in the normal weight.
    snprintf(topbar, sizeof(topbar), "%s", PICO_PROGRAM_NAME);
    lcd_set_bold(true);
    lcd_putstr(0, 0, topbar);
    /*
        Place the version just after the name. strlen(topbar) is the length of
        the version text, which is an approximation of the name's width that
        works as long as the two are of similar length.
    */
    lcd_set_bold(false);
    snprintf(topbar, sizeof(topbar), "(v%s)", PICO_PROGRAM_VERSION_STRING);
    lcd_putstr(strlen(topbar) + 1, 0, topbar);
    // The input prompt at the bottom.
    char bottombar[40];
    snprintf(bottombar, sizeof(bottombar), "%s", "> ");
    lcd_putstr(0, INPUT_ROW, bottombar);
    lcd_set_foreground(spring_bouquet);
    lcd_set_background(dark_grey);
    lcd_solid_rectangle(dark_grey, 0, 300, 320, 20);
    char fkey_bar[64];
    lcd_set_font(&font_5x10);
    snprintf(fkey_bar, sizeof(fkey_bar), " %-7s | %-13s | %-12s | %-10s | %-7s",
             "F1 HELP", "F2 DICE TERMS", "F3 FUNCTIONS", "F4 HISTORY",
             "F5 QUIT");
    lcd_putstr(0, MAX_ROW - 1, fkey_bar);
    snprintf(fkey_bar, sizeof(fkey_bar), " %-7s | %-13s | %-12s | %-10s | %-7s",
             "F6", "F7 SCREENSHOT", "F8 CLEAR", "F9 VERBOSE", "F10");
    lcd_putstr(0, MAX_ROW, fkey_bar);
    lcd_set_font(&font_8x10);
    lcd_set_background(black);
    lcd_set_foreground(white);
}

/*
    Update the status area on the right side of the header bar.

    rollstring  the command the user just typed; used only to detect the
                "verb" easter egg
    verbose     whether verbose mode is currently on

    The area is cleared first, so turning verbose off leaves it blank. When
    verbose is on, a label is drawn right-aligned in the small font.
*/
void status_bar(char status[64], bool verbose)
{
    /*
        Show whether we are in verbose mode.
    */
    char status_bar[64] = "";
    int status_start_column = 0;
    lcd_erase_line(0, 19, 40); // clear out the status portion of the top bar
    if (verbose && (strcmp(status, "verb") == 0))
    {
        // Gen X Easter Egg
        strcpy(status_bar, "That's What's Happening!");
        // Right-align: the small font gives 64 columns across the screen.
        status_start_column = 64 - strlen(status_bar);
        lcd_set_foreground(spring_bouquet);
    }
    else if (verbose)
    {
        strcpy(status_bar, "Verbose");
        status_start_column = 64 - strlen(status_bar);
        lcd_set_foreground(mustard);
    }
    // The header uses the small 5x10 font so the label fits beside the title.
    lcd_set_font(&font_5x10);
    lcd_putstr(status_start_column, 0, status_bar);
    lcd_set_foreground(white);
    // Restore the normal font for everything else.
    lcd_set_font(&font_8x10);
}

/*
    Draw one successful roll.

    rollstring  what the user typed, e.g. "2d6+4"
    result      the evaluated total
    expanded    the same expression with each dice term replaced by its
                result, e.g. "(7)+4"
    verbose     whether to show the expanded text too

    If everything fits on one row it is drawn that way: the expression on the
    left, expanded text (verbose) and total on the right. Otherwise there is
    one row per operand, each prefixed by its operator, then the total.
*/
static void display(char rollstring[128], double result, char expanded[128],
                    bool verbose, detail_table *dt)
{
    Token roll_parts[MAX_TOKENS];     // tokens parsed from the expression
    Token expanded_parts[MAX_TOKENS]; // per-term results (see NOTE below)
    char total[40];                   // the total as text, e.g. " = 14"
    uint8_t offset = 0;
    /*
        NOTE: expanded_parts is not the same as roll_parts. For example, if
        the user typed "2d6 + 4" and rolled a 3 and a 5, then roll_parts[0]
        is "2d6" and expanded_parts[0] is "(3+5)". The operator "+" is in
        roll_parts[1] but not in expanded_parts.
    */
    int num_expanded_parts =
        parse_dice_expression(expanded, expanded_parts, MAX_TOKENS);
    /*
        The number of tokens in roll_parts and expanded_parts is the same,
        but the contents differ: roll_parts contains the original text
        (e.g., "2d6") while expanded_parts contains the rolled results
        (e.g., "(3+5)").
    */
    int num_roll_parts =
        parse_dice_expression(rollstring, roll_parts, MAX_TOKENS);
    // Show whole numbers without a decimal point.
    if (result - (int)result == 0)
        snprintf(total, sizeof(total), "= %d", (int)result); // whole number
    else
        snprintf(total, sizeof(total), "= %g", result); // fractional number

    // ---- Short form: a single row ----
    if ((strlen(rollstring) + strlen(expanded) + strlen(total)) <
        NARROW_SCREEN - 1)
    {
        lcd_set_foreground(spring_bouquet);
        lcd_putstr(offset, SCROLL_BOTTOM, rollstring);
        if (verbose)
        {
            offset = NARROW_SCREEN - (strlen(expanded) + strlen(total) + 1);
            lcd_set_foreground(mustard);
            lcd_putstr(offset, SCROLL_BOTTOM, expanded);
        }
        lcd_set_foreground(dusty_red);
        offset = NARROW_SCREEN - strlen(total);
        lcd_putstr(offset, SCROLL_BOTTOM, total);
        // char *details = detail_table_get(dt, rollstring);
        // if (details != NULL && verbose)
        // {
        //     lcd_scroll_up();
        //     lcd_set_foreground(mustard);
        //     offset = NARROW_SCREEN - strlen(details);
        //     lcd_putstr(offset, SCROLL_BOTTOM, details);
        // }
    } // end of short form
    else
    {
        // ---- Long form ----
        // Operands are at even indices; the operator before operand i is at
        // i-1.
        for (int i = 0; i < num_roll_parts; i += 2)
        {
            char roll_part[32];
            char expanded_part[32];
            offset = 0;
            if (i == 0)
            {
                lcd_set_foreground(spring_bouquet);
                snprintf(roll_part, sizeof(roll_part), "%s",
                         roll_parts[i].value);
                lcd_putstr(offset, SCROLL_BOTTOM, roll_part);
                if (verbose)
                {
                    lcd_set_foreground(mustard);
                    snprintf(expanded_part, sizeof(expanded_part), "%s",
                             expanded_parts[i].value);
                    offset = NARROW_SCREEN - strlen(expanded_part);
                    lcd_putstr(offset, SCROLL_BOTTOM, expanded_part);
                    // char *details = detail_table_get(dt, roll_part);
                    // if (details != NULL)
                    // {
                    //     lcd_scroll_up();
                    //     lcd_set_foreground(mustard);
                    //     offset = NARROW_SCREEN - strlen(details);
                    //     lcd_putstr(offset, SCROLL_BOTTOM, details);
                    // }
                }
            } // end of first operand
            else
            {
                lcd_scroll_up();
                lcd_set_foreground(spring_bouquet);
                snprintf(roll_part, sizeof(roll_part), "%-2s%s",
                         roll_parts[i - 1].value, roll_parts[i].value);
                lcd_putstr(offset, SCROLL_BOTTOM, roll_part);
                if (verbose)
                {
                    lcd_set_foreground(mustard);
                    snprintf(expanded_part, sizeof(expanded_part), "%-2s%s",
                             expanded_parts[i - 1].value,
                             expanded_parts[i].value);
                    offset = NARROW_SCREEN - strlen(expanded_part);
                    lcd_putstr(offset, SCROLL_BOTTOM, expanded_part);
                    // char *details = detail_table_get(dt, roll_part);
                    // if (details != NULL)
                    // {
                    //     lcd_scroll_up();
                    //     lcd_set_foreground(mustard);
                    //     offset = NARROW_SCREEN - strlen(details);
                    //     lcd_putstr(offset, SCROLL_BOTTOM, details);
                    // }
                }
            } // end of subsequent operands
        }
        if (verbose)
        {
            lcd_scroll_up();
        }
        lcd_set_foreground(dusty_red);
        offset = NARROW_SCREEN - strlen(total);
        lcd_putstr(offset, SCROLL_BOTTOM, total);
    } // end of long form
    lcd_set_foreground(white);
    lcd_scroll_up();
} // end of display()

/*
    Program entry point.

    Initializes the hardware and screen, then loops forever: read a line,
    treat it as a command if it matches one, otherwise try to roll it as a
    dice expression.
*/
int main()
{
    // Bring up the PicoCalc: LCD, keyboard, southbridge, and so on.
    picocalc_init();
    lcd_enable_cursor(true);
    lcd_move_cursor(INPUT_START_COLUMN, INPUT_ROW);
    // Full brightness for both the keyboard and the LCD backlights.
    sb_write_keyboard_backlight(255);
    sb_write_lcd_backlight(255);
    setup_split_screen();

    // (Declared but not used.)
    bool expanded = false; // show the generated text under verbose output
    bool verbose = false;  // show per-die results
    char rollstring[128];  // the line the user typed

    /*
        Start with an empty history, seeded with one example roll so the
        history command has something to show.
    */
    hrb_init(&hb);
    // Note: the double backslash in this example stores a real backslash, so
    // running it from history gives a syntax error.
    hrb_push(&hb, "3d%+8d2-5d6kh3-4d4kl2");

    while (true)
    {
        // Clear the input buffer and the prompt area for the next line.
        memset(rollstring, 0, sizeof(rollstring));

        lcd_erase_line(INPUT_ROW, 1, 40);
        lcd_erase_line(INPUT_ROW, 3, 40);
        lcd_move_cursor(INPUT_START_COLUMN, INPUT_ROW);

        /*
            read_line() handles typing, history and function keys. It returns
            non-NULL once the user has submitted a line.
        */
        if (read_line(rollstring, sizeof(rollstring), &hb, &verbose))
        {
            /*
                Typed commands. "bootsel"/"bs" leaves the program; "verb"
                goes back to the top of the loop with continue.
            */
            if (strcmp(rollstring, "bootsel") == 0 ||
                strcmp(rollstring, "bs") == 0)
            {
                // reboot into BOOTSEL mode
                reset_usb_boot(0, 0);
            }
            else if (strcmp(rollstring, "verb") == 0)
            {
                /*
                    Toggle verbose mode and refresh the header label. The
                    typed text is passed along so "verb" can trigger the
                    easter egg.
                */
                verbose = !verbose;
                status_bar(rollstring, verbose);
                lcd_move_cursor(INPUT_START_COLUMN, INPUT_ROW);
                continue;
            }
            /*
                Not a command, so try to evaluate it as a dice expression.
                dice_eval() returns DICE_OK and fills in result and expanded,
                or an error code explaining what was wrong.
            */
            double result;
            char expanded[128];

            detail_table *dt = detail_table_create();
            dice_status_t s =
                dice_eval(rollstring, &result, expanded, sizeof(expanded), dt);
            if (s == DICE_OK)
            {
                // Skip empty lines, and skip repeats of the most recent entry.
                char newest[MAX_STRING_LEN];
                bool is_repeat = hrb_get(&hb, 0, newest, sizeof(newest)) &&
                                 strcmp(newest, rollstring) == 0;

                if (rollstring[0] != '\0' && !is_repeat)
                    hrb_push(&hb, rollstring);

                // Draw the result, then clear the input state.
                // display_roll_result(&r, verbose);
                display(rollstring, result, expanded, verbose, dt);
                memset(rollstring, 0, sizeof(rollstring));
                lcd_erase_line(INPUT_ROW, 1, 40);
                lcd_move_cursor(INPUT_START_COLUMN, INPUT_ROW);
            }
            else
            {
                /*
                    Invalid input: echo what was typed in green, then answer
                    with a random sassy reply right-aligned in red.
                */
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
                offset = NARROW_SCREEN - strlen(dice_status_str(s));
                lcd_putstr(offset, SCROLL_BOTTOM, dice_status_str(s));
                lcd_set_foreground(white);
                lcd_scroll_up();
            }
            /*
                Leave a gap line after each result and clear the prompt row for
                the next entry.
            */
            lcd_scroll_up();
            lcd_erase_line(INPUT_ROW, 1, 39);
            lcd_move_cursor(INPUT_START_COLUMN, INPUT_ROW);
            detail_table_destroy(dt);
        } // end of if(read_line())
    } // end of while(true)
} // end of main()