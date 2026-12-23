
#pragma once
#ifndef _DETAIL_H_
#define _DETAIL_H_

static char *out;     // write cursor into the detail buffer
static size_t out_left; // bytes still free in the detail buffer
static char *gen;       // write individual digits for an int as string
static size_t gen_left; // bytes still free in the generated buffer

static void emit(const char *fmt, ...);
static void gmit(const char *fmt, ...);

#endif // _DETAIL_H_