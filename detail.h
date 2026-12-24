/*
    details.h
*/
#pragma once
#ifndef _DETAIL_H_
#define _DETAIL_H_

static char *roll_detail;       // write cursor into the detail buffer
static size_t roll_detail_left; // bytes still free in the detail buffer
static char *base_detail;       // write cursor into the base buffer 
static size_t base_detail_left; // bytes still free in the base buffer

static void rmit(const char *fmt, ...);
static void bmit(const char *fmt, ...);

#endif // _DETAIL_H_