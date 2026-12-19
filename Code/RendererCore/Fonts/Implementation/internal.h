/* SPDX-License-Identifier: MIT OR Apache-2.0 */
/*
 * Fluxion Font - what the C core's files share. See ../fluxion_font.h.
 *
 * Every read of the file is bounds-checked and every failure returns at once
 * with its status, in the order the reads are made - so a broken font fails
 * with the same error, at the same read, whichever language opened it.
 *
 * The floating point is written to be bit-for-bit reproducible: single
 * precision where the arithmetic is single precision, minimum and maximum as
 * IEEE minNum and maxNum, and every file compiled with -ffp-contract=off so no
 * multiply and add is fused. The few transcendental functions are the core's
 * own (color.c), so they do not depend on whichever C library is linked.
 */
#ifndef FX_FONT_INTERNAL_H
#define FX_FONT_INTERNAL_H

#include "../fluxion_font.h"

#include <string.h>

typedef fx_font_view view;
typedef fx_font_point point;
typedef fx_font_allocator allocator;
typedef fx_font_parsed parsed;

enum {
    OK = FX_FONT_OK,
    OOB = FX_FONT_OUT_OF_BOUNDS,
    NOT_A_FONT = FX_FONT_NOT_A_FONT,
    COLLECTION = FX_FONT_IS_A_COLLECTION,
    MISSING = FX_FONT_MISSING_TABLE,
    MALFORMED = FX_FONT_MALFORMED,
    NO_MEMORY = FX_FONT_OUT_OF_MEMORY,
    TOO_LARGE = FX_FONT_TOO_LARGE,
    BAD_PICTURE = FX_FONT_BAD_PICTURE
};

#define TRY(x) do { int s_ = (x); if (s_) return s_; } while (0)
#define TAG(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))

/* IEEE minNum and maxNum, as Zig's @min and @max on floats. */
static inline float fmin_(float a, float b) { return __builtin_fminf(a, b); }
static inline float fmax_(float a, float b) { return __builtin_fmaxf(a, b); }
static inline float clamp_(float v, float lo, float hi) { return fmax_(lo, fmin_(v, hi)); }
#define floorf_ __builtin_floorf
#define ceilf_ __builtin_ceilf
#define roundf_ __builtin_roundf

#define sqrtf_ __builtin_sqrtf
#define fabsf_ __builtin_fabsf

/* ---- reading bytes -------------------------------------------------------- */

static inline int rd8(view v, size_t at, uint8_t *o) {
    if (at >= v.len) return OOB;
    *o = v.data[at];
    return OK;
}
static inline int rd16(view v, size_t at, uint16_t *o) {
    if (at > v.len || v.len - at < 2) return OOB;
    *o = (uint16_t)(v.data[at] << 8 | v.data[at + 1]);
    return OK;
}
static inline int rd24(view v, size_t at, uint32_t *o) {
    if (at > v.len || v.len - at < 3) return OOB;
    *o = (uint32_t)v.data[at] << 16 | (uint32_t)v.data[at + 1] << 8 | v.data[at + 2];
    return OK;
}
static inline int rd32(view v, size_t at, uint32_t *o) {
    if (at > v.len || v.len - at < 4) return OOB;
    *o = (uint32_t)v.data[at] << 24 | (uint32_t)v.data[at + 1] << 16 | (uint32_t)v.data[at + 2] << 8 | v.data[at + 3];
    return OK;
}
static inline int vfrom(view v, size_t at, view *o) {
    if (at > v.len) return OOB;
    o->data = v.data + at;
    o->len = v.len - at;
    return OK;
}
static inline int vslice(view v, size_t at, size_t n, view *o) {
    if (at > v.len || v.len - at < n) return OOB;
    o->data = v.data + at;
    o->len = n;
    return OK;
}
/* A signed 2.14 fixed point. */
static inline int rdf2(view v, size_t at, float *o) {
    uint16_t raw;
    TRY(rd16(v, at, &raw));
    *o = (float)(int16_t)raw / 16384.0f;
    return OK;
}

#define R8(n, v, at) uint8_t n; TRY(rd8(v, at, &n))
#define R16(n, v, at) uint16_t n; TRY(rd16(v, at, &n))
#define RI16(n, v, at) int16_t n; do { uint16_t t_; TRY(rd16(v, at, &t_)); n = (int16_t)t_; } while (0)
#define R24(n, v, at) uint32_t n; TRY(rd24(v, at, &n))
#define R32(n, v, at) uint32_t n; TRY(rd32(v, at, &n))
#define FROM(n, v, at) view n; TRY(vfrom(v, at, &n))


/* ---- memory and outlines ---------------------------------------------------- */

static inline void *mem_alloc(const allocator *a, size_t size, size_t align) { return a->realloc(a->context, NULL, 0, size, align); }
static inline void mem_free(const allocator *a, void *p, size_t size, size_t align) {
    if (p) a->realloc(a->context, p, size, 0, align);
}

typedef fx_font_command command;
typedef fx_font_outline outline;

static const point zero = {0, 0};
static inline point pt(float x, float y) { point p = {x, y}; return p; }
static inline point midpoint(point a, point b) { return pt((a.x + b.x) / 2, (a.y + b.y) / 2); }

static inline void include(fx_font_bounds *b, point p) {
    b->min_x = fmin_(b->min_x, p.x);
    b->min_y = fmin_(b->min_y, p.y);
    b->max_x = fmax_(b->max_x, p.x);
    b->max_y = fmax_(b->max_y, p.y);
}
static const fx_font_bounds empty_bounds = {3.40282347e+38f, 3.40282347e+38f, -3.40282347e+38f, -3.40282347e+38f};
static inline int bounds_empty(fx_font_bounds b) { return b.max_x < b.min_x || b.max_y < b.min_y; }

/* How many points a command has. */
static inline int points_of(uint32_t kind) { return kind == FX_FONT_CLOSE ? 0 : kind == FX_FONT_QUADRATIC ? 2 : kind == FX_FONT_CUBIC ? 3 : 1; }

/* Across files: the CFF and GPOS parts of opening a font (outlines.c,
   layout.c). */
int fx_font__cff_parse(parsed *p, view t);
void fx_font__kerning(parsed *p, view gpos);

#endif
