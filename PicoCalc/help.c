/*
    help.c - the help and math function screens.

    help_screen() prints the list of commands once.
    dice_screen() shows the dice notation reference, scrolling like
                  func_screen().
    func_screen() shows a math function reference that scrolls one function
    at a time with the Up and Down keys. Esc leaves it.

    Both screens put names in column 0 and word-wrapped explanations in
    column EXP_COL (help_screen uses column 4). New text appears by scrolling
   the LCD's scroll area, which frees a row at the top or bottom, and then
   drawing into that row.
*/

#include <ctype.h>   // isspace()
#include <stdbool.h> // bool
#include <stddef.h>  // size_t
#include <stdint.h>  // uint8_t
#include <stdio.h>   // snprintf()

/* picocalc-text-starter */
#include "drivers/keyboard.h"
#include "drivers/lcd.h"

/* picocalc-extras */
#include "screenshot/lcdshot.h" //lcd_screenshot()

/* PicoCalc UI */
#include "picocalc.h"
#include "read_line.h"

#define FUNC_WIDTH 26 // characters per wrapped explanation line
#define MAX_LINES 128 // capacity of the wrapped function listing
#define VISIBLE_ROWS (SCROLL_BOTTOM - SCROLL_TOP + 1)
#define EXP_COL 12

/*
    One line of the help screen: the command name(s) and what it does.
*/
typedef struct
{
    const char *term;
    const char *explanation;
} Help;

/*
    One entry of the function screen: the function and what it does.
*/
typedef struct
{
    const char *term;
    const char *explanation;
} HelpText;

/*
    Help screen contents, printed in order.

    term (the key name) is drawn in bold green, and the explanation in grey
    below it.
    The empty first and last entries add spacing around the listing.
*/
static const HelpText help[] = {
    {"", ""},
    {"F1", "Help. This text."},
    {"F2", "Dice Terms. List of terms used in dice definitins."},
    {"F3", "Functions. List of math functions."},
    {"F4", "History. Past successful rolls."},
    {"F5", "Quit. Exit to loader."},
    {"F7", "Screenshot. Take a screenshot. Saved in SD:/screenshots."},
    {"F8", "Clear. Clear the scrollable area."},
    {"F9", "Verbose. Turn verbose output on and off."},
    {"", ""}};

// Number of entries in the help table.
#define HELP_COUNT (sizeof(help) / sizeof(help[0]))

/*
    Function screen contents, shown in this order.

    To add a function, add a line here. Wrapping and scrolling adapt by
    themselves, but check that MAX_LINES is still big enough.
*/
static const HelpText func[] = {
    {"abs(x)", "Returns the absolute value of x."},
    {"acos(x)", "Returns the arc cosine of x."},
    {"asin(x)", "Returns the arc sine of x."},
    {"atan(x)", "Returns the arc tangent of x."},
    {"atan2(y, x)",
     "Returns the two-argument arc tangent of y/x, using the signs of both "
     "arguments to determine the correct quadrant."},
    {"ceil(x)",
     "Rounds x upward to the smallest integer value not less than x."},
    {"cos(x)", "Returns the cosine of x."},
    {"cosh(x)", "Returns the hyperbolic cosine of x."},
    {"exp(x)", "Returns Euler's number (e) raised to the power of x (e^x)."},
    {"floor(x)",
     "Rounds x downward to the largest integer value not greater than x."},
    {"ln(x)", "Returns the natural logarithm (base e) of x."},
    {"log(x)", "Returns the base-10 logarithm of x."},
    {"log10(x)", "Returns the base-10 logarithm of x."},
    {"pow(x, y)", "Returns x raised to the power of y (x^y)."},
    {"sin(x)", "Returns the sine of x."},
    {"sinh(x)", "Returns the hyperbolic sine of x."},
    {"sqrt(x)", "Returns the square root of x."},
    {"tan(x)", "Returns the tangent of x."},
    {"tanh(x)", "Returns the hyperbolic tangent of x."},
    {"fac(x)", "Calculates the factorial of x."},
    {"ncr(n, r)", "Calculates the number of combinations (nCr). Order does not "
                  "matter (CAT == ACT)"},
    {"npr(n, r)", "Calculates the number of permutations (nPr). Order does "
                  "matter (CAT != ACT)"},
    {"e", "Euler's number 2.71828"},
    {"pi", "3.14159 the ratio of a circle's circumference to its diameter"}};

#define FUNC_COUNT (sizeof(func) / sizeof(func[0]))

/* Dice notation screen contents. Keep in step with dice_expr.c. */
static const HelpText dice_term[] = {
    {"NdS", "Roll N dice with S sides (N defaults to 1) ex. 3d6, d20"},
    {"Nc", "Flip a coin N times. Tails = 1, Heads = 2. (N defaults to 1)"},
    {"d%", "Percentile die (d100) ex. d%"},
    {"NdF", "Fudge dice: each die is -1, 0 or +1 ex.4dF"},
    {"NdSk{h,l}N",
     "Keep the highest or lowest N dice ex. 2d20kh1 a roll of [20, "
     "5] keeps the 20."},
    {"NdSd{h,l}N", "Drop the highest or lowest N dice ex. 4d6dh1 a roll of [6, "
                   "5, 3, 2] drops the 6."},
    {"NdS!",
     "Explode on the maximum face ex. 3d6! Rolls a die again if it shows "
     "the maximum value, adding to the total. The number of dice rolled is not "
     "limited, so it is possible to roll a very large number of dice."},
    {"!COND", "Explode on a condition ex. 3d6!>5 Rolls a die again if it shows "
              "a value greater than 5, adding to the total."},
    {"NdS!!",
     "Compounding exploding dice ex. 3d6!! Rolls a die again if it shows the "
     "maximum value, adding to the total. If the rerolled die also shows the "
     "maximum value, it is rolled again and added to the total, and so on. The "
     "number of times a die is rolled is not limited but the total is "
     "compounded into a single value so the total number of dice does not "
     "exceed the initial number rolled."},
    {"!!COND", "Compounding explode on a condition ex. 3d6!!>5 Rolls a die "
               "again if it shows a value greater than 5, adding to the total. "
               "If the rerolled die also shows a value greater than 5, it is "
               "rolled again and added to the total, and so on."},
    {"NdS!p",
     "Penetrating exploding dice (each extra roll is reduced by 1) ex. 3d6!p "
     "Rolls a die again if it shows the maximum value (6), adding to the "
     "total. If the rerolled die also shows the maximum value, it is rolled "
     "again and added to the total minus 1, and so on."},
    {"!pCOND", "Penetrating explode on a condition ex. 3d6!p>5 Rolls a die "
               "again if it shows a value greater than 5, adding to the total. "
               "If the rerolled die also shows a value greater than 5, it is "
               "rolled again and added to the total minus 1, and so on."},
    {"rCOND", "Reroll while the condition matches. The original roll is "
              "replaced by the new roll. Ex. 4d6r1, any dice rolling 1 are "
              "rerolled until they don't roll 1, 4d6r<=2 rerolls any dice "
              "rolling 1 or 2."},
    {"roCOND", "Reroll once only ex. 4d6ro1"},
    {"miN / maN",
     "Clamp each die to a minimum and/or maximum value ex. 4d6mi2 returns any "
     "roll lower than 2 as 2. 3d8ma6 returns any roll higher than 6 as 6.  "
     "Min/Max can be combined ex. 4d6mi2ma5 returns any roll lower than 2 as 2 "
     "and any roll higher than 5 as 5."},
    {">N <N =N",
     "Defines a value for success and failure. Returns total successes. >= and "
     "<= are valid comparisons ex. 8d10>=7 records a "
     "success for each die 8d10>=7 and a failure for each die <7."},
    {"fCOND",
     "Defines a failure condition that subtracts from the success count "
     "ex. 8d10>6f1 records a success for each die >6 and a failure for each "
     "die = 1. Only single comparison operators are allowed for failure "
     "conditions. For example, 8d10>6f>=1 is not valid."},
    // {"xN", "Count successes, but only if there are at least N successes ex. "
    //        "8d10>6x3"},
    // {"[N]", "Keep the Nth die rolled ex. 4d6[2] keeps the second die
    // rolled"},
    // {"{N}", "Keep the Nth highest die rolled ex. 4d6{2} keeps the second "
    //         "highest die rolled"},
    // {"~", "Sort the dice in ascending order ex. 4d6~"},
    // {"~r", "Sort the dice in descending order ex. 4d6~r"},
    {"NdS{+,-}M", "Add or subtract a modifier to the total ex. 3d6+2, 2d8-1"},
    {"NdS{*,/}F", "Multiply or divide the total by a factor ex. 3d6*2, 4d10/3"},
    {"NdS^F", "Raise the total to a power ex. 3d6^2"},
    {"NdS!COND+M", "Exploding dice with a modifier ex. 3d6!>5+2"}};

#define TERM_COUNT (sizeof(dice_term) / sizeof(dice_term[0]))

/*
    One screen row of the wrapped function listing.

    text points into the original explanation string instead of holding a
    copy, so it is not null-terminated at the end of the row. Always use
    it together with len.
*/
typedef struct
{
    const char *name; // only set on an entry's first line
    const char *text; // NULL for a blank line
    size_t len;
} Line;

static Line lines[MAX_LINES];
static size_t line_count = 0;

/*
    Find the next row of word-wrapped text.

    s      where to start looking
    width  most characters allowed on a row
    len    receives the length of the row that was found

    Returns a pointer to the row's first character, or NULL when only
    whitespace is left. Breaks happen only at whitespace, so a word longer
    than width is returned whole.

    Call it again with (returned pointer + len) to get the following row.
*/
static const char *next_chunk(const char *s, size_t width, size_t *len)
{
    while (isspace((unsigned char)*s))
        s++;
    if (!*s)
        return NULL;

    size_t end = 0;
    for (;;)
    {
        size_t i = end;
        while (isspace((unsigned char)s[i]))
            i++;
        if (!s[i])
            break; // no more words
        while (s[i] && !isspace((unsigned char)s[i]))
            i++;
        if (end && i > width)
            break; // next word won't fit
        end = i;
    }

    *len = end;
    return s;
}

/*
    Wrap every function entry into the lines[] array.

    Each entry becomes one or more text rows followed by a blank row. Only
    its first row carries the name, which is also how the scrolling code
    recognizes where an entry starts.

    Rows beyond MAX_LINES are silently dropped.
*/
static void build_lines(const HelpText *help_text, size_t count)
{
    line_count = 0;
    for (size_t i = 0; i < count; i++)
    {
        // name is set to NULL after the first row so it is stored only once
        const char *name = help_text[i].term;
        const char *p = help_text[i].explanation;
        size_t len;

        while (line_count < MAX_LINES &&
               (p = next_chunk(p, FUNC_WIDTH, &len)) != NULL)
        {
            lines[line_count++] = (Line){name, p, len};
            name = NULL;
            p += len;
        }

        if (line_count < MAX_LINES)
            lines[line_count++] = (Line){NULL, NULL, 0}; // blank separator
    }
}

/*
    Draw lines[index] on the given screen row.

    The row must already be empty (just exposed by a scroll), because only
    the name and text are drawn and nothing is erased first.
*/
static void draw_line(size_t index, int row)
{
    const Line *line = &lines[index];

    if (line->name)
    {
        lcd_set_bold(true);
        lcd_set_foreground(spring_bouquet);
        lcd_putstr(0, row, line->name);
        lcd_set_bold(false);
    }

    if (line->text)
    {
        char buf[41];
        snprintf(buf, sizeof(buf), "%.*s", (int)line->len, line->text);
        lcd_set_foreground(light_grey);
        lcd_putstr(EXP_COL, row, buf);
    }
}

/*
    Redraw the scroll area starting at lines[top], showing only the entries
    that fit completely. Any rows left over stay blank.
*/
static void draw_page(size_t top, size_t rows)
{
    // end = the blank separator after the last entry that fits
    size_t end = top;
    for (size_t i = top; i < line_count && i <= top + rows; i++)
    {
        if (!lines[i].text)
            end = i;
    }

    // Each scroll pushes an old row off the top and exposes a new bottom row
    for (size_t i = top; i < top + rows; i++)
    {
        lcd_scroll_up();
        if (i < end)
            draw_line(i, SCROLL_BOTTOM);
    }
}
/*
    Print the help table into the scrolling area.

    Each row is drawn at the bottom of the area and then scrolled up to make
    room for the next. A blank row follows every entry.
*/
void help_screen(void)
{
    // Scroll once first to leave a blank separator line above the help text.
    lcd_scroll_clear();
    for (size_t i = 0; i < HELP_COUNT; i++)
    {
        lcd_set_foreground(spring_bouquet);
        lcd_set_bold(true);
        lcd_putstr(0, SCROLL_BOTTOM, help[i].term);
        lcd_set_bold(false);
        lcd_set_foreground(light_grey);

        const char *p = help[i].explanation;
        size_t len;
        while ((p = next_chunk(p, 34, &len)) != NULL)
        {
            // Copy the row out so that it is null-terminated. buf holds 40
            // characters, so anything longer is cut off.
            char buf[41];
            snprintf(buf, sizeof(buf), "%.*s", (int)len, p);
            lcd_putstr(4, SCROLL_BOTTOM, buf);
            lcd_scroll_up();
            p += len;
        }
        lcd_scroll_up(); // blank row between entries
    }
    lcd_set_foreground(white);
}

/*
    Show the function listing. Up/Down move one function at a time,
    Esc leaves the screen.
*/
void func_screen(void)
{
    lcd_erase_line(INPUT_ROW, 1, 40);
    lcd_putstr(2, INPUT_ROW, "ESC to return. UP/DOWN to scroll.");
    lcd_enable_cursor(false);
    // Wrap the text once, up front
    build_lines(func, FUNC_COUNT); // in func_screen

    size_t rows = VISIBLE_ROWS;
    size_t top = 0;

    draw_page(top, rows);

    // Handle keys until Esc is pressed. Other keys are ignored.
    bool scrolling = true;
    while (scrolling)
    {
        switch ((uint8_t)keyboard_get_key())
        {
        case KEY_UP:
            if (top > 0)
            {
                // Step back to the previous row that has a name
                do
                {
                    top--;
                } while (top > 0 && !lines[top].name);
                draw_page(top, rows);
            }
            break;
        case KEY_DOWN:
            // line_count - 1 skips the final blank separator
            if (top + rows < line_count - 1)
            {
                // Step forward to the next row that has a name
                do
                {
                    top++;
                } while (top < line_count && !lines[top].name);
                draw_page(top, rows);
            }
            break;
        case KEY_ESC:
            scrolling = false;
            break;
        case KEY_F7:
            char saved[80];
            lcd_screenshot(PICO_PROGRAM_NAME, saved, sizeof(saved));
            break;
        }
    }
    lcd_scroll_up();
    lcd_enable_cursor(true);
    lcd_set_foreground(white);
}

/*
    Show the dice notation reference. Up/Down move one term at a time,
    Esc leaves the screen and F7 takes a screenshot.
*/
void dice_screen(void)
{
    lcd_erase_line(INPUT_ROW, 1, 40);
    lcd_putstr(2, INPUT_ROW, "ESC to return. UP/DOWN to scroll.");
    lcd_enable_cursor(false);
    // Wrap the text once, up front
    build_lines(dice_term, TERM_COUNT); // in dice_screen
    size_t rows = VISIBLE_ROWS;
    size_t top = 0;

    draw_page(top, rows);

    // Handle keys until Esc is pressed. Other keys are ignored.
    bool scrolling = true;
    while (scrolling)
    {
        switch ((uint8_t)keyboard_get_key())
        {
        case KEY_UP:
            if (top > 0)
            {
                // Step back to the previous row that has a name
                do
                {
                    top--;
                } while (top > 0 && !lines[top].name);
                draw_page(top, rows);
            }
            break;
        case KEY_DOWN:
            // line_count - 1 skips the final blank separator
            if (top + rows < line_count - 1)
            {
                // Step forward to the next row that has a name
                do
                {
                    top++;
                } while (top < line_count && !lines[top].name);
                draw_page(top, rows);
            }
            break;
        case KEY_ESC:
            scrolling = false;
            break;
        case KEY_F7:
            char saved[80];
            lcd_screenshot(PICO_PROGRAM_NAME, saved, sizeof(saved));
            break;
        }
    }
    lcd_scroll_up();
    lcd_enable_cursor(true);
    lcd_set_foreground(white);
}