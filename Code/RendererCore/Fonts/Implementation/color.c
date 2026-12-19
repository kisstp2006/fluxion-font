/* SPDX-License-Identifier: MIT OR Apache-2.0 */
/* Fluxion Font - colour glyphs: COLR and CPAL painting, CBLC and CBDT pictures. */
#include "internal.h"

/* ---- trigonometry, as Zig's compiler-rt and standard library compute it (musl) ---- */

static float sindf(double x) {
    const double S1 = -0x15555554cbac77.0p-55, S2 = 0x111110896efbb2.0p-59, S3 = -0x1a00f9e2cae774.0p-65, S4 = 0x16cd878c3b46a7.0p-71;
    double z = x * x, w = z * z, r = S3 + z * S4, s = z * x;
    return (float)((x + s * (S1 + z * S2)) + s * w * r);
}
static float cosdf(double x) {
    const double C0 = -0x1ffffffd0c5e81.0p-54, C1 = 0x155553e1053a42.0p-57, C2 = -0x16c087e80f1e27.0p-62, C3 = 0x199342e0ee5069.0p-68;
    double z = x * x, w = z * z, r = C2 + z * C3;
    return (float)(((1.0 + z * C0) + w * C1) + (w * z) * r);
}
static float tandf(double x, int odd) {
    static const double T[] = {0x15554d3418c99f.0p-54, 0x1112fd38999f72.0p-55, 0x1b54c91d865afe.0p-57,
                               0x191df3908c33ce.0p-58, 0x185dadfcecf44e.0p-61, 0x1362b9bf971bcd.0p-59};
    double z = x * x, r = T[4] + z * T[5], t = T[2] + z * T[3], w = z * z, s = z * x, u = T[0] + z * T[1];
    double r0 = (x + s * u) + (s * w) * (t + w * r);
    return (float)(odd ? -1.0 / r0 : r0);
}

/* x rem pi/2, for |x| < 2^28 pi/2: every angle a COLR paint can give. */
static int rem_pio2f(float x, double *y) {
    const double toint = 1.5 / 2.220446049250313e-16, pio4 = 0x1.921fb6p-1, invpio2 = 6.36619772367581382433e-01;
    const double pio2_1 = 1.57079631090164184570e+00, pio2_1t = 1.58932547735281966916e-08;
    double fn = (double)x * invpio2 + toint - toint;
    int n = (int32_t)fn;
    *y = x - fn * pio2_1 - fn * pio2_1t;
    if (*y < -pio4) {
        n--, fn--;
        *y = x - fn * pio2_1 - fn * pio2_1t;
    } else if (*y > pio4) {
        n++, fn++;
        *y = x - fn * pio2_1 - fn * pio2_1t;
    }
    return n;
}

static uint32_t bits_of(float x) {
    uint32_t u;
    memcpy(&u, &x, 4);
    return u;
}

static const double p1 = 1.0 * 3.14159265358979323846 / 2.0, p2 = 2.0 * 3.14159265358979323846 / 2.0;
static const double p3 = 3.0 * 3.14159265358979323846 / 2.0, p4 = 4.0 * 3.14159265358979323846 / 2.0;

static float sin_(float x) {
    uint32_t ix = bits_of(x);
    int sign = ix >> 31;
    ix &= 0x7fffffff;
    if (ix <= 0x3f490fda) return ix < 0x39800000 ? x : sindf(x);
    if (ix <= 0x407b53d1) {
        if (ix <= 0x4016cbe3) return sign ? -cosdf(x + p1) : cosdf(x - p1);
        return sindf(sign ? -(x + p2) : -(x - p2));
    }
    if (ix <= 0x40e231d5) {
        if (ix <= 0x40afeddf) return sign ? cosdf(x + p3) : -cosdf(x - p3);
        return sindf(sign ? x + p4 : x - p4);
    }
    if (ix >= 0x7f800000) return x - x;
    double y;
    switch (rem_pio2f(x, &y) & 3) {
    case 0: return sindf(y);
    case 1: return cosdf(y);
    case 2: return sindf(-y);
    default: return -cosdf(y);
    }
}

static float cos_(float x) {
    uint32_t ix = bits_of(x);
    int sign = ix >> 31;
    ix &= 0x7fffffff;
    if (ix <= 0x3f490fda) return ix < 0x39800000 ? 1.0f : cosdf(x);
    if (ix <= 0x407b53d1) {
        if (ix > 0x4016cbe3) return -cosdf(sign ? x + p2 : x - p2);
        return sign ? sindf(x + p1) : sindf(p1 - x);
    }
    if (ix <= 0x40e231d5) {
        if (ix > 0x40afeddf) return cosdf(sign ? x + p4 : x - p4);
        return sign ? sindf(-x - p3) : sindf(x - p3);
    }
    if (ix >= 0x7f800000) return x - x;
    double y;
    switch (rem_pio2f(x, &y) & 3) {
    case 0: return cosdf(y);
    case 1: return sindf(-y);
    case 2: return -cosdf(y);
    default: return sindf(y);
    }
}

static float tan_(float x) {
    uint32_t ix = bits_of(x);
    int sign = ix >> 31;
    ix &= 0x7fffffff;
    if (ix <= 0x3f490fda) return ix < 0x39800000 ? x : tandf(x, 0);
    if (ix <= 0x407b53d1) {
        if (ix <= 0x4016cbe3) return tandf(sign ? x + p1 : x - p1, 1);
        return tandf(sign ? x + p2 : x - p2, 0);
    }
    if (ix <= 0x40e231d5) {
        if (ix <= 0x40afeddf) return tandf(sign ? x + p3 : x - p3, 1);
        return tandf(sign ? x + p4 : x - p4, 0);
    }
    if (ix >= 0x7f800000) return x - x;
    double y;
    int n = rem_pio2f(x, &y);
    return tandf(y, n & 1);
}

static float atan_(float x) {
    static const float atanhi[] = {4.6364760399e-01f, 7.8539812565e-01f, 9.8279368877e-01f, 1.5707962513e+00f};
    static const float atanlo[] = {5.0121582440e-09f, 3.7748947079e-08f, 3.4473217170e-08f, 7.5497894159e-08f};
    static const float aT[] = {3.3333328366e-01f, -1.9999158382e-01f, 1.4253635705e-01f, -1.0648017377e-01f, 6.1687607318e-02f};
    uint32_t hx = bits_of(x), ix = hx & 0x7fffffff;
    int sign = hx >> 31, id = -1;
    if (ix >= 0x4c800000) {
        if (x != x) return x;
        float z = atanhi[3] + 0x1p-120f;
        return sign ? -z : z;
    }
    if (ix < 0x3ee00000) {
        if (ix < 0x39800000) return x;
    } else {
        x = fabsf_(x);
        if (ix < 0x3f980000) {
            if (ix < 0x3f300000) id = 0, x = (2.0f * x - 1.0f) / (2.0f + x);
            else id = 1, x = (x - 1.0f) / (x + 1.0f);
        } else {
            if (ix < 0x401c0000) id = 2, x = (x - 1.5f) / (1.0f + 1.5f * x);
            else id = 3, x = -1.0f / x;
        }
    }
    float z = x * x, w = z * z;
    float s1 = z * (aT[0] + w * (aT[2] + w * aT[4]));
    float s2 = w * (aT[1] + w * aT[3]);
    if (id < 0) return x - x * (s1 + s2);
    z = atanhi[id] - ((x * (s1 + s2) - atanlo[id]) - x);
    return sign ? -z : z;
}

static float atan2_(float y, float x) {
    const float pi = 3.1415927410e+00f, pi_lo = -8.7422776573e-08f;
    if (x != x || y != y) return x + y;
    uint32_t ix = bits_of(x), iy = bits_of(y);
    if (ix == 0x3F800000) return atan_(y);
    uint32_t m = ((iy >> 31) & 1) | ((ix >> 30) & 2);
    ix &= 0x7FFFFFFF;
    iy &= 0x7FFFFFFF;
    if (iy == 0) return m <= 1 ? y : m == 2 ? pi : -pi;
    if (ix == 0) return m & 1 ? -pi / 2 : pi / 2;
    if (ix == 0x7F800000) {
        if (iy == 0x7F800000) {
            switch (m) {
            case 0: return pi / 4;
            case 1: return -pi / 4;
            case 2: return 3 * pi / 4;
            default: return -3 * pi / 4;
            }
        }
        switch (m) {
        case 0: return 0.0f;
        case 1: return -0.0f;
        case 2: return pi;
        default: return -pi;
        }
    }
    if (ix + (26u << 23) < iy || iy == 0x7F800000) return m & 1 ? -pi / 2 : pi / 2;
    float z = (m & 2) && iy + (26u << 23) < ix ? 0.0f : atan_(fabsf_(y / x));
    switch (m) {
    case 0: return z;
    case 1: return -z;
    case 2: return pi - (z - pi_lo);
    default: return (z - pi_lo) - pi;
    }
}

/* Zig's @mod on floats: fmod, made to take the sign of the divisor. */
static float fmod_floored(float a, float b) {
    float r = __builtin_fmodf(a, b);
    return a < 0 ? __builtin_fmodf(r + b, b) : r;
}

/* ---- COLR and CPAL -------------------------------------------------------------------- */

typedef float color[4];

static void premultiplied(const uint8_t c[4], color out) {
    float a = (float)c[3] / 255;
    out[0] = (float)c[0] / 255 * a;
    out[1] = (float)c[1] / 255 * a;
    out[2] = (float)c[2] / 255 * a;
    out[3] = a;
}

static int palette_color(const parsed *p, uint16_t index, uint8_t rgba[4], int *has) {
    *has = 0;
    if (index >= p->cpal_entries) return OK;
    R32(records, p->cpal, 8);
    size_t at = records + ((size_t)p->cpal_first + index) * 4;
    TRY(rd8(p->cpal, at + 2, &rgba[0]));
    TRY(rd8(p->cpal, at + 1, &rgba[1]));
    TRY(rd8(p->cpal, at, &rgba[2]));
    TRY(rd8(p->cpal, at + 3, &rgba[3]));
    *has = 1;
    return OK;
}

/* A version 0 glyph's layers, or *count = 0. */
static int layers_of(const parsed *p, uint16_t glyph, uint16_t *first, uint16_t *count) {
    view t = p->colr;
    *count = 0;
    R16(n, t, 2);
    R32(records, t, 4);
    size_t low = 0, high = n;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        size_t at = records + middle * 6;
        R16(value, t, at);
        if (value < glyph) low = middle + 1;
        else if (value > glyph) high = middle;
        else {
            R16(layers, t, at + 4);
            if (layers == 0) return OK;
            TRY(rd16(t, at + 2, first));
            *count = layers;
            return OK;
        }
    }
    return OK;
}

/* A version 1 glyph's root paint, or *has = 0. */
static int paint_of(const parsed *p, uint16_t glyph, view *out, int *has) {
    *has = 0;
    if (p->colr_version < 1) return OK;
    view t = p->colr;
    R32(list_at, t, 14);
    if (list_at == 0) return OK;
    FROM(list, t, list_at);
    R32(count, list, 0);
    size_t low = 0, high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        size_t at = 4 + middle * 6;
        R16(value, list, at);
        if (value < glyph) low = middle + 1;
        else if (value > glyph) high = middle;
        else {
            R32(offset, list, at + 2);
            *has = 1;
            return vfrom(list, offset, out);
        }
    }
    return OK;
}

static int clip_of(const parsed *p, uint16_t glyph, fx_font_bounds *out, int *has) {
    *has = 0;
    if (p->colr_version < 1) return OK;
    view t = p->colr;
    R32(list_at, t, 22);
    if (list_at == 0) return OK;
    FROM(list, t, list_at);
    R32(count, list, 1);
    size_t low = 0, high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        size_t at = 5 + middle * 7;
        R16(first, list, at);
        R16(last, list, at + 2);
        if (last < glyph) low = middle + 1;
        else if (first > glyph) high = middle;
        else {
            R24(offset, list, at + 4);
            FROM(box, list, offset);
            RI16(x0, box, 1);
            RI16(y0, box, 3);
            RI16(x1, box, 5);
            RI16(y1, box, 7);
            out->min_x = x0, out->min_y = y0, out->max_x = x1, out->max_y = y1;
            *has = 1;
            return OK;
        }
    }
    return OK;
}

static int layer_paint(const parsed *p, uint32_t index, view *out, int *has) {
    *has = 0;
    R32(list_at, p->colr, 18);
    if (list_at == 0) return OK;
    FROM(list, p->colr, list_at);
    R32(count, list, 0);
    if (index >= count) return OK;
    R32(offset, list, 4 + (size_t)index * 4);
    *has = 1;
    return vfrom(list, offset, out);
}

static int layer_record(const parsed *p, size_t index, uint16_t *glyph, uint16_t *palette) {
    R32(records, p->colr, 8);
    size_t at = records + index * 4;
    TRY(rd16(p->colr, at, glyph));
    return rd16(p->colr, at + 2, palette);
}

typedef struct affine {
    float xx, yx, xy, yy, dx, dy;
} affine;

static const affine identity = {1, 0, 0, 1, 0, 0};

static affine after(affine s, affine i) {
    affine r = {s.xx * i.xx + s.xy * i.yx, s.yx * i.xx + s.yy * i.yx, s.xx * i.xy + s.xy * i.yy,
                s.yx * i.xy + s.yy * i.yy, s.xx * i.dx + s.xy * i.dy + s.dx, s.yx * i.dx + s.yy * i.dy + s.dy};
    return r;
}
static point apply(affine m, point p) { return pt(m.xx * p.x + m.xy * p.y + m.dx, m.yx * p.x + m.yy * p.y + m.dy); }
static int inverse(affine m, affine *out) {
    float det = m.xx * m.yy - m.xy * m.yx;
    if (fabsf_(det) < 1e-12f) return 0;
    float xx = m.yy / det, xy = -m.xy / det, yx = -m.yx / det, yy = m.xx / det;
    affine r = {xx, yx, xy, yy, -(xx * m.dx + xy * m.dy), -(yx * m.dx + yy * m.dy)};
    *out = r;
    return 1;
}
static affine translate(float x, float y) {
    affine r = {1, 0, 0, 1, x, y};
    return r;
}
static affine around(affine inner, float cx, float cy) { return after(translate(cx, cy), after(inner, translate(-cx, -cy))); }

static int fword(view v, size_t at, float *out) {
    uint16_t raw;
    TRY(rd16(v, at, &raw));
    *out = (float)(int16_t)raw;
    return OK;
}
static int fixed(view v, size_t at, float *out) {
    uint32_t raw;
    TRY(rd32(v, at, &raw));
    *out = (float)(int32_t)raw / 65536;
    return OK;
}

static const float pi_f = 3.14159265358979323846f;

static int transform_of(view paint, uint8_t format, affine *out, int *has) {
    *has = 1;
    uint8_t base = (uint8_t)(format - format % 2);
    float a, b, c, d;
    switch (base) {
    case 12: {
        R24(offset, paint, 4);
        FROM(t, paint, offset);
        TRY(fixed(t, 0, &out->xx));
        TRY(fixed(t, 4, &out->yx));
        TRY(fixed(t, 8, &out->xy));
        TRY(fixed(t, 12, &out->yy));
        TRY(fixed(t, 16, &out->dx));
        return fixed(t, 20, &out->dy);
    }
    case 14:
        TRY(fword(paint, 4, &a));
        TRY(fword(paint, 6, &b));
        *out = translate(a, b);
        return OK;
    case 16: case 18: {
        TRY(rdf2(paint, 4, &a));
        TRY(rdf2(paint, 6, &b));
        affine s = {a, 0, 0, b, 0, 0};
        if (base == 18) {
            TRY(fword(paint, 8, &c));
            TRY(fword(paint, 10, &d));
            s = around(s, c, d);
        }
        *out = s;
        return OK;
    }
    case 20: case 22: {
        TRY(rdf2(paint, 4, &a));
        affine s = {a, 0, 0, a, 0, 0};
        if (base == 22) {
            TRY(fword(paint, 6, &c));
            TRY(fword(paint, 8, &d));
            s = around(s, c, d);
        }
        *out = s;
        return OK;
    }
    case 24: case 26: {
        TRY(rdf2(paint, 4, &a));
        float angle = a * pi_f;
        affine r = {cos_(angle), sin_(angle), -sin_(angle), cos_(angle), 0, 0};
        if (base == 26) {
            TRY(fword(paint, 6, &c));
            TRY(fword(paint, 8, &d));
            r = around(r, c, d);
        }
        *out = r;
        return OK;
    }
    case 28: case 30: {
        TRY(rdf2(paint, 4, &a));
        float x_skew = a * pi_f;
        TRY(rdf2(paint, 6, &b));
        float y_skew = b * pi_f;
        affine s = {1, tan_(y_skew), -tan_(x_skew), 1, 0, 0};
        if (base == 30) {
            TRY(fword(paint, 8, &c));
            TRY(fword(paint, 10, &d));
            s = around(s, c, d);
        }
        *out = s;
        return OK;
    }
    default:
        *has = 0;
        return OK;
    }
}

#define COLR_MAX_DEPTH 32
#define MAX_STOPS 64

typedef struct painter {
    const fx_font *font;
    const parsed *p;
    const allocator *a;
    color foreground;
    uint32_t width, height;
    outline shape;
} painter;

static int color_of(const painter *pa, uint16_t index, float alpha, color out) {
    if (index == 0xFFFF) {
        memcpy(out, pa->foreground, sizeof(color));
    } else if (pa->p->has_cpal) {
        uint8_t rgba[4];
        int has;
        TRY(palette_color(pa->p, index, rgba, &has));
        if (has) premultiplied(rgba, out);
        else out[0] = out[1] = out[2] = out[3] = 0;
    } else {
        out[0] = out[1] = out[2] = 0, out[3] = 1;
    }
    for (int c = 0; c < 4; c++) out[c] *= clamp_(alpha, 0, 1);
    return OK;
}

static int outline_bounds(painter *pa, uint16_t glyph, affine m, fx_font_bounds *box) {
    TRY(fx_font_outline_of(pa->font, pa->a, glyph, &pa->shape));
    if (pa->shape.len == 0) return OK;
    fx_font_bounds own = fx_font_outline_bounds(&pa->shape);
    include(box, apply(m, pt(own.min_x, own.min_y)));
    include(box, apply(m, pt(own.max_x, own.min_y)));
    include(box, apply(m, pt(own.min_x, own.max_y)));
    include(box, apply(m, pt(own.max_x, own.max_y)));
    return OK;
}

static int paint_bounds(painter *pa, view paint, affine m, fx_font_bounds *box, int depth) {
    if (depth >= COLR_MAX_DEPTH) return OK;
    R8(format, paint, 0);
    int has;
    view child;
    if (format == 1) {
        R8(count, paint, 1);
        R32(first, paint, 2);
        for (uint32_t k = 0; k < count; k++) {
            TRY(layer_paint(pa->p, first + k, &child, &has));
            if (has) TRY(paint_bounds(pa, child, m, box, depth + 1));
        }
    } else if (format == 10) {
        R16(glyph, paint, 4);
        TRY(outline_bounds(pa, glyph, m, box));
    } else if (format == 11) {
        R16(glyph, paint, 1);
        TRY(paint_of(pa->p, glyph, &child, &has));
        if (has) TRY(paint_bounds(pa, child, m, box, depth + 1));
    } else if (format == 32) {
        R24(source, paint, 1);
        FROM(s, paint, source);
        TRY(paint_bounds(pa, s, m, box, depth + 1));
        R24(backdrop, paint, 5);
        FROM(b, paint, backdrop);
        TRY(paint_bounds(pa, b, m, box, depth + 1));
    } else if (format >= 12 && format <= 31) {
        affine t;
        TRY(transform_of(paint, format, &t, &has));
        if (!has) return OK;
        R24(offset, paint, 1);
        FROM(c, paint, offset);
        TRY(paint_bounds(pa, c, after(m, t), box, depth + 1));
    }
    return OK;
}

/* A canvas of premultiplied colour. */
static int canvas_new(const painter *pa, color **out) {
    size_t size = (size_t)pa->width * pa->height * sizeof(color);
    *out = mem_alloc(pa->a, size, _Alignof(float));
    if (!*out) return NO_MEMORY;
    memset(*out, 0, size);
    return OK;
}
static void canvas_free(const painter *pa, color *c) { mem_free(pa->a, c, (size_t)pa->width * pa->height * sizeof(color), _Alignof(float)); }

static inline void over(const color s, color d) {
    float keep = 1 - s[3];
    d[0] = s[0] + d[0] * keep;
    d[1] = s[1] + d[1] * keep;
    d[2] = s[2] + d[2] * keep;
    d[3] = s[3] + d[3] * keep;
}

/* A glyph's outline under m, as coverage the size of the picture; NULL for
   an empty glyph. */
static int coverage(painter *pa, uint16_t glyph, affine m, uint8_t **mask) {
    *mask = NULL;
    TRY(fx_font_outline_of(pa->font, pa->a, glyph, &pa->shape));
    if (pa->shape.len == 0) return OK;
    fx_font_outline_affine(&pa->shape, m.xx, m.yx, m.xy, m.yy, m.dx, m.dy);
    return fx_font_rasterize(pa->a, &pa->shape, pa->width, pa->height, mask);
}

static int draw_solid_glyph(painter *pa, uint16_t glyph, affine m, const color c, color *dst) {
    uint8_t *mask;
    TRY(coverage(pa, glyph, m, &mask));
    if (!mask) return OK;
    size_t n = (size_t)pa->width * pa->height;
    for (size_t i = 0; i < n; i++) {
        if (mask[i] == 0) continue;
        float k = (float)mask[i] / 255;
        color s = {c[0] * k, c[1] * k, c[2] * k, c[3] * k};
        over(s, dst[i]);
    }
    mem_free(pa->a, mask, n, 1);
    return OK;
}

typedef struct stop {
    float offset;
    color color;
} stop;

enum { SOLID, LINEAR, RADIAL, SWEEP };

typedef struct fill {
    int kind;
    color solid;
    affine back;
    stop stops[MAX_STOPS];
    size_t stop_count;
    uint8_t extend;
    point p0, along, c0, c1;
    float r0, r1, start, end;
} fill;

static int fill_read(painter *pa, view paint, uint8_t format, affine m, fill *f, int *has) {
    *has = 0;
    int variable = format % 2 == 1;
    uint8_t base = (uint8_t)(format - format % 2);
    memset(f, 0, sizeof *f);
    if (base == 2) {
        R16(index, paint, 1);
        float alpha;
        TRY(rdf2(paint, 3, &alpha));
        TRY(color_of(pa, index, alpha, f->solid));
        f->kind = SOLID;
        *has = 1;
        return OK;
    }
    f->kind = LINEAR;
    if (!inverse(m, &f->back)) return OK;
    R24(line_offset, paint, 1);
    FROM(line, paint, line_offset);
    TRY(rd8(line, 0, &f->extend));
    R16(stops, line, 1);
    size_t count = stops < MAX_STOPS ? stops : MAX_STOPS;
    size_t stride = variable ? 10 : 6;
    for (size_t k = 0; k < count; k++) {
        size_t at = 3 + k * stride;
        R16(index, line, at + 2);
        float alpha;
        TRY(rdf2(line, at + 4, &alpha));
        float straight[4] = {0, 0, 0, 0};
        if (index == 0xFFFF) {
            const float *fg = pa->foreground;
            if (fg[3] > 0) straight[0] = fg[0] / fg[3], straight[1] = fg[1] / fg[3], straight[2] = fg[2] / fg[3], straight[3] = fg[3];
        } else if (pa->p->has_cpal) {
            uint8_t c[4];
            int found;
            TRY(palette_color(pa->p, index, c, &found));
            if (found)
                for (int i = 0; i < 4; i++) straight[i] = (float)c[i] / 255;
        }
        straight[3] *= clamp_(alpha, 0, 1);
        TRY(rdf2(line, at, &f->stops[k].offset));
        memcpy(f->stops[k].color, straight, sizeof straight);
    }
    if (count == 0) return OK;
    f->stop_count = count;
    for (size_t i = 1; i < count; i++) {
        stop s = f->stops[i];
        size_t j = i;
        while (j > 0 && s.offset < f->stops[j - 1].offset) f->stops[j] = f->stops[j - 1], j--;
        f->stops[j] = s;
    }
    if (base == 4) {
        float x0, y0, x1, y1, x2, y2;
        TRY(fword(paint, 4, &x0));
        TRY(fword(paint, 6, &y0));
        TRY(fword(paint, 8, &x1));
        TRY(fword(paint, 10, &y1));
        TRY(fword(paint, 12, &x2));
        TRY(fword(paint, 14, &y2));
        point d = pt(x1 - x0, y1 - y0);
        point n = pt(-(y2 - y0), x2 - x0);
        float nn = n.x * n.x + n.y * n.y;
        if (nn == 0) {
            f->along = d;
        } else {
            float k = (d.x * n.x + d.y * n.y) / nn;
            f->along = pt(n.x * k, n.y * k);
        }
        f->p0 = pt(x0, y0);
    } else if (base == 6) {
        f->kind = RADIAL;
        TRY(fword(paint, 4, &f->c0.x));
        TRY(fword(paint, 6, &f->c0.y));
        R16(r0, paint, 8);
        f->r0 = r0;
        TRY(fword(paint, 10, &f->c1.x));
        TRY(fword(paint, 12, &f->c1.y));
        R16(r1, paint, 14);
        f->r1 = r1;
    } else if (base == 8) {
        f->kind = SWEEP;
        TRY(fword(paint, 4, &f->c0.x));
        TRY(fword(paint, 6, &f->c0.y));
        float s, e;
        TRY(rdf2(paint, 8, &s));
        f->start = s * 180;
        TRY(rdf2(paint, 10, &e));
        f->end = e * 180;
    } else {
        return OK;
    }
    *has = 1;
    return OK;
}

static int radial_at(const fill *f, point p, float *t) {
    point cd = pt(f->c1.x - f->c0.x, f->c1.y - f->c0.y);
    point pd = pt(p.x - f->c0.x, p.y - f->c0.y);
    float dr = f->r1 - f->r0;
    float a = cd.x * cd.x + cd.y * cd.y - dr * dr;
    float b = pd.x * cd.x + pd.y * cd.y + f->r0 * dr;
    float c = pd.x * pd.x + pd.y * pd.y - f->r0 * f->r0;
    if (fabsf_(a) < 1e-6f) {
        if (b == 0) return 0;
        *t = c / (2 * b);
        return f->r0 + *t * dr >= 0;
    }
    float disc = b * b - a * c;
    if (disc < 0) return 0;
    float root = sqrtf_(disc);
    float high = fmax_((b + root) / a, (b - root) / a);
    float low = fmin_((b + root) / a, (b - root) / a);
    if (f->r0 + high * dr >= 0) return *t = high, 1;
    if (f->r0 + low * dr >= 0) return *t = low, 1;
    return 0;
}

static void color_at(const fill *f, float raw, color out) {
    const stop *stops = f->stops;
    size_t n = f->stop_count;
    float first = stops[0].offset, last = stops[n - 1].offset, range = last - first, t = raw;
    if (range > 0) {
        if (f->extend == 1) {
            t = first + fmod_floored(t - first, range);
        } else if (f->extend == 2) {
            float u = fmod_floored(t - first, 2 * range);
            t = first + (u > range ? 2 * range - u : u);
        }
    }
    t = clamp_(t, first, last);
    float straight[4];
    memcpy(straight, stops[n - 1].color, sizeof straight);
    for (size_t i = 0; i + 1 < n; i++) {
        const stop *a = &stops[i], *b = &stops[i + 1];
        if (t > b->offset) continue;
        float span = b->offset - a->offset;
        float k = span <= 0 ? 1 : (t - a->offset) / span;
        for (int c = 0; c < 4; c++) straight[c] = a->color[c] + (b->color[c] - a->color[c]) * k;
        break;
    }
    out[0] = straight[0] * straight[3];
    out[1] = straight[1] * straight[3];
    out[2] = straight[2] * straight[3];
    out[3] = straight[3];
}

static void fill_at(const fill *f, size_t x, size_t y, color out) {
    if (f->kind == SOLID) {
        memcpy(out, f->solid, sizeof(color));
        return;
    }
    point p = apply(f->back, pt((float)x + 0.5f, (float)y + 0.5f));
    float t;
    if (f->kind == LINEAR) {
        float ll = f->along.x * f->along.x + f->along.y * f->along.y;
        t = ll == 0 ? 0 : ((p.x - f->p0.x) * f->along.x + (p.y - f->p0.y) * f->along.y) / ll;
    } else if (f->kind == RADIAL) {
        if (!radial_at(f, p, &t)) {
            out[0] = out[1] = out[2] = out[3] = 0;
            return;
        }
    } else {
        float angle = atan2_(p.y - f->c0.y, p.x - f->c0.x) * 57.295779513082320876798f;
        if (angle < 0) angle += 360;
        float span = f->end - f->start;
        t = span == 0 ? 0 : (angle - f->start) / span;
    }
    color_at(f, t, out);
}

static float hard_light(float cs, float cd) {
    if (cs <= 0.5f) return cd * 2 * cs;
    float k = 2 * cs - 1;
    return cd + k - cd * k;
}
static float soft_light(float cs, float cd) {
    if (cs <= 0.5f) return cd - (1 - 2 * cs) * cd * (1 - cd);
    float dd = cd <= 0.25f ? ((16 * cd - 12) * cd + 4) * cd : sqrtf_(cd);
    return cd + (2 * cs - 1) * (dd - cd);
}

static void composite(uint8_t mode, const color s, const color d, color out) {
    float sa = s[3], da = d[3];
    int c;
    switch (mode) {
    case 0: out[0] = out[1] = out[2] = out[3] = 0; return;
    case 1: memcpy(out, s, sizeof(color)); return;
    case 2: memcpy(out, d, sizeof(color)); return;
    case 4: memcpy(out, s, sizeof(color)); over(d, out); return;
    case 5: for (c = 0; c < 4; c++) out[c] = s[c] * da; return;
    case 6: for (c = 0; c < 4; c++) out[c] = d[c] * sa; return;
    case 7: for (c = 0; c < 4; c++) out[c] = s[c] * (1 - da); return;
    case 8: for (c = 0; c < 4; c++) out[c] = d[c] * (1 - sa); return;
    case 9: for (c = 0; c < 4; c++) out[c] = s[c] * da + d[c] * (1 - sa); return;
    case 10: for (c = 0; c < 4; c++) out[c] = d[c] * sa + s[c] * (1 - da); return;
    case 11: for (c = 0; c < 4; c++) out[c] = s[c] * (1 - da) + d[c] * (1 - sa); return;
    case 12: for (c = 0; c < 3; c++) out[c] = fmin_(1, s[c] + d[c]); out[3] = fmin_(1, sa + da); return;
    default:
        if (mode < 13 || mode > 23) {
            memcpy(out, d, sizeof(color));
            over(s, out);
            return;
        }
        for (c = 0; c < 3; c++) {
            float cs = sa > 0 ? s[c] / sa : 0, cd = da > 0 ? d[c] / da : 0, b;
            switch (mode) {
            case 13: b = cs + cd - cs * cd; break;
            case 14: b = hard_light(cd, cs); break;
            case 15: b = fmin_(cs, cd); break;
            case 16: b = fmax_(cs, cd); break;
            case 17: b = cd <= 0 ? 0 : cs >= 1 ? 1 : fmin_(1, cd / (1 - cs)); break;
            case 18: b = cd >= 1 ? 1 : cs <= 0 ? 0 : 1 - fmin_(1, (1 - cd) / cs); break;
            case 19: b = hard_light(cs, cd); break;
            case 20: b = soft_light(cs, cd); break;
            case 21: b = fabsf_(cs - cd); break;
            case 22: b = cs + cd - 2 * cs * cd; break;
            default: b = cs * cd; break;
            }
            out[c] = s[c] * (1 - da) + d[c] * (1 - sa) + sa * da * b;
        }
        out[3] = sa + da - sa * da;
        return;
    }
}

static int paint_draw(painter *pa, view paint, affine m, color *dst, int depth) {
    if (depth >= COLR_MAX_DEPTH) return OK;
    R8(format, paint, 0);
    size_t n = (size_t)pa->width * pa->height;
    int has, status = OK;
    view child;
    if (format == 1) {
        R8(count, paint, 1);
        R32(first, paint, 2);
        for (uint32_t k = 0; k < count; k++) {
            TRY(layer_paint(pa->p, first + k, &child, &has));
            if (has) TRY(paint_draw(pa, child, m, dst, depth + 1));
        }
    } else if (format == 10) {
        R24(offset, paint, 1);
        TRY(vfrom(paint, offset, &child));
        R16(glyph, paint, 4);
        R8(child_format, child, 0);
        if (child_format == 2 || child_format == 3) {
            R16(index, child, 1);
            float alpha;
            TRY(rdf2(child, 3, &alpha));
            color c;
            TRY(color_of(pa, index, alpha, c));
            return draw_solid_glyph(pa, glyph, m, c, dst);
        }
        uint8_t *mask;
        TRY(coverage(pa, glyph, m, &mask));
        if (!mask) return OK;
        color *layer;
        status = canvas_new(pa, &layer);
        if (!status) {
            status = paint_draw(pa, child, m, layer, depth + 1);
            for (size_t i = 0; !status && i < n; i++) {
                if (mask[i] == 0) continue;
                float k = (float)mask[i] / 255;
                color s = {layer[i][0] * k, layer[i][1] * k, layer[i][2] * k, layer[i][3] * k};
                over(s, dst[i]);
            }
            canvas_free(pa, layer);
        }
        mem_free(pa->a, mask, n, 1);
    } else if (format == 11) {
        R16(glyph, paint, 1);
        TRY(paint_of(pa->p, glyph, &child, &has));
        if (has) return paint_draw(pa, child, m, dst, depth + 1);
        uint16_t first, count;
        TRY(layers_of(pa->p, glyph, &first, &count));
        for (size_t k = 0; k < count; k++) {
            uint16_t layer_glyph, palette;
            TRY(layer_record(pa->p, (size_t)first + k, &layer_glyph, &palette));
            color c;
            TRY(color_of(pa, palette, 1, c));
            TRY(draw_solid_glyph(pa, layer_glyph, m, c, dst));
        }
    } else if (format >= 12 && format <= 31) {
        affine t;
        TRY(transform_of(paint, format, &t, &has));
        if (!has) return OK;
        R24(offset, paint, 1);
        FROM(c, paint, offset);
        return paint_draw(pa, c, after(m, t), dst, depth + 1);
    } else if (format == 32) {
        color *backdrop, *source;
        TRY(canvas_new(pa, &backdrop));
        status = canvas_new(pa, &source);
        if (!status) {
            uint32_t b_offset, s_offset;
            uint8_t mode;
            view v;
            if (!(status = rd24(paint, 5, &b_offset)) && !(status = vfrom(paint, b_offset, &v)) &&
                !(status = paint_draw(pa, v, m, backdrop, depth + 1)) && !(status = rd24(paint, 1, &s_offset)) &&
                !(status = vfrom(paint, s_offset, &v)) && !(status = paint_draw(pa, v, m, source, depth + 1)) &&
                !(status = rd8(paint, 4, &mode))) {
                for (size_t i = 0; i < n; i++) {
                    color c;
                    composite(mode, source[i], backdrop[i], c);
                    over(c, dst[i]);
                }
            }
            canvas_free(pa, source);
        }
        canvas_free(pa, backdrop);
    } else if (format >= 2 && format <= 9) {
        fill *f = mem_alloc(pa->a, sizeof(fill), _Alignof(fill));
        if (!f) return NO_MEMORY;
        status = fill_read(pa, paint, format, m, f, &has);
        if (!status && has) {
            for (size_t y = 0; y < pa->height; y++)
                for (size_t x = 0; x < pa->width; x++) {
                    color c;
                    fill_at(f, x, y, c);
                    over(c, dst[y * pa->width + x]);
                }
        }
        mem_free(pa->a, f, sizeof(fill), _Alignof(fill));
    }
    return status;
}

static uint8_t to_byte(float v) { return (uint8_t)roundf_(clamp_(v, 0, 1) * 255); }

/* Give each transparent pixel touching a coloured one its neighbours'
   average colour, still transparent. */
static void bleed(uint8_t *pixels, uint32_t width, uint32_t height) {
    size_t w = width, h = height;
    for (size_t y = 0; y < h; y++) {
        for (size_t x = 0; x < w; x++) {
            uint8_t *px = pixels + (y * w + x) * 4;
            if (px[3] != 0 || px[0] != 0 || px[1] != 0 || px[2] != 0) continue;
            uint32_t sum[4] = {0, 0, 0, 0};
            for (ptrdiff_t oy = -1; oy <= 1; oy++) {
                for (ptrdiff_t ox = -1; ox <= 1; ox++) {
                    ptrdiff_t nx = (ptrdiff_t)x + ox, ny = (ptrdiff_t)y + oy;
                    if (nx < 0 || ny < 0 || nx >= (ptrdiff_t)w || ny >= (ptrdiff_t)h) continue;
                    const uint8_t *n = pixels + ((size_t)ny * w + (size_t)nx) * 4;
                    if (n[3] == 0 && n[0] == 0 && n[1] == 0 && n[2] == 0) continue;
                    for (int k = 0; k < 3; k++) sum[k] += n[k];
                    sum[3]++;
                }
            }
            if (sum[3] == 0) continue;
            for (int k = 0; k < 3; k++) px[k] = (uint8_t)(sum[k] / sum[3]);
        }
    }
}

static int colr_render(const fx_font *font, const allocator *a, uint16_t glyph, float scale, const uint8_t fg[4], fx_font_colored *out, int *found) {
    const parsed *p = &font->parsed;
    *found = 0;
    view root;
    int has_root;
    uint16_t first = 0, layers = 0;
    TRY(paint_of(p, glyph, &root, &has_root));
    if (!has_root) TRY(layers_of(p, glyph, &first, &layers));
    if (!has_root && layers == 0) return OK;

    painter pa;
    memset(&pa, 0, sizeof pa);
    pa.font = font, pa.p = p, pa.a = a;
    premultiplied(fg, pa.foreground);

    int status = OK;
    color *canvas = NULL;
    fx_font_bounds box = empty_bounds;
    if (has_root) {
        int has_clip;
        status = clip_of(p, glyph, &box, &has_clip);
        if (!status && !has_clip) box = empty_bounds, status = paint_bounds(&pa, root, identity, &box, 0);
    } else {
        for (size_t k = 0; !status && k < layers; k++) {
            uint16_t layer_glyph, palette;
            status = layer_record(p, (size_t)first + k, &layer_glyph, &palette);
            if (!status) status = outline_bounds(&pa, layer_glyph, identity, &box);
        }
    }
    if (status || bounds_empty(box)) goto done;
    fx_font_placement place = fx_font_place(box, scale);
    if (place.width == 0 || place.height == 0) goto done;
    if (place.width > FX_FONT_MAX_SIDE || place.height > FX_FONT_MAX_SIDE) {
        status = TOO_LARGE;
        goto done;
    }
    pa.width = place.width, pa.height = place.height;
    if ((status = canvas_new(&pa, &canvas))) goto done;

    affine base = {scale, 0, 0, -scale, place.offset_x, place.offset_y};
    if (has_root) {
        status = paint_draw(&pa, root, base, canvas, 0);
    } else {
        for (size_t k = 0; !status && k < layers; k++) {
            uint16_t layer_glyph, palette;
            color c;
            status = layer_record(p, (size_t)first + k, &layer_glyph, &palette);
            if (!status) status = color_of(&pa, palette, 1, c);
            if (!status) status = draw_solid_glyph(&pa, layer_glyph, base, c, canvas);
        }
    }
    if (status) goto done;

    size_t n = (size_t)place.width * place.height;
    uint8_t *pixels = mem_alloc(a, n * 4, 1);
    if (!pixels) {
        status = NO_MEMORY;
        goto done;
    }
    for (size_t i = 0; i < n; i++) {
        uint8_t *px = pixels + i * 4;
        float alpha = clamp_(canvas[i][3], 0, 1);
        if (alpha <= 0) {
            px[0] = px[1] = px[2] = px[3] = 0;
            continue;
        }
        for (int k = 0; k < 3; k++) px[k] = to_byte(canvas[i][k] / alpha);
        px[3] = to_byte(alpha);
    }
    bleed(pixels, place.width, place.height);
    bleed(pixels, place.width, place.height);
    out->pixels = pixels;
    out->width = place.width, out->height = place.height;
    out->left = place.left, out->top = place.top;
    *found = 1;
done:
    if (canvas) canvas_free(&pa, canvas);
    fx_font_outline_free(&pa.shape, a);
    return status;
}

/* ---- CBLC and CBDT ------------------------------------------------------------------- */

typedef struct picture {
    view png;
    uint8_t ppem;
    int8_t bearing_x, bearing_y;
} picture;

static int in_strike(const parsed *p, size_t strike, uint16_t glyph, picture *out, int *has) {
    view index = p->cblc;
    size_t record = 8 + strike * 48;
    R32(array_at, index, record);
    R32(subtables, index, record + 8);
    R8(ppem, index, record + 45);
    FROM(array, index, array_at);
    for (size_t k = 0; k < subtables; k++) {
        R16(first, array, k * 8);
        R16(last, array, k * 8 + 2);
        if (glyph < first || glyph > last) continue;
        R32(sub_offset, array, k * 8 + 4);
        FROM(sub, array, sub_offset);
        R16(index_format, sub, 0);
        R16(image_format, sub, 2);
        R32(image_at32, sub, 4);
        size_t image_at = image_at32, place = (size_t)(uint16_t)(glyph - first), start = 0, end = 0;
        view shared;
        int has_shared = 0;
        switch (index_format) {
        case 1: {
            R32(s, sub, 8 + place * 4);
            start = image_at + s;
            R32(e, sub, 8 + (place + 1) * 4);
            end = image_at + e;
            break;
        }
        case 3: {
            R16(s, sub, 8 + place * 2);
            start = image_at + s;
            R16(e, sub, 8 + (place + 1) * 2);
            end = image_at + e;
            break;
        }
        case 2: {
            R32(size, sub, 8);
            TRY(vslice(sub, 12, 8, &shared));
            has_shared = 1;
            start = image_at + place * size;
            end = start + size;
            break;
        }
        case 4: {
            R32(count, sub, 8);
            size_t low = 0, high = count, found = 0;
            int hit = 0;
            while (low < high) {
                size_t middle = low + (high - low) / 2;
                R16(value, sub, 12 + middle * 4);
                if (value < glyph) low = middle + 1;
                else if (value > glyph) high = middle;
                else {
                    found = middle, hit = 1;
                    break;
                }
            }
            if (!hit) return OK;
            R16(s, sub, 12 + found * 4 + 2);
            start = image_at + s;
            R16(e, sub, 12 + (found + 1) * 4 + 2);
            end = image_at + e;
            break;
        }
        case 5: {
            R32(size, sub, 8);
            TRY(vslice(sub, 12, 8, &shared));
            has_shared = 1;
            R32(count, sub, 20);
            size_t n = 0;
            for (; n < count; n++) {
                R16(value, sub, 24 + n * 2);
                if (value == glyph) break;
            }
            if (n == count) return OK;
            start = image_at + n * size;
            end = start + size;
            break;
        }
        default:
            return OK;
        }
        if (end <= start) return OK;
        view image;
        TRY(vslice(p->cbdt, start, end - start, &image));
        uint8_t bx = 0, by = 0;
        if (image_format == 17) {
            R32(length, image, 5);
            TRY(vslice(image, 9, length, &out->png));
            TRY(rd8(image, 2, &bx));
            TRY(rd8(image, 3, &by));
        } else if (image_format == 18) {
            R32(length, image, 8);
            TRY(vslice(image, 12, length, &out->png));
            TRY(rd8(image, 2, &bx));
            TRY(rd8(image, 3, &by));
        } else if (image_format == 19) {
            R32(length, image, 0);
            TRY(vslice(image, 4, length, &out->png));
            if (has_shared) {
                TRY(rd8(shared, 2, &bx));
                TRY(rd8(shared, 3, &by));
            }
        } else {
            return OK;
        }
        out->ppem = ppem;
        out->bearing_x = (int8_t)bx, out->bearing_y = (int8_t)by;
        *has = 1;
        return OK;
    }
    return OK;
}

/* The strike nearest `pixels_per_em` that is at least that big, or the
   biggest there is. */
static int bitmap_find(const parsed *p, uint16_t glyph, float pixels_per_em, picture *out, int *has) {
    *has = 0;
    R32(strikes, p->cblc, 4);
    int have_best = 0;
    size_t best = 0;
    uint8_t best_ppem = 0;
    for (size_t k = 0; k < strikes; k++) {
        size_t record = 8 + k * 48;
        R16(first, p->cblc, record + 40);
        R16(last, p->cblc, record + 42);
        if (glyph < first || glyph > last) continue;
        R8(ppem, p->cblc, record + 45);
        int fits = (float)ppem >= pixels_per_em, best_fits = (float)best_ppem >= pixels_per_em;
        int better = !have_best ? 1 : fits && best_fits ? ppem < best_ppem : fits != best_fits ? fits : ppem > best_ppem;
        if (better) have_best = 1, best = k, best_ppem = ppem;
    }
    if (!have_best) return OK;
    return in_strike(p, best, glyph, out, has);
}

int fx_font_has_color(const fx_font *font, uint16_t glyph) {
    const parsed *p = &font->parsed;
    if (p->has_colr) {
        view root;
        int has;
        uint16_t first, count;
        if (!paint_of(p, glyph, &root, &has)) {
            if (has) return 1;
            if (!layers_of(p, glyph, &first, &count) && count) return 1;
        }
    }
    if (p->has_bitmaps) {
        picture found;
        int has;
        if (!bitmap_find(p, glyph, 0, &found, &has) && has) return 1;
    }
    return 0;
}

/* A picture to a new size: each pixel the coverage-weighted average of the
   old ones under it, in premultiplied colour. */
static void resample(const fx_font_decoded *source, uint8_t *out, uint32_t width, uint32_t height) {
    float sx = (float)source->width / (float)width, sy = (float)source->height / (float)height;
    for (size_t y = 0; y < height; y++) {
        float y0 = (float)y * sy, y1 = y0 + sy;
        for (size_t x = 0; x < width; x++) {
            float x0 = (float)x * sx, x1 = x0 + sx;
            float sum[4] = {0, 0, 0, 0}, weight = 0;
            for (size_t row = (size_t)floorf_(y0); (float)row < y1 && row < source->height; row++) {
                float fy = fmin_(y1, (float)(row + 1)) - fmax_(y0, (float)row);
                for (size_t column = (size_t)floorf_(x0); (float)column < x1 && column < source->width; column++) {
                    float fx = fmin_(x1, (float)(column + 1)) - fmax_(x0, (float)column);
                    float w = fx * fy;
                    const uint8_t *px = source->pixels + (row * source->width + column) * 4;
                    float a = (float)px[3] / 255;
                    for (int c = 0; c < 3; c++) sum[c] += (float)px[c] / 255 * a * w;
                    sum[3] += a * w;
                    weight += w;
                }
            }
            uint8_t *px = out + (y * width + x) * 4;
            float a = weight > 0 ? sum[3] / weight : 0;
            if (a <= 0) {
                px[0] = px[1] = px[2] = px[3] = 0;
                continue;
            }
            for (int c = 0; c < 3; c++) px[c] = (uint8_t)roundf_(clamp_(sum[c] / weight / a, 0, 1) * 255);
            px[3] = (uint8_t)roundf_(clamp_(a, 0, 1) * 255);
        }
    }
    bleed(out, width, height);
}

int fx_font_render_color(const fx_font *font, const allocator *a, uint16_t glyph, float pixels_per_em, const uint8_t foreground[4],
                         fx_font_decode_fn decode, void *decode_context, fx_font_colored *out, int *found) {
    const parsed *p = &font->parsed;
    memset(out, 0, sizeof *out);
    *found = 0;
    float scale = fx_font_scale_for(font, pixels_per_em);
    uint16_t advance;
    TRY(fx_font_advance(font, glyph, &advance));
    float pen = (float)advance * scale;
    if (p->has_colr) {
        TRY(colr_render(font, a, glyph, scale, foreground, out, found));
        if (*found) return out->advance = pen, OK;
    }
    if (!decode || !p->has_bitmaps) return OK;
    picture pic;
    int has;
    TRY(bitmap_find(p, glyph, pixels_per_em, &pic, &has));
    if (!has) return OK;
    fx_font_decoded source = {NULL, 0, 0, 0};
    if (decode(decode_context, a, pic.png.data, pic.png.len, &source)) return BAD_PICTURE;
    int status = OK;
    if (source.width == 0 || source.height == 0 || source.len < (size_t)source.width * source.height * 4) {
        status = BAD_PICTURE;
    } else {
        float k = pixels_per_em / (float)(pic.ppem > 1 ? pic.ppem : 1);
        uint32_t width = (uint32_t)roundf_((float)source.width * k), height = (uint32_t)roundf_((float)source.height * k);
        if (width < 1) width = 1;
        if (height < 1) height = 1;
        if (width > FX_FONT_MAX_SIDE || height > FX_FONT_MAX_SIDE) {
            status = TOO_LARGE;
        } else if (!(out->pixels = mem_alloc(a, (size_t)width * height * 4, 1))) {
            status = NO_MEMORY;
        } else {
            resample(&source, out->pixels, width, height);
            out->width = width, out->height = height;
            out->left = (int32_t)roundf_((float)pic.bearing_x * k);
            out->top = (int32_t)roundf_((float)pic.bearing_y * k);
            out->advance = pen;
            *found = 1;
        }
    }
    mem_free(a, source.pixels, source.len, 1);
    return status;
}
