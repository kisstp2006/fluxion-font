/* SPDX-License-Identifier: BSD-2-Clause */
/* The four memory functions the core uses, for a build without a C library:
   the compiler's own runtime provides them. */
#ifndef FX_FONT_FREESTANDING_STRING_H
#define FX_FONT_FREESTANDING_STRING_H
#include <stddef.h>
void *memcpy(void *restrict to, const void *restrict from, size_t n);
void *memmove(void *to, const void *from, size_t n);
void *memset(void *to, int value, size_t n);
int memcmp(const void *a, const void *b, size_t n);
#endif
