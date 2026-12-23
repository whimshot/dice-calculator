
#pragma once
#ifndef _DETAIL_H_
#define _DETAIL_H_

static char *out;     // write cursor into the detail buffer
static size_t out_left; // bytes still free in the detail buffer

static void emit(const char *fmt, ...);

#endif // _DETAIL_H_