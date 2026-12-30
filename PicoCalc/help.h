/*
    help.h - full-screen reference pages, implemented in help.c.
*/
#pragma once
#ifndef HELP_H
#define HELP_H
#ifdef __cplusplus
extern "C"
{
#endif

    // F1: list the function keys. Prints once and returns.
    void help_screen(void);
    // F2: scrollable dice notation reference. Returns on Esc.
    void dice_screen(void);
    // F3: scrollable math function reference. Returns on Esc.
    void func_screen(void);

#ifdef __cplusplus
}
#endif

#endif // HELP_H