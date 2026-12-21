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
#include "dice_expr.h"
#include "read_line.h"
#include "help.h"
#include "picocalc.h"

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
const uint16_t mustard = RGB(225, 173, 1);            // verbose output
const uint16_t spring_bouquet = RGB(109, 206, 135);   // roll definitions
const uint16_t dusty_red = RGB(238, 75, 43);          // roll total
const uint16_t muted_bright_blue = RGB(80, 150, 235); // prompt
const uint16_t dusty_purple = RGB(130, 95, 135);      // history screen
const uint16_t mauve = RGB(224, 176, 255);            // history entries
const uint16_t light_grey = RGB(200, 200, 200);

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
const uint8_t SCROLL_BOTTOM = 28;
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
#define MAX_TOKENS 24
#define TOKEN_LEN 96

/*
    One piece of a dice expression: either an operator ("+" or "-") or an
    operand such as "4d6" or "5".
*/
typedef struct
{
    char value[TOKEN_LEN];
    int is_operator; // 1 for "+" / "-", 0 for a dice spec or flat modifier
} Token;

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
    Print the roll history into the scrolling area, oldest entry first, so
    that the newest entry ends up nearest the prompt.

    Each line is prefixed with its history index (0 is the newest roll).
    The loop starts at the oldest entry (hb.count - 1) and counts down to 0;
    hrb_get() returns false once the index is out of range, which ends the
    loop.
*/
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
    // Blank line after the listing.
    lcd_scroll_up();
}

/*
    Set up the fixed parts of the screen: the header at the top, the footer
    with the prompt at the bottom, and the scrolling region in between.
*/
void setup_split_screen(void)
{

    // 1. Freeze top text rows and bottom text rows (in pixels)
    uint16_t top_pixels = 2 * GLYPH_HEIGHT;
    uint16_t bottom_pixels = 3 * GLYPH_HEIGHT;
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

    // 2. Draw static header (row 0) and footer (MAX_ROW - 1)
    lcd_set_foreground(muted_bright_blue);
    char topbar[64];
    // Program name in bold, followed by the version in the normal weight.
    snprintf(topbar, sizeof(topbar), "%s", PICO_PROGRAM_NAME);
    lcd_set_bold(true);
    lcd_putstr(0, 0, topbar);
    lcd_set_bold(false);
    snprintf(topbar, sizeof(topbar), "(v%s)", PICO_PROGRAM_VERSION_STRING);
    /*
        Place the version just after the name. strlen(topbar) is the length of
        the version text, which is an approximation of the name's width that
        works as long as the two are of similar length.
    */
    lcd_putstr(strlen(topbar) + 1, 0, topbar);
    // The input prompt lives on the last text row.
    char bottombar[40];
    snprintf(bottombar, sizeof(bottombar), "%s", "> ");
    lcd_putstr(0, MAX_ROW - 1, bottombar);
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
void status_bar(char rollstring[64], bool verbose)
{
    /*
        Show whether we are in verbose mode.
    */
    char status_bar[64] = "";
    int status_start_column = 0;
    lcd_erase_line(0, 19, 40); // clear out the status portion of the top bar
    if (verbose && (strcmp(rollstring, "verb") == 0))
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
    Display the results of a roll: the expression, the total, and,
    in verbose mode, the individual die results.

    r         the result from roll(): the original text (rollstring), the
              numeric total, a per-die breakdown (detail), and, for the
              expanded view, the generated text (generated)
    verbose   show the per-die breakdown beside the expression

    There are two layouts:
      * A single term such as "3d6": everything fits on one line (expression
        on the left, detail in the middle, total on the right), with the
        detail shrinking to the small font or wrapping to a second line if it
        is too long.
      * Multiple terms such as "2d6 + 4": one line per term, with the operator
        shown in front of every term but the first, and the total on a final
        line of its own when in verbose mode.
*/
static void display_roll_result(const RollResult *r, bool verbose)
{
    Token roll_definitions[MAX_TOKENS]; // tokens parsed from the expression
    Token roll_results[MAX_TOKENS];     // per-term results (see NOTE below)
    char total_formatted[40];           // the total as text, e.g. " = 14"
    int offset = 0;                     // current drawing column

    /*
        we need both calls to parse_dice_expression to get what we need
        for the verbose output.
    */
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
        /*
            Single-term layout.

            narrow_space_left is the number of normal-width columns left
            between the expression and the total (1 column is kept as a gap).
            wide_space_left is the equivalent for the small font, which fits
            about 1.6 times as many columns.
        */
        int narrow_space_left = NARROW_SCREEN - (strlen(r->rollstring) +
                                                 strlen(total_formatted) + 1);
        int wide_space_left = narrow_space_left * 1.6;
        // Expression goes at the far left.
        lcd_putstr(offset, SCROLL_BOTTOM, r->rollstring);
        if (verbose)
        {
            lcd_set_foreground(mustard);

            if (strlen(r->detail) <= narrow_space_left)
            {
                /*
                    Case 1: detail fits in the normal font. Right-align it just
                    left of the total.
                */
                offset = NARROW_SCREEN -
                         (strlen(r->detail) + strlen(total_formatted));
                lcd_putstr(offset, SCROLL_BOTTOM, r->detail);
            }
            else if (strlen(r->detail) <= NARROW_SCREEN)
            {
                /*
                    Case 2: too wide for the gap in the normal font, but fits
                    on the line in the small font. The offset is in small-font
                    columns, so it is computed against WIDE_SCREEN. The extra
                    4 is a fudge factor so the detail clears the total.
                */
                offset = WIDE_SCREEN -
                         (strlen(r->detail) + strlen(total_formatted) + 4);
                lcd_set_font(&font_5x10);
                lcd_putstr(offset, SCROLL_BOTTOM, r->detail);
                lcd_set_font(&font_8x10);
            }
            else if (strlen(r->detail) > NARROW_SCREEN)
            {
                /*
                    Case 3: very long detail. If it will not fit beside the
                    expression even in the small font, scroll up first so it
                    gets a line to itself below the expression, then draw it in
                    the small font.
                */
                if (strlen(r->detail) > wide_space_left)
                {
                    lcd_scroll_up();
                }
                offset = WIDE_SCREEN -
                         (strlen(r->detail) + strlen(total_formatted) + 4);
                lcd_set_font(&font_5x10);
                lcd_putstr(offset, SCROLL_BOTTOM, r->detail);
                lcd_set_font(&font_8x10);
            }
        }
        // The total is always right-aligned in red on the last line drawn.
        lcd_set_foreground(dusty_red);
        offset = NARROW_SCREEN - strlen(total_formatted);
        lcd_putstr(offset, SCROLL_BOTTOM, total_formatted);

        lcd_scroll_up();
        offset = 0;
    }
    else
    {
        /*
            Multi-term layout.

            Tokens alternate operand, operator, operand, ... so the loop steps
            by 2. For each operand after the first, the line shows the
            operator in front of it (e.g. "+ 4d6"). The first operand is
            indented two spaces so its digits line up with the later ones.

            NOTE: roll_results is declared above but never filled in within
            this function, so the verbose detail printed below reads
            uninitialized Token buffers. It needs to be populated (for
            example from r->detail) for the per-term verbose output to be
            meaningful.
        */
        char roll[64];
        char detail[64];
        memset(roll, 0, sizeof(roll));
        memset(detail, 0, sizeof(detail));
        for (int i = 0; i < num_definitions; i += 2)
        {
            lcd_set_foreground(spring_bouquet);

            if (i > 0)
            {
                // Operator plus operand, e.g. "+ 4d6" or "- 2".
                snprintf(roll, sizeof(roll), "%s %s",
                         roll_definitions[i - 1].value,
                         roll_definitions[i].value);
                lcd_putstr(0, SCROLL_BOTTOM, roll);
                if (verbose)
                {
                    /*
                        Matching per-term detail, right-aligned. Long details
                        drop to the small font so they still fit.
                    */
                    lcd_set_foreground(mustard);
                    snprintf(detail, sizeof(detail), "%s %s",
                             roll_results[i - 1].value, roll_results[i].value);
                    if (strlen(detail) >= MAX_INLINE_DETAIL_LENGTH)
                    {
                        lcd_set_font(&font_5x10);
                        offset = WIDE_SCREEN - strlen(detail);
                    }
                    else
                    {
                        lcd_set_font(&font_8x10);
                        offset = NARROW_SCREEN - strlen(detail);
                    }
                    lcd_putstr(offset, SCROLL_BOTTOM, detail);
                    lcd_set_font(&font_8x10);
                }
                if (i == num_definitions - 1) // last definition
                {
                    if (verbose)
                    {
                        /*
                            After the final term, add a line for the total. The
                            extra scroll puts the total on its own row beneath
                            the last term.
                        */
                        lcd_scroll_up();
                    }
                    offset = NARROW_SCREEN - strlen(total_formatted);
                    lcd_set_foreground(dusty_red);
                    lcd_putstr(offset, SCROLL_BOTTOM, total_formatted);
                }
                lcd_scroll_up();
            }
            else
            {
                /*
                    First term: no leading operator, so indent it by two spaces
                    to line up with the "+ " / "- " prefixed lines below it.
                */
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
                    lcd_putstr(offset, SCROLL_BOTTOM, detail);
                    lcd_set_font(&font_8x10);
                }
                lcd_scroll_up();
            }
            // Reset the line buffer for the next term.
            memset(roll, 0, sizeof(roll));
        }
    }
    lcd_set_foreground(white);
}

static void display(char rollstring[64], double result, char expanded[128],
                    bool verbose)
{
    Token roll_parts[MAX_TOKENS];     // tokens parsed from the expression
    Token expanded_parts[MAX_TOKENS]; // per-term results (see NOTE below)
    char total[40];                   // the total as text, e.g. " = 14"
    uint8_t offset = 0;
    int num_expanded_parts =
        parse_dice_expression(expanded, expanded_parts, MAX_TOKENS);
    int num_roll_parts =
        parse_dice_expression(rollstring, roll_parts, MAX_TOKENS);
    if (result - (int)result == 0)
        snprintf(total, sizeof(total), "= %d", (int)result);
    else
        snprintf(total, sizeof(total), "= %g", result);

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
    }
    else
    {
        for (int i = 0; i < num_roll_parts; i += 2)
        {
            char roll_part[16];
            char expanded_part[16];
            offset = 0;
            if (i == 0)
            {
                lcd_set_foreground(spring_bouquet);
                snprintf(roll_part, sizeof(roll_part), "%-2s%s", "",
                         roll_parts[i].value);
                lcd_putstr(offset, SCROLL_BOTTOM, roll_part);
                if (verbose)
                {
                    lcd_set_foreground(mustard);
                    snprintf(expanded_part, sizeof(expanded_part), "%-2s%s", "",
                             expanded_parts[i].value);
                    offset = NARROW_SCREEN - strlen(expanded_part);
                    lcd_putstr(offset, SCROLL_BOTTOM, expanded_part);
                }
            }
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
                }
            }
        }
        if (verbose)
            lcd_scroll_up();
        lcd_set_foreground(dusty_red);
        offset = NARROW_SCREEN - strlen(total);
        lcd_putstr(offset, SCROLL_BOTTOM, total);
    }
    // if (verbose)
    // {
    //     lcd_scroll_up();
    //     lcd_set_foreground(mustard);
    //     lcd_putstr(offset, SCROLL_BOTTOM, expanded);
    // }
    lcd_set_foreground(white);
    lcd_scroll_up();
}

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
    lcd_move_cursor(INPUT_START_COLUMN, MAX_ROW - 1);
    // Full brightness for both the keyboard and the LCD backlights.
    sb_write_keyboard_backlight(255);
    sb_write_lcd_backlight(255);
    setup_split_screen();

    bool expanded = false; // show the generated text under verbose output
    bool verbose = false;  // show per-die results
    char rollstring[64];   // the line the user typed

    /*
        Start with an empty history, seeded with one example roll so the
        history command has something to show.
    */
    hrb_init(&hb);
    hrb_push(&hb, "3d\% + 8d2 - 5d6kh3 - 4d4kl2");

    while (true)
    {
        // Clear the input buffer and the prompt area for the next line.
        memset(rollstring, 0, sizeof(rollstring));

        lcd_erase_line(MAX_ROW - 1, 1, 40);
        lcd_erase_line(MAX_ROW - 1, 3, 40);
        lcd_move_cursor(INPUT_START_COLUMN, MAX_ROW - 1);

        /*
            read_line() handles typing and history navigation; it returns true
            when the user has submitted a line.
        */
        if (read_line(rollstring, sizeof(rollstring), &hb))
        {
            /*
                Built-in commands. Each one either acts and then goes back to
                the top of the loop with continue, or (for bootsel and exit)
                leaves the program.
            */
            if (strcmp(rollstring, "bootsel") == 0 ||
                strcmp(rollstring, "bs") == 0)
            {
                // reboot into BOOTSEL mode
                reset_usb_boot(0, 0);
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

                    NOTE: saved is an uninitialized pointer and sizeof(saved)
                    is the size of the pointer (4 bytes), not of a buffer. It
                    should point at a real buffer, with the buffer's size
                    passed instead.
                */
                lcd_erase_line(MAX_ROW - 1, 1, 40);
                lcd_move_cursor(INPUT_START_COLUMN, MAX_ROW - 1);
                char *saved;
                lcd_screenshot(PICO_PROGRAM_NAME, saved, sizeof(saved));
                continue;
            }
            else if (strcmp(rollstring, "cl") == 0 ||
                     strcmp(rollstring, "clear") == 0)
            {
                // Wipe the scrolling area.
                lcd_scroll_clear();
                continue;
            }
            else if (strcmp(rollstring, "verbose") == 0 ||
                     strcmp(rollstring, "verb") == 0 ||
                     strcmp(rollstring, "v") == 0)
            {
                /*
                    Toggle verbose mode and refresh the header label. The
                    typed text is passed along so "verb" can trigger the
                    easter egg.
                */
                verbose = !verbose;
                status_bar(rollstring, verbose);
                lcd_move_cursor(INPUT_START_COLUMN, MAX_ROW - 1);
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
                lcd_move_cursor(INPUT_START_COLUMN, MAX_ROW - 1);
                continue;
            }
            else if (strcmp(rollstring, "func") == 0)
            {
                func_screen();
                lcd_scroll_clear();
                lcd_move_cursor(INPUT_START_COLUMN, MAX_ROW - 1);
                continue;
            }
            else if (strcmp(rollstring, "dice") == 0)
            {
                dice_screen();
                lcd_scroll_clear();
                lcd_move_cursor(INPUT_START_COLUMN, MAX_ROW - 1);
                continue;
            }

            /*
                Not a command, so try to evaluate it as a dice expression.
                roll() returns true and fills in r on success, or false if
                the text is not a valid expression.
            */
            RollResult r;
            double result;
            char expanded[128];

            dice_status_t s =
                dice_eval(rollstring, &result, expanded, sizeof(expanded));
            if (s == DICE_OK)
            //     printf("%s = %g\n", expanded, result); // (12)+2 = 14
            // else
            //     printf("error: %s\n", dice_status_str(s));

            // if (roll(rollstring, &r))
            {
                // Skip empty lines, and skip repeats of the most recent entry.
                char newest[MAX_STRING_LEN];
                bool is_repeat = hrb_get(&hb, 0, newest, sizeof(newest)) &&
                                 strcmp(newest, rollstring) == 0;

                if (rollstring[0] != '\0' && !is_repeat)
                    hrb_push(&hb, rollstring);

                // Draw the result, then clear the input state.
                // display_roll_result(&r, verbose);
                display(rollstring, result, expanded, verbose);
                memset(rollstring, 0, sizeof(rollstring));
                lcd_erase_line(MAX_ROW - 1, 1, 40);
                lcd_move_cursor(INPUT_START_COLUMN, MAX_ROW - 1);
            }
            // else
            // {
            //     /*
            //         Invalid input: echo what was typed in green, then answer
            //         with a random sassy reply right-aligned in red.
            //     */
            //     lcd_set_foreground(spring_bouquet);
            //     lcd_putstr(0, SCROLL_BOTTOM, rollstring);
            //     char response[40];
            //     int selection =
            //         get_rand_32() % (sizeof(responses) /
            //         sizeof(responses[0]));
            //     snprintf(response, sizeof(response), "%s",
            //              responses[selection]);
            //     int offset = 40 - strlen(response);
            //     lcd_set_foreground(dusty_red);
            //     lcd_putstr(offset, SCROLL_BOTTOM, response);
            //     lcd_scroll_up();
            //     lcd_set_foreground(white);
            // }
            /*
                Leave a gap line after each result and clear the prompt row for
                the next entry.
            */
            lcd_scroll_up();
            lcd_erase_line(MAX_ROW - 1, 1, 39);
            lcd_move_cursor(INPUT_START_COLUMN, MAX_ROW - 1);
        }
    }
}