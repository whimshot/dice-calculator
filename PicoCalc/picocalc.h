/*
    picocalc.h - colours, layout constants and UI functions shared by the
    PicoCalc source files. The values are defined in picocalc.c.
*/
#pragma once
#ifndef PICOCALC_H
#define PICOCALC_H
#ifdef __cplusplus
extern "C"
{
#endif

// LCD size in pixels.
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
                                    drawn in the normal font on a multi-term
       roll SCROLL_BOTTOM               the text row where new output is drawn
       before the scrolling region is scrolled up
    */
    extern const uint8_t WIDE_SCREEN;
    extern const uint8_t NARROW_SCREEN;
    extern const uint8_t MAX_INLINE_DETAIL_LENGTH;
    extern const uint8_t SCROLL_BOTTOM;
    extern const uint8_t SCROLL_TOP;
    extern const uint8_t INPUT_START_COLUMN;

    // Redraw the "Verbose" indicator in the header.
    void status_bar(char rollstring[64], bool verbose);
    // Reboot into the PicoCalc bootloader menu. Does not return.
    void exit_to_picocalc_menu(void);

#endif // PICOCALC_H