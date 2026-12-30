/*
    detail.h - "roll detail" text buffer.

    While a dice term is evaluated, dice_expr.c records which dice were
    counted (for example "d6[4,5,6,]") by calling rmit(), a bounded
    printf-style append. The buffer is described by a write cursor plus the
    number of bytes left, so each append continues where the last one ended.

    NOTE: nothing in the project currently points roll_detail at real
    memory. A caller needs to set roll_detail and roll_detail_left to a
    buffer before any dice are rolled.
*/
#pragma once
#ifndef _DETAIL_H_
#define _DETAIL_H_

extern char *roll_detail;       // write cursor into the detail buffer
extern size_t roll_detail_left; // bytes still free in the detail buffer
extern char *base_detail;       // write cursor into the base buffer
extern size_t base_detail_left; // bytes still free in the base buffer

/* printf-style append to the roll detail buffer; truncates when full. */
void rmit(const char *fmt, ...);
// static void bmit(const char *fmt, ...);
/* Returns roll_detail, the current WRITE CURSOR (not the start of the text). */
char *get_detail(void);

#endif // _DETAIL_H_