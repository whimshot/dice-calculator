/*
    details.h
*/
#pragma once
#ifndef _DETAIL_H_
#define _DETAIL_H_

extern char *roll_detail;       // write cursor into the detail buffer
extern size_t roll_detail_left; // bytes still free in the detail buffer
extern char *base_detail;       // write cursor into the base buffer
extern size_t base_detail_left; // bytes still free in the base buffer

void rmit(const char *fmt, ...);
// static void bmit(const char *fmt, ...);
char *get_detail(void);

#endif // _DETAIL_H_