/* SPDX-License-Identifier: MIT OR Apache-2.0 */
/* Fluxion Font - the rasteriser and plain glyph rendering. */
#include "internal.h"

/* ---- the rasteriser: signed-area accumulation, after font-rs ------------- */

/* The area is zeroed a row at a time as the pen reaches it: [lo, hi) are the
   rows it has, and the rows outside them are not read. */
typedef struct pen {
    float *area;
    size_t len;
    uint32_t stride, height, lo, hi;
} pen;

static void pen_zero(pen *p, uint32_t from, uint32_t to) {
    memset(p->area + (size_t)from * p->stride, 0, (size_t)(to - from) * p->stride * sizeof(float));
}

/* Row y in reach, and the row after it: a span that ends on the last column
   adds to the next row's first. */
static inline void pen_reach(pen *p, uint32_t y) {
    uint32_t bottom = y + 2 < p->height ? y + 2 : p->height;
    if (p->lo == p->hi) {
        pen_zero(p, y, bottom);
        p->lo = y, p->hi = bottom;
        return;
    }
    if (y < p->lo) pen_zero(p, y, p->lo), p->lo = y;
    if (bottom > p->hi) pen_zero(p, p->hi, bottom), p->hi = bottom;
}

static inline void pen_add(pen *p, size_t index, float value) {
    if (index < p->len) p->area[index] += value;
}

static void pen_span(pen *p, uint32_t y, float x0_in, float x1_in, float d, float middle) {
    pen_reach(p, y);
    uint32_t start = p->stride * y;
    float limit = (float)(p->stride - 1);
    float x0 = clamp_(x0_in, 0, limit);
    float x1 = clamp_(x1_in, 0, limit);
    float x0_floor = floorf_(x0);
    uint32_t x0_index = (uint32_t)x0_floor;
    float x1_ceil = ceilf_(x1);
    uint32_t x1_index = (uint32_t)x1_ceil;

    if (x1_index <= x0_index + 1) {
        float fraction = clamp_(middle, 0, limit) - x0_floor;
        pen_add(p, start + x0_index, d * (1.0f - fraction));
        pen_add(p, start + x0_index + 1, d * fraction);
        return;
    }
    float inverse = 1.0f / (x1 - x0);
    float x0_fraction = x0 - x0_floor;
    float first = 0.5f * inverse * (1.0f - x0_fraction) * (1.0f - x0_fraction);
    float x1_fraction = x1 - x1_ceil + 1.0f;
    float last = 0.5f * inverse * x1_fraction * x1_fraction;

    pen_add(p, start + x0_index, d * first);
    if (x1_index == x0_index + 2) {
        pen_add(p, start + x0_index + 1, d * (1.0f - first - last));
    } else {
        float second = inverse * (1.5f - x0_fraction);
        pen_add(p, start + x0_index + 1, d * (second - first));
        for (uint32_t i = x0_index + 2; i < x1_index - 1; i++) pen_add(p, start + i, d * inverse);
        float before_last = second + (float)(x1_index - x0_index - 3) * inverse;
        pen_add(p, start + x1_index - 1, d * (1.0f - before_last - last));
    }
    pen_add(p, start + x1_index, d * last);
}

static void pen_line(pen *p, point from, point to) {
    if (from.y == to.y) return;
    float direction;
    point p0, p1;
    if (from.y < to.y) {
        direction = 1.0f, p0 = from, p1 = to;
    } else {
        direction = -1.0f, p0 = to, p1 = from;
    }
    float dxdy = (p1.x - p0.x) / (p1.y - p0.y);
    float x = p0.x;
    uint32_t y = p0.y < 0 ? 0 : (uint32_t)p0.y;
    if (p0.y < 0) x -= p0.y * dxdy;
    uint32_t last = p1.y < 0 ? 0 : p1.y >= (float)p->height ? p->height : (uint32_t)ceilf_(p1.y);
    uint32_t end = last < p->height ? last : p->height;
    for (; y < end; y++) {
        float row = (float)y;
        float dy = fmin_(row + 1, p1.y) - fmax_(row, p0.y);
        float x_next = x + dxdy * dy;
        float d = dy * direction;
        pen_span(p, y, fmin_(x, x_next), fmax_(x, x_next), d, (x + x_next) * 0.5f);
        x = x_next;
    }
}

static const float flatness = 3.0f;

static void pen_quadratic(pen *p, point from, point control, point to) {
    float dev_x = from.x - 2 * control.x + to.x;
    float dev_y = from.y - 2 * control.y + to.y;
    float deviation = dev_x * dev_x + dev_y * dev_y;
    if (deviation < 0.333f) {
        pen_line(p, from, to);
        return;
    }
    uint32_t steps = (uint32_t)(1 + floorf_(sqrtf_(sqrtf_(flatness * deviation))));
    uint32_t count = steps < 64 ? steps : 64;
    point previous = from;
    for (uint32_t i = 1; i < count + 1; i++) {
        float t = (float)i / (float)count;
        float one_minus = 1 - t;
        float a = one_minus * one_minus, b = 2 * one_minus * t, c = t * t;
        point next = pt(a * from.x + b * control.x + c * to.x, a * from.y + b * control.y + c * to.y);
        pen_line(p, previous, next);
        previous = next;
    }
}

static void pen_cubic(pen *p, point from, point c1, point c2, point to) {
    float d1x = from.x - 2 * c1.x + c2.x;
    float d1y = from.y - 2 * c1.y + c2.y;
    float d2x = c1.x - 2 * c2.x + to.x;
    float d2y = c1.y - 2 * c2.y + to.y;
    float deviation = 9 * fmax_(d1x * d1x + d1y * d1y, d2x * d2x + d2y * d2y);
    if (deviation < 0.333f) {
        pen_line(p, from, to);
        return;
    }
    uint32_t steps = (uint32_t)(1 + floorf_(sqrtf_(sqrtf_(flatness * deviation))));
    uint32_t count = steps < 64 ? steps : 64;
    point previous = from;
    for (uint32_t i = 1; i < count + 1; i++) {
        float t = (float)i / (float)count;
        float one_minus = 1 - t;
        float a = one_minus * one_minus * one_minus;
        float b = 3 * one_minus * one_minus * t;
        float c = 3 * one_minus * t * t;
        float d = t * t * t;
        point next = pt(a * from.x + b * c1.x + c * c2.x + d * to.x, a * from.y + b * c1.y + c * c2.y + d * to.y);
        pen_line(p, previous, next);
        previous = next;
    }
}

/* Rasterise into `pixels` (width * height), with `area` as scratch of
   (width + 1) * height floats. */
static void raster_into(const outline *shape, uint32_t width, uint32_t height, float *area, uint8_t *pixels) {
    uint32_t stride = width + 1;
    size_t len = (size_t)stride * height;
    pen p = {area, len, stride, height, 0, 0};
    point at = zero, start = zero;
    for (size_t i = 0; i < shape->len; i++) {
        const command *c = &shape->commands[i];
        switch (c->kind) {
        case FX_FONT_MOVE:
            pen_line(&p, at, start);
            at = start = c->p[0];
            break;
        case FX_FONT_LINE:
            pen_line(&p, at, c->p[0]);
            at = c->p[0];
            break;
        case FX_FONT_QUADRATIC:
            pen_quadratic(&p, at, c->p[0], c->p[1]);
            at = c->p[1];
            break;
        case FX_FONT_CUBIC:
            pen_cubic(&p, at, c->p[0], c->p[1], c->p[2]);
            at = c->p[2];
            break;
        default:
            pen_line(&p, at, start);
            at = start;
            break;
        }
    }
    pen_line(&p, at, start);

    /* Above the rows drawn the running sum is zero; below them it is what
       the last row left, the same in every pixel. */
    float sum = 0;
    memset(pixels, 0, (size_t)p.lo * width);
    for (uint32_t y = p.lo; y < p.hi; y++) {
        const float *source = area + (size_t)y * stride;
        uint8_t *target = pixels + (size_t)y * width;
        for (uint32_t x = 0; x < width; x++) {
            sum += source[x];
            target[x] = (uint8_t)roundf_(fmin_(fabsf_(sum), 1.0f) * 255.0f);
        }
        sum += source[width];
    }
    memset(pixels + (size_t)p.hi * width, (uint8_t)roundf_(fmin_(fabsf_(sum), 1.0f) * 255.0f), (size_t)(height - p.hi) * width);
}

int fx_font_rasterize(const allocator *a, const outline *shape, uint32_t width, uint32_t height, uint8_t **pixels) {
    *pixels = NULL;
    if (width == 0 || height == 0) return OK;
    size_t area_size = ((size_t)width + 1) * height * sizeof(float);
    float *area = mem_alloc(a, area_size, _Alignof(float));
    if (!area) return NO_MEMORY;
    uint8_t *out = mem_alloc(a, (size_t)width * height, 1);
    if (out) raster_into(shape, width, height, area, out);
    mem_free(a, area, area_size, _Alignof(float));
    if (!out) return NO_MEMORY;
    *pixels = out;
    return OK;
}

fx_font_placement fx_font_place(fx_font_bounds bounds, float scale) {
    fx_font_placement p = {scale, 0, 0, 0, 0, 0, 0};
    if (bounds_empty(bounds)) return p;
    float left = floorf_(bounds.min_x * scale);
    float right = ceilf_(bounds.max_x * scale);
    float top = floorf_(-bounds.max_y * scale);
    float bottom = ceilf_(-bounds.min_y * scale);
    p.width = (uint32_t)fmax_(0, right - left);
    p.height = (uint32_t)fmax_(0, bottom - top);
    p.offset_x = -left;
    p.offset_y = -top;
    p.left = (int32_t)left;
    p.top = (int32_t)-top;
    return p;
}

void fx_font_placement_apply(const fx_font_placement *p, outline *o) {
    fx_font_outline_transform(o, p->scale, -p->scale, p->offset_x, p->offset_y);
}

/* ---- rendering ---------------------------------------------------------------------- */

int fx_font_render(const fx_font *font, const allocator *a, uint16_t glyph, float scale, fx_font_rendered *out) {
    memset(out, 0, sizeof *out);
    uint16_t advance;
    TRY(fx_font_advance(font, glyph, &advance));
    out->advance = (float)advance * scale;
    outline shape = {0};
    int status = fx_font_outline_of(font, a, glyph, &shape);
    if (!status && shape.len > 0) {
        fx_font_placement place = fx_font_place(fx_font_outline_bounds(&shape), scale);
        fx_font_placement_apply(&place, &shape);
        status = fx_font_rasterize(a, &shape, place.width, place.height, &out->pixels);
        if (!status && out->pixels) {
            out->width = place.width, out->height = place.height;
            out->left = place.left, out->top = place.top;
        }
    }
    fx_font_outline_free(&shape, a);
    return status;
}

