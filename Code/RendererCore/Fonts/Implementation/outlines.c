/* SPDX-License-Identifier: MIT OR Apache-2.0 */
/* Fluxion Font - outlines: building, transforming, and reading them from glyf and CFF. */
#include "internal.h"

static int reserve(const allocator *a, outline *o, size_t need) {
    if (need <= o->capacity) return OK;
    size_t cap = o->capacity;
    while (cap < need) cap += cap / 2 + 8;
    void *p = a->realloc(a->context, o->commands, o->capacity * sizeof(command), cap * sizeof(command), _Alignof(command));
    if (!p) return NO_MEMORY;
    o->commands = p;
    o->capacity = cap;
    return OK;
}

static int push(const allocator *a, outline *o, uint32_t kind, point p0, point p1, point p2) {
    TRY(reserve(a, o, o->len + 1));
    command *c = &o->commands[o->len++];
    c->kind = kind;
    c->p[0] = p0;
    c->p[1] = p1;
    c->p[2] = p2;
    return OK;
}

void fx_font_outline_free(outline *o, const allocator *a) {
    mem_free(a, o->commands, o->capacity * sizeof(command), _Alignof(command));
    o->commands = NULL;
    o->len = o->capacity = 0;
}


fx_font_bounds fx_font_outline_bounds(const outline *o) {
    fx_font_bounds box = empty_bounds;
    for (size_t i = 0; i < o->len; i++)
        for (int k = 0; k < points_of(o->commands[i].kind); k++) include(&box, o->commands[i].p[k]);
    return box;
}

size_t fx_font_outline_contours(const outline *o) {
    size_t n = 0;
    for (size_t i = 0; i < o->len; i++) n += o->commands[i].kind == FX_FONT_MOVE;
    return n;
}

void fx_font_outline_transform(outline *o, float sx, float sy, float ox, float oy) {
    for (size_t i = 0; i < o->len; i++)
        for (int k = 0; k < points_of(o->commands[i].kind); k++) {
            point *p = &o->commands[i].p[k];
            *p = pt(p->x * sx + ox, p->y * sy + oy);
        }
}

void fx_font_outline_affine(outline *o, float a, float b, float c, float d, float dx, float dy) {
    for (size_t i = 0; i < o->len; i++)
        for (int k = 0; k < points_of(o->commands[i].kind); k++) {
            point *p = &o->commands[i].p[k];
            *p = pt(a * p->x + c * p->y + dx, b * p->x + d * p->y + dy);
        }
}

int fx_font_outline_append(outline *o, const allocator *a, const outline *other) {
    TRY(reserve(a, o, o->len + other->len));
    if (other->len) memcpy(o->commands + o->len, other->commands, other->len * sizeof(command));
    o->len += other->len;
    return OK;
}

/* Building an outline a contour at a time, with TrueType's implied points. */
typedef struct builder {
    outline *out;
    const allocator *a;
    point start, at, pending;
    int has_pending, open;
} builder;

static builder builder_init(const allocator *a, outline *out) {
    builder b = {out, a, {0, 0}, {0, 0}, {0, 0}, 0, 0};
    return b;
}
static int b_flush(builder *b, point next) {
    if (!b->has_pending) return OK;
    b->has_pending = 0;
    TRY(push(b->a, b->out, FX_FONT_QUADRATIC, b->pending, next, zero));
    b->at = next;
    return OK;
}
static int b_close(builder *b) {
    if (!b->open) return OK;
    TRY(b_flush(b, b->start));
    TRY(push(b->a, b->out, FX_FONT_CLOSE, zero, zero, zero));
    b->at = b->start;
    b->has_pending = 0;
    b->open = 0;
    return OK;
}
static int b_move(builder *b, point p) {
    TRY(b_close(b));
    TRY(push(b->a, b->out, FX_FONT_MOVE, p, zero, zero));
    b->start = b->at = p;
    b->open = 1;
    return OK;
}
static int b_line(builder *b, point p) {
    TRY(b_flush(b, p));
    TRY(push(b->a, b->out, FX_FONT_LINE, p, zero, zero));
    b->at = p;
    return OK;
}
static int b_control(builder *b, point c) {
    if (b->has_pending) {
        point between = midpoint(b->pending, c);
        TRY(push(b->a, b->out, FX_FONT_QUADRATIC, b->pending, between, zero));
        b->at = between;
    }
    b->pending = c;
    b->has_pending = 1;
    return OK;
}
static int b_cubic(builder *b, point c1, point c2, point p) {
    TRY(b_flush(b, c1));
    TRY(push(b->a, b->out, FX_FONT_CUBIC, c1, c2, p));
    b->at = p;
    return OK;
}
static int b_curve(builder *b, point p) {
    if (b->has_pending) {
        TRY(push(b->a, b->out, FX_FONT_QUADRATIC, b->pending, p, zero));
        b->has_pending = 0;
    } else {
        TRY(push(b->a, b->out, FX_FONT_LINE, p, zero, zero));
    }
    b->at = p;
    return OK;
}

/* ---- glyf ------------------------------------------------------------------------- */

#define MAX_COMPOSITE_DEPTH 8

typedef struct vertex {
    float x, y;
    int on_curve;
} vertex;

static int emit_contour(builder *b, const vertex *ring, size_t n) {
    if (n == 0) return OK;
    point start;
    size_t offset;
    if (ring[0].on_curve) {
        start = pt(ring[0].x, ring[0].y), offset = 1;
    } else if (ring[n - 1].on_curve) {
        start = pt(ring[n - 1].x, ring[n - 1].y), offset = 0;
    } else {
        start = midpoint(pt(ring[n - 1].x, ring[n - 1].y), pt(ring[0].x, ring[0].y)), offset = 0;
    }
    TRY(b_move(b, start));
    for (size_t i = 0; i < n; i++) {
        const vertex *v = &ring[(offset + i) % n];
        if (v->on_curve) TRY(b_curve(b, pt(v->x, v->y)));
        else TRY(b_control(b, pt(v->x, v->y)));
    }
    return b_close(b);
}

static int read_simple_with(const allocator *a, view data, uint16_t contours, outline *out, size_t point_count, size_t at, uint8_t *flags, vertex *points) {
    size_t i = 0;
    while (i < point_count) {
        R8(flag, data, at);
        at++;
        flags[i++] = flag;
        if (flag & 8) {
            R8(times, data, at);
            at++;
            for (; times > 0 && i < point_count; times--) flags[i++] = flag;
        }
    }
    int32_t x = 0;
    for (i = 0; i < point_count; i++) {
        uint8_t flag = flags[i];
        if (flag & 2) {
            R8(magnitude, data, at);
            at++;
            x += flag & 0x10 ? (int32_t)magnitude : -(int32_t)magnitude;
        } else if (!(flag & 0x10)) {
            R16(delta, data, at);
            at += 2;
            x += (int16_t)delta;
        }
        points[i].x = (float)x;
        points[i].y = 0;
        points[i].on_curve = flag & 1;
    }
    int32_t y = 0;
    for (i = 0; i < point_count; i++) {
        uint8_t flag = flags[i];
        if (flag & 4) {
            R8(magnitude, data, at);
            at++;
            y += flag & 0x20 ? (int32_t)magnitude : -(int32_t)magnitude;
        } else if (!(flag & 0x20)) {
            R16(delta, data, at);
            at += 2;
            y += (int16_t)delta;
        }
        points[i].y = (float)y;
    }
    builder b = builder_init(a, out);
    size_t first = 0;
    for (size_t contour = 0; contour < contours; contour++) {
        R16(last, data, 10 + contour * 2);
        if (last < first || last >= point_count) return MALFORMED;
        TRY(emit_contour(&b, points + first, last + 1 - first));
        first = (size_t)last + 1;
    }
    return b_close(&b);
}

static int read_simple(const allocator *a, view data, uint16_t contours, outline *out) {
    if (contours == 0) return OK;
    R16(last_end, data, 10 + (uint16_t)((contours - 1) * 2));
    size_t point_count = (size_t)last_end + 1;
    R16(instructions, data, 10 + (size_t)contours * 2);
    size_t at = 10 + (size_t)contours * 2 + 2 + instructions;
    uint8_t inline_flags[256];
    vertex inline_points[256];
    if (point_count <= 256) return read_simple_with(a, data, contours, out, point_count, at, inline_flags, inline_points);
    uint8_t *flags = mem_alloc(a, point_count, 1);
    if (!flags) return NO_MEMORY;
    vertex *points = mem_alloc(a, point_count * sizeof(vertex), _Alignof(vertex));
    int status = points ? read_simple_with(a, data, contours, out, point_count, at, flags, points) : NO_MEMORY;
    if (points) mem_free(a, points, point_count * sizeof(vertex), _Alignof(vertex));
    mem_free(a, flags, point_count, 1);
    return status;
}

static int glyf_read(const parsed *p, const allocator *a, uint16_t glyph, outline *out, int depth);

static int read_composite(const parsed *p, const allocator *a, view data, outline *out, int depth) {
    outline part = {0};
    size_t at = 10;
    int status = OK;
    for (;;) {
        uint16_t flags, index;
        if ((status = rd16(data, at, &flags)) || (status = rd16(data, at + 2, &index))) break;
        at += 4;
        float dx = 0, dy = 0;
        if (flags & 1) {
            uint16_t ra, rb;
            if ((status = rd16(data, at, &ra)) || (status = rd16(data, at + 2, &rb))) break;
            at += 4;
            if (flags & 2) dx = (float)(int16_t)ra, dy = (float)(int16_t)rb;
        } else {
            uint8_t ra, rb;
            if ((status = rd8(data, at, &ra)) || (status = rd8(data, at + 1, &rb))) break;
            at += 2;
            if (flags & 2) dx = (float)(int8_t)ra, dy = (float)(int8_t)rb;
        }
        float xx = 1, xy = 0, yx = 0, yy = 1;
        if (flags & 8) {
            if ((status = rdf2(data, at, &xx))) break;
            at += 2;
            yy = xx;
        } else if (flags & 0x40) {
            if ((status = rdf2(data, at, &xx)) || (status = rdf2(data, at + 2, &yy))) break;
            at += 4;
        } else if (flags & 0x80) {
            if ((status = rdf2(data, at, &xx)) || (status = rdf2(data, at + 2, &xy)) || (status = rdf2(data, at + 4, &yx)) ||
                (status = rdf2(data, at + 6, &yy)))
                break;
            at += 8;
        }
        part.len = 0;
        if ((status = glyf_read(p, a, index, &part, depth + 1))) break;
        fx_font_outline_affine(&part, xx, xy, yx, yy, dx, dy);
        if ((status = fx_font_outline_append(out, a, &part))) break;
        if (!(flags & 0x20)) break;
    }
    fx_font_outline_free(&part, a);
    return status;
}

static int glyf_read(const parsed *p, const allocator *a, uint16_t glyph, outline *out, int depth) {
    if (depth > MAX_COMPOSITE_DEPTH) return MALFORMED;
    if (glyph >= p->glyph_count) return OK;
    uint32_t start, end;
    if (p->long_loca) {
        TRY(rd32(p->loca, (size_t)glyph * 4, &start));
        TRY(rd32(p->loca, (size_t)glyph * 4 + 4, &end));
    } else {
        uint16_t s, e;
        TRY(rd16(p->loca, (size_t)glyph * 2, &s));
        TRY(rd16(p->loca, (size_t)glyph * 2 + 2, &e));
        start = (uint32_t)s * 2, end = (uint32_t)e * 2;
    }
    if (end <= start) return OK;
    view data;
    TRY(vslice(p->glyf, start, end - start, &data));
    if (data.len < 10) return MALFORMED;
    RI16(contours, data, 0);
    if (contours >= 0) return read_simple(a, data, (uint16_t)contours, out);
    return read_composite(p, a, data, out, depth);
}

/* ---- CFF --------------------------------------------------------------------------- */

typedef fx_font_cff_index cff_index;
static const cff_index empty_index = {{0}, {0}, 0, 1};

static int index_offset(const cff_index *x, size_t i, size_t *out) {
    size_t value = 0;
    for (size_t b = 0; b < x->offset_size; b++) {
        R8(byte, x->offsets, i * x->offset_size + b);
        value = value << 8 | byte;
    }
    *out = value;
    return OK;
}

static int index_parse(view t, size_t at, cff_index *out, size_t *end) {
    R16(count, t, at);
    if (count == 0) {
        *out = empty_index;
        *end = at + 2;
        return OK;
    }
    R8(offset_size, t, at + 2);
    if (offset_size < 1 || offset_size > 4) return MALFORMED;
    cff_index x = {{0}, {0}, count, offset_size};
    TRY(vslice(t, at + 3, ((size_t)count + 1) * offset_size, &x.offsets));
    size_t data_at = at + 3 + x.offsets.len;
    size_t last;
    TRY(index_offset(&x, count, &last));
    if (last < 1) return MALFORMED;
    TRY(vslice(t, data_at, last - 1, &x.data));
    *out = x;
    if (end) *end = data_at + last - 1;
    return OK;
}

static int index_get(const cff_index *x, size_t i, view *out) {
    if (i >= x->count) return OOB;
    size_t start, end;
    TRY(index_offset(x, i, &start));
    TRY(index_offset(x, i + 1, &end));
    if (start < 1 || end < start) return MALFORMED;
    return vslice(x->data, start - 1, end - start, out);
}

/* A DICT, one operator at a time. */
typedef struct dict {
    view v;
    size_t at;
    double operands[48];
    size_t count;
    uint16_t op;
} dict;

static int dict_push(dict *d, double value) {
    if (d->count >= 48) return MALFORMED;
    d->operands[d->count++] = value;
    return OK;
}

static const double powers_of_ten[23] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
                                         1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};

/* A big unsigned number, 32 bits a limb, least first: 1536 bits hold
   any real 48 characters can spell, after the shifts below. */
typedef struct big { uint32_t n, d[48]; } big;

static void big_mul_add(big *b, uint32_t m, uint32_t add) {
    uint64_t carry = add;
    for (uint32_t i = 0; i < b->n; i++) {
        carry += (uint64_t)b->d[i] * m;
        b->d[i] = (uint32_t)carry;
        carry >>= 32;
    }
    if (carry) b->d[b->n++] = (uint32_t)carry;
}

static int big_bits(const big *b) {
    int bits = 32 * ((int)b->n - 1);
    for (uint32_t top = b->d[b->n - 1]; top; top >>= 1) bits++;
    return bits;
}

static void big_shl(big *b, uint32_t s) {
    uint32_t words = s / 32, bits = s % 32, n = b->n + words + 1;
    for (uint32_t i = n; i-- > 0;) {
        uint64_t hi = i >= words && i - words < b->n ? b->d[i - words] : 0;
        uint64_t lo = bits && i >= words + 1 && i - words - 1 < b->n ? b->d[i - words - 1] : 0;
        b->d[i] = (uint32_t)((hi << bits) | (lo >> (32 - bits)));
    }
    for (b->n = n; b->n && !b->d[b->n - 1];) b->n--;
}

static void big_shr1(big *b) {
    for (uint32_t i = 0; i < b->n; i++) b->d[i] = b->d[i] >> 1 | (i + 1 < b->n ? b->d[i + 1] << 31 : 0);
    while (b->n && !b->d[b->n - 1]) b->n--;
}

/* a -= b when a >= b; says whether it did. */
static int big_take(big *a, const big *b) {
    if (a->n < b->n) return 0;
    if (a->n == b->n)
        for (uint32_t i = a->n; i-- > 0;)
            if (a->d[i] != b->d[i]) {
                if (a->d[i] < b->d[i]) return 0;
                break;
            }
    int64_t borrow = 0;
    for (uint32_t i = 0; i < a->n; i++) {
        int64_t v = (int64_t)a->d[i] - (i < b->n ? b->d[i] : 0) - borrow;
        borrow = v < 0;
        a->d[i] = (uint32_t)v;
    }
    while (a->n && !a->d[a->n - 1]) a->n--;
    return 1;
}

/* digits * 10^exp10, correctly rounded to a double, ties to even. */
static double big_real(const char *d, int nd, int exp10) {
    big num = {1, {0}}, den = {1, {1}};
    for (int i = 0; i < nd; i++) big_mul_add(&num, 10, (uint32_t)(d[i] - '0'));
    for (int i = 0; i < (exp10 < 0 ? -exp10 : exp10); i++) big_mul_add(exp10 < 0 ? &den : &num, 10, 0);
    /* A quotient of 54 to 56 bits: 53 for the double and one to round by. */
    int e2 = big_bits(&num) - big_bits(&den) - 55;
    big_shl(e2 < 0 ? &num : &den, (uint32_t)(e2 < 0 ? -e2 : e2));
    big_shl(&den, 56);
    uint64_t q = 0;
    for (int bit = 56; bit >= 0; bit--, big_shr1(&den))
        if (big_take(&num, &den)) q |= (uint64_t)1 << bit;
    int sticky = num.n != 0;
    for (; q >> 54; e2++) sticky |= (int)(q & 1), q >>= 1;
    /* q * 2^e2: drop to the double's last bit, or the subnormals'. */
    int te = e2 + 1 < -1074 ? -1074 : e2 + 1, drop = te - e2;
    uint64_t m = drop >= 64 ? 0 : q >> drop, round = drop >= 64 ? 0 : q >> (drop - 1) & 1;
    sticky |= drop >= 64 ? q != 0 : (q & (((uint64_t)1 << (drop - 1)) - 1)) != 0;
    if (round && (sticky || (m & 1))) m++;
    if (m >> 53) m >>= 1, te++;
    uint64_t bits = m >> 52 ? (te + 1075 >= 2047 ? (uint64_t)2047 << 52 : (uint64_t)(te + 1075) << 52 | (m & 0xFFFFFFFFFFFFF)) : m;
    double v;
    memcpy(&v, &bits, 8);
    return v;
}

/* The text a real's nibbles spell, read the way Zig's parseFloat reads it:
   a sign, digits with at most one point, then E, an optional minus and
   digits; correctly rounded. */
static int parse_real(const char *s, size_t n, double *out) {
    char d[48];
    int nd = 0, any = 0, negative = n && s[0] == '-';
    int64_t exp10 = 0;
    size_t i = (size_t)negative;
    for (; i < n && s[i] >= '0' && s[i] <= '9'; i++, any = 1)
        if (nd || s[i] != '0') d[nd++] = s[i];
    if (i < n && s[i] == '.')
        for (i++; i < n && s[i] >= '0' && s[i] <= '9'; i++, any = 1, exp10--)
            if (nd || s[i] != '0') d[nd++] = s[i];
    if (!any) return MALFORMED;
    if (i < n && s[i] == 'E') {
        int minus = ++i < n && s[i] == '-';
        i += (size_t)minus;
        if (i >= n || s[i] < '0' || s[i] > '9') return MALFORMED;
        int64_t e = 0;
        for (; i < n && s[i] >= '0' && s[i] <= '9'; i++)
            if (e < 0x10000000) e = 10 * e + (s[i] - '0');
        exp10 += minus ? -e : e;
    }
    if (i != n) return MALFORMED;
    while (nd && d[nd - 1] == '0') nd--, exp10++;
    double v = 0;
    if (!nd || nd + exp10 < -323) v = 0;
    else if (nd + exp10 > 309) v = __builtin_inf();
    else if (nd <= 15 && exp10 >= -22 && exp10 <= 22) {
        uint64_t m = 0;
        for (int k = 0; k < nd; k++) m = m * 10 + (uint64_t)(d[k] - '0');
        v = exp10 < 0 ? (double)m / powers_of_ten[-exp10] : (double)m * powers_of_ten[exp10];
    } else v = big_real(d, nd, (int)exp10);
    *out = negative ? -v : v;
    return OK;
}

static int dict_real(dict *d, double *out) {
    char text[48];
    size_t length = 0;
    for (;;) {
        R8(byte, d->v, d->at);
        d->at++;
        for (int half = 0; half < 2; half++) {
            int nibble = half ? byte & 0xF : byte >> 4;
            char piece[2];
            size_t n = 1;
            if (nibble <= 9) piece[0] = (char)('0' + nibble);
            else if (nibble == 0xa) piece[0] = '.';
            else if (nibble == 0xb) piece[0] = 'E';
            else if (nibble == 0xc) piece[0] = 'E', piece[1] = '-', n = 2;
            else if (nibble == 0xe) piece[0] = '-';
            else if (nibble == 0xf) return parse_real(text, length, out);
            else return MALFORMED;
            if (length + n > sizeof text) return MALFORMED;
            memcpy(text + length, piece, n);
            length += n;
        }
    }
}

/* The next operator, with its operands in d->operands; *has = 0 at the end. */
static int dict_next(dict *d, int *has) {
    d->count = 0;
    *has = 0;
    while (d->at < d->v.len) {
        R8(b0, d->v, d->at);
        d->at++;
        if (b0 <= 21) {
            d->op = b0;
            if (b0 == 12) {
                R8(b1, d->v, d->at);
                d->at++;
                d->op = (uint16_t)(1200 + b1);
            }
            *has = 1;
            return OK;
        }
        double value;
        if (b0 == 28) {
            R16(raw, d->v, d->at);
            d->at += 2;
            value = (int16_t)raw;
        } else if (b0 == 29) {
            R32(raw, d->v, d->at);
            d->at += 4;
            value = (int32_t)raw;
        } else if (b0 == 30) {
            TRY(dict_real(d, &value));
        } else if (b0 >= 32 && b0 <= 246) {
            value = (int32_t)b0 - 139;
        } else if (b0 >= 247 && b0 <= 250) {
            R8(b1, d->v, d->at);
            d->at++;
            value = ((int32_t)b0 - 247) * 256 + b1 + 108;
        } else if (b0 >= 251 && b0 <= 254) {
            R8(b1, d->v, d->at);
            d->at++;
            value = -((int32_t)b0 - 251) * 256 - b1 - 108;
        } else {
            return MALFORMED;
        }
        TRY(dict_push(d, value));
    }
    return OK;
}

static int operand(const dict *d, size_t i, uint32_t *out) {
    if (i >= d->count) return MALFORMED;
    double v = d->operands[i];
    if (v < 0 || v > 4294967295.0 || v != __builtin_trunc(v)) return MALFORMED;
    *out = (uint32_t)v;
    return OK;
}

typedef struct top_dict {
    uint32_t char_strings, private_size, private_offset, charset, charstring_type, fd_array, fd_select;
    int has_char_strings, has_private, cid, has_fd_array, has_fd_select;
} top_dict;

static int top_dict_parse(view v, top_dict *top) {
    memset(top, 0, sizeof *top);
    top->charstring_type = 2;
    dict d;
    d.v = v, d.at = 0;
    for (;;) {
        int has;
        TRY(dict_next(&d, &has));
        if (!has) return OK;
        switch (d.op) {
        case 15: TRY(operand(&d, 0, &top->charset)); break;
        case 17: TRY(operand(&d, 0, &top->char_strings)); top->has_char_strings = 1; break;
        case 18:
            TRY(operand(&d, 0, &top->private_size));
            TRY(operand(&d, 1, &top->private_offset));
            top->has_private = 1;
            break;
        case 1206: TRY(operand(&d, 0, &top->charstring_type)); break;
        case 1230: top->cid = 1; break;
        case 1236: TRY(operand(&d, 0, &top->fd_array)); top->has_fd_array = 1; break;
        case 1237: TRY(operand(&d, 0, &top->fd_select)); top->has_fd_select = 1; break;
        default: break;
        }
    }
}

static int local_subrs(view t, uint32_t offset, uint32_t size, cff_index *out) {
    view v;
    TRY(vslice(t, offset, size, &v));
    dict d;
    d.v = v, d.at = 0;
    int has_subrs = 0;
    uint32_t subrs = 0;
    for (;;) {
        int has;
        TRY(dict_next(&d, &has));
        if (!has) break;
        if (d.op == 19) {
            TRY(operand(&d, 0, &subrs));
            has_subrs = 1;
        }
    }
    if (!has_subrs) return *out = empty_index, OK;
    return index_parse(t, (uint32_t)(offset + subrs), out, NULL);
}

int fx_font__cff_parse(parsed *p, view t) {
    R8(major, t, 0);
    if (major != 1) return MALFORMED;
    R8(header_size, t, 2);
    cff_index names, top_dicts, strings, global;
    size_t names_end, top_end, strings_end, global_end;
    TRY(index_parse(t, header_size, &names, &names_end));
    TRY(index_parse(t, names_end, &top_dicts, &top_end));
    TRY(index_parse(t, top_end, &strings, &strings_end));
    TRY(index_parse(t, strings_end, &global, &global_end));
    if (top_dicts.count < 1) return MALFORMED;
    view top_view;
    TRY(index_get(&top_dicts, 0, &top_view));
    top_dict top;
    TRY(top_dict_parse(top_view, &top));
    if (top.charstring_type != 2) return MALFORMED;
    if (!top.has_char_strings) return MALFORMED;
    TRY(index_parse(t, top.char_strings, &p->cff_char_strings, NULL));
    p->cff = t;
    p->cff_global_subrs = global;
    p->cff_local_subrs = empty_index;
    p->cff_cid = 0;
    p->cff_charset = top.charset;
    if (top.cid) {
        if (!top.has_fd_array || !top.has_fd_select) return MALFORMED;
        TRY(vfrom(t, top.fd_select, &p->cff_fd_select));
        TRY(index_parse(t, top.fd_array, &p->cff_fd_array, NULL));
        p->cff_cid = 1;
    } else if (top.has_private) {
        TRY(local_subrs(t, top.private_offset, top.private_size, &p->cff_local_subrs));
    }
    return OK;
}

static int fd_select(view t, uint16_t glyph, uint8_t *out) {
    R8(format, t, 0);
    if (format == 0) return rd8(t, 1 + (size_t)glyph, out);
    if (format != 3) return MALFORMED;
    R16(count, t, 1);
    R16(sentinel, t, 3 + (size_t)count * 3);
    if (glyph >= sentinel) return OOB;
    size_t low = 0, high = count;
    while (high - low > 1) {
        size_t middle = low + (high - low) / 2;
        R16(first, t, 3 + middle * 3);
        if (first <= glyph) low = middle;
        else high = middle;
    }
    return rd8(t, 3 + low * 3 + 2, out);
}

static int local_subrs_for(const parsed *p, uint16_t glyph, cff_index *out) {
    if (!p->cff_cid) return *out = p->cff_local_subrs, OK;
    uint8_t fd;
    TRY(fd_select(p->cff_fd_select, glyph, &fd));
    view v;
    TRY(index_get(&p->cff_fd_array, fd, &v));
    top_dict d;
    TRY(top_dict_parse(v, &d));
    if (!d.has_private) return *out = empty_index, OK;
    return local_subrs(p->cff, d.private_offset, d.private_size, out);
}

/* The Standard Encoding: the string number each code stands for. */
static uint16_t standard_sid(uint8_t code) {
    static const uint8_t upper[][2] = {
        {161, 96},  {162, 97},  {163, 98},  {164, 99},  {165, 100}, {166, 101}, {167, 102}, {168, 103}, {169, 104},
        {170, 105}, {171, 106}, {172, 107}, {173, 108}, {174, 109}, {175, 110}, {177, 111}, {178, 112}, {179, 113},
        {180, 114}, {182, 115}, {183, 116}, {184, 117}, {185, 118}, {186, 119}, {187, 120}, {188, 121}, {189, 122},
        {191, 123}, {193, 124}, {194, 125}, {195, 126}, {196, 127}, {197, 128}, {198, 129}, {199, 130}, {200, 131},
        {202, 132}, {203, 133}, {205, 134}, {206, 135}, {207, 136}, {208, 137}, {225, 138}, {227, 139}, {232, 140},
        {233, 141}, {234, 142}, {235, 143}, {241, 144}, {245, 145}, {248, 146}, {249, 147}, {250, 148}, {251, 149},
    };
    if (code >= 32 && code < 127) return (uint16_t)(code - 31);
    for (size_t i = 0; i < sizeof upper / sizeof upper[0]; i++)
        if (upper[i][0] == code) return upper[i][1];
    return 0;
}

static int glyph_for_standard_code(const parsed *p, uint8_t code, uint16_t *out) {
    uint16_t sid = standard_sid(code);
    if (sid == 0) return MALFORMED;
    uint16_t count = p->cff_char_strings.count;
    if (p->cff_charset == 0) return sid < count ? (*out = sid, OK) : MALFORMED;
    if (p->cff_charset == 1 || p->cff_charset == 2) return MALFORMED;
    FROM(charset, p->cff, p->cff_charset);
    R8(format, charset, 0);
    if (format == 0) {
        for (size_t glyph = 1; glyph < count; glyph++) {
            R16(value, charset, 1 + (glyph - 1) * 2);
            if (value == sid) return *out = (uint16_t)glyph, OK;
        }
    } else if (format == 1 || format == 2) {
        size_t at = 1;
        uint32_t glyph = 1;
        while (glyph < count) {
            R16(first, charset, at);
            at += 2;
            uint32_t left;
            if (format == 1) {
                R8(l8, charset, at);
                at++;
                left = l8;
            } else {
                R16(l16, charset, at);
                at += 2;
                left = l16;
            }
            if (sid >= first && sid <= first + left) {
                uint32_t found = glyph + (uint32_t)(sid - first);
                return found < count ? (*out = (uint16_t)found, OK) : MALFORMED;
            }
            glyph += left + 1;
        }
    } else {
        return MALFORMED;
    }
    return MALFORMED;
}

#define MAX_SUBROUTINE_DEPTH 10
#define MAX_SEAC_DEPTH 4

typedef struct machine {
    const parsed *p;
    builder b;
    cff_index local;
    float stack[48];
    size_t top;
    float transient[32];
    float x, y;
    uint32_t stems;
    int width_seen;
    int depth;
    int seac;
    uint8_t seac_base, seac_accent;
    float seac_dx, seac_dy;
} machine;

static inline float arg(const machine *m, size_t i) { return i < m->top ? m->stack[i] : 0; }

static int m_push(machine *m, float v) {
    if (m->top >= 48) return MALFORMED;
    m->stack[m->top++] = v;
    return OK;
}
static int m_pop(machine *m, float *v) {
    if (m->top == 0) return MALFORMED;
    *v = m->stack[--m->top];
    return OK;
}

static void take_width(machine *m, int extra) {
    if (m->width_seen) return;
    m->width_seen = 1;
    if (extra && m->top > 0) {
        memmove(m->stack, m->stack + 1, (m->top - 1) * sizeof(float));
        m->top--;
    }
}

static int move_by(machine *m, float dx, float dy) {
    m->x += dx;
    m->y += dy;
    return b_move(&m->b, pt(m->x, m->y));
}
static int line_by(machine *m, float dx, float dy) {
    m->x += dx;
    m->y += dy;
    return b_line(&m->b, pt(m->x, m->y));
}
static int curve_to(machine *m, point c1, point c2, point to) {
    if (!m->b.open) TRY(b_move(&m->b, pt(m->x, m->y)));
    m->x = to.x;
    m->y = to.y;
    return b_cubic(&m->b, c1, c2, to);
}
static int curve_by(machine *m, float d0, float d1, float d2, float d3, float d4, float d5) {
    point c1 = pt(m->x + d0, m->y + d1);
    point c2 = pt(c1.x + d2, c1.y + d3);
    return curve_to(m, c1, c2, pt(c2.x + d4, c2.y + d5));
}
static int curve_at(machine *m, size_t i) { return curve_by(m, arg(m, i), arg(m, i + 1), arg(m, i + 2), arg(m, i + 3), arg(m, i + 4), arg(m, i + 5)); }

/* std.math.lossyCast from a float, to the three integer types it is used for. */
static size_t lossy_usize(float v) {
    if (v != v) return 0;
    if (v >= 18446744073709551616.0f) return (size_t)-1;
    if (v <= 0) return 0;
    return (size_t)v;
}
static int32_t lossy_i32(float v) {
    if (v != v) return 0;
    if (v >= 2147483648.0f) return 2147483647;
    if (v <= -2147483648.0f) return -2147483647 - 1;
    return (int32_t)v;
}
static uint8_t lossy_u8(float v) {
    if (v != v) return 0;
    if (v >= 255.0f) return 255;
    if (v <= 0) return 0;
    return (uint8_t)v;
}

static int m_run(machine *m, view code, int *ended);

static int m_call(machine *m, const cff_index *subrs, int *ended) {
    float v;
    TRY(m_pop(m, &v));
    uint16_t count = subrs->count;
    int32_t bias = count < 1240 ? 107 : count < 33900 ? 1131 : 32768;
    int32_t number = (int32_t)((uint32_t)lossy_i32(v) + (uint32_t)bias);
    if (number < 0 || number >= count) return MALFORMED;
    if (m->depth >= MAX_SUBROUTINE_DEPTH) return MALFORMED;
    m->depth++;
    view code;
    int status = index_get(subrs, (size_t)number, &code);
    if (!status) status = m_run(m, code, ended);
    m->depth--;
    return status;
}

static void reverse(float *v, size_t n) {
    for (size_t i = 0; i < n / 2; i++) {
        float t = v[i];
        v[i] = v[n - 1 - i];
        v[n - 1 - i] = t;
    }
}

static int m_escaped(machine *m, uint8_t op) {
    float a, b, c, d;
    switch (op) {
    case 35:
        if (m->top < 13) return MALFORMED;
        TRY(curve_at(m, 0));
        TRY(curve_at(m, 6));
        m->top = 0;
        return OK;
    case 34: {
        if (m->top < 7) return MALFORMED;
        float y0 = m->y;
        TRY(curve_by(m, arg(m, 0), 0, arg(m, 1), arg(m, 2), arg(m, 3), 0));
        TRY(curve_by(m, arg(m, 4), 0, arg(m, 5), y0 - m->y, arg(m, 6), 0));
        m->top = 0;
        return OK;
    }
    case 36: {
        if (m->top < 9) return MALFORMED;
        float y0 = m->y;
        TRY(curve_by(m, arg(m, 0), arg(m, 1), arg(m, 2), arg(m, 3), arg(m, 4), 0));
        point c1 = pt(m->x + arg(m, 5), m->y);
        point c2 = pt(c1.x + arg(m, 6), c1.y + arg(m, 7));
        TRY(curve_to(m, c1, c2, pt(c2.x + arg(m, 8), y0)));
        m->top = 0;
        return OK;
    }
    case 37: {
        if (m->top < 11) return MALFORMED;
        float x0 = m->x, y0 = m->y, dx = 0, dy = 0;
        for (size_t i = 0; i < 5; i++) {
            dx += arg(m, i * 2);
            dy += arg(m, i * 2 + 1);
        }
        TRY(curve_at(m, 0));
        point c1 = pt(m->x + arg(m, 6), m->y + arg(m, 7));
        point c2 = pt(c1.x + arg(m, 8), c1.y + arg(m, 9));
        point end = fabsf_(dx) > fabsf_(dy) ? pt(c2.x + arg(m, 10), y0) : pt(x0, c2.y + arg(m, 10));
        TRY(curve_to(m, c1, c2, end));
        m->top = 0;
        return OK;
    }
    case 3: TRY(m_pop(m, &b)); TRY(m_pop(m, &a)); return m_push(m, a != 0 && b != 0 ? 1.0f : 0.0f);
    case 4: TRY(m_pop(m, &b)); TRY(m_pop(m, &a)); return m_push(m, a != 0 || b != 0 ? 1.0f : 0.0f);
    case 5: TRY(m_pop(m, &a)); return m_push(m, a == 0 ? 1.0f : 0.0f);
    case 9: TRY(m_pop(m, &a)); return m_push(m, fabsf_(a));
    case 10: TRY(m_pop(m, &b)); TRY(m_pop(m, &a)); return m_push(m, a + b);
    case 11: TRY(m_pop(m, &b)); TRY(m_pop(m, &a)); return m_push(m, a - b);
    case 12: TRY(m_pop(m, &b)); TRY(m_pop(m, &a)); return m_push(m, b == 0 ? 0.0f : a / b);
    case 14: TRY(m_pop(m, &a)); return m_push(m, -a);
    case 15: TRY(m_pop(m, &b)); TRY(m_pop(m, &a)); return m_push(m, a == b ? 1.0f : 0.0f);
    case 18: return m_pop(m, &a);
    case 20: {
        TRY(m_pop(m, &a));
        TRY(m_pop(m, &b));
        size_t slot = lossy_usize(a);
        if (slot >= 32) return MALFORMED;
        m->transient[slot] = b;
        return OK;
    }
    case 21: {
        TRY(m_pop(m, &a));
        size_t slot = lossy_usize(a);
        if (slot >= 32) return MALFORMED;
        return m_push(m, m->transient[slot]);
    }
    case 22: {
        float v2, v1, s2, s1;
        TRY(m_pop(m, &v2));
        TRY(m_pop(m, &v1));
        TRY(m_pop(m, &s2));
        TRY(m_pop(m, &s1));
        return m_push(m, v1 <= v2 ? s1 : s2);
    }
    case 23: return m_push(m, 0.5f);
    case 24: TRY(m_pop(m, &b)); TRY(m_pop(m, &a)); return m_push(m, a * b);
    case 26: TRY(m_pop(m, &a)); return m_push(m, sqrtf_(fabsf_(a)));
    case 27: TRY(m_pop(m, &a)); TRY(m_push(m, a)); return m_push(m, a);
    case 28: TRY(m_pop(m, &b)); TRY(m_pop(m, &a)); TRY(m_push(m, b)); return m_push(m, a);
    case 29: {
        TRY(m_pop(m, &a));
        size_t i = lossy_usize(fmax_(0, a));
        if (i >= m->top) return MALFORMED;
        return m_push(m, m->stack[m->top - 1 - i]);
    }
    case 30: {
        TRY(m_pop(m, &a));
        int32_t j = lossy_i32(a);
        TRY(m_pop(m, &b));
        size_t n = lossy_usize(b);
        if (n == 0 || n > m->top) return MALFORMED;
        float *window = m->stack + m->top - n;
        int32_t shift = j % (int32_t)n;
        if (shift < 0) shift += (int32_t)n;
        size_t amount = n - (size_t)shift;
        reverse(window, amount);
        reverse(window + amount, n - amount);
        reverse(window, n);
        return OK;
    }
    default: (void)c, (void)d; return MALFORMED;
    }
}

static int m_run(machine *m, view code, int *ended) {
    *ended = 0;
    size_t at = 0;
    while (at < code.len) {
        uint8_t b0 = code.data[at++];
        if (b0 >= 32 && b0 <= 246) {
            TRY(m_push(m, (float)((int32_t)b0 - 139)));
            continue;
        }
        switch (b0) {
        case 247: case 248: case 249: case 250: {
            R8(b1, code, at);
            at++;
            TRY(m_push(m, (float)(((int32_t)b0 - 247) * 256 + b1 + 108)));
            break;
        }
        case 251: case 252: case 253: case 254: {
            R8(b1, code, at);
            at++;
            TRY(m_push(m, (float)(-((int32_t)b0 - 251) * 256 - b1 - 108)));
            break;
        }
        case 28: {
            R16(raw, code, at);
            at += 2;
            TRY(m_push(m, (float)(int16_t)raw));
            break;
        }
        case 255: {
            R32(raw, code, at);
            at += 4;
            TRY(m_push(m, (float)(int32_t)raw / 65536.0f));
            break;
        }
        case 1: case 3: case 18: case 23:
            take_width(m, m->top % 2 == 1);
            m->stems += (uint32_t)(m->top / 2);
            m->top = 0;
            break;
        case 19: case 20: {
            take_width(m, m->top % 2 == 1);
            m->stems += (uint32_t)(m->top / 2);
            m->top = 0;
            size_t skip = (m->stems + 7) / 8;
            if (at > code.len || code.len - at < skip) return OOB;
            at += skip;
            break;
        }
        case 21:
            take_width(m, m->top > 2);
            TRY(move_by(m, arg(m, 0), arg(m, 1)));
            m->top = 0;
            break;
        case 22:
            take_width(m, m->top > 1);
            TRY(move_by(m, arg(m, 0), 0));
            m->top = 0;
            break;
        case 4:
            take_width(m, m->top > 1);
            TRY(move_by(m, 0, arg(m, 0)));
            m->top = 0;
            break;
        case 5:
            for (size_t i = 0; i + 2 <= m->top; i += 2) TRY(line_by(m, arg(m, i), arg(m, i + 1)));
            m->top = 0;
            break;
        case 6: case 7:
            for (size_t i = 0; i < m->top; i++) {
                int horizontal = (i % 2 == 0) == (b0 == 6);
                if (horizontal) TRY(line_by(m, arg(m, i), 0));
                else TRY(line_by(m, 0, arg(m, i)));
            }
            m->top = 0;
            break;
        case 8:
            for (size_t i = 0; i + 6 <= m->top; i += 6) TRY(curve_at(m, i));
            m->top = 0;
            break;
        case 24: {
            size_t i = 0;
            for (; m->top - i >= 8; i += 6) TRY(curve_at(m, i));
            if (m->top - i == 2) TRY(line_by(m, arg(m, i), arg(m, i + 1)));
            m->top = 0;
            break;
        }
        case 25: {
            size_t i = 0;
            for (; m->top - i >= 8; i += 2) TRY(line_by(m, arg(m, i), arg(m, i + 1)));
            if (m->top - i == 6) TRY(curve_at(m, i));
            m->top = 0;
            break;
        }
        case 26: case 27: {
            size_t i = 0;
            float nudge = 0;
            if (m->top % 4 == 1) nudge = arg(m, 0), i = 1;
            for (; i + 4 <= m->top; i += 4) {
                float a = arg(m, i), b = arg(m, i + 1), c = arg(m, i + 2), d = arg(m, i + 3);
                if (b0 == 26) TRY(curve_by(m, nudge, a, b, c, 0, d));
                else TRY(curve_by(m, a, nudge, b, c, d, 0));
                nudge = 0;
            }
            m->top = 0;
            break;
        }
        case 30: case 31: {
            int horizontal = b0 == 31;
            for (size_t i = 0; i + 4 <= m->top; i += 4) {
                float a = arg(m, i), b = arg(m, i + 1), c = arg(m, i + 2), d = arg(m, i + 3);
                float last = m->top - i == 5 ? arg(m, i + 4) : 0;
                if (horizontal) TRY(curve_by(m, a, 0, b, c, last, d));
                else TRY(curve_by(m, 0, a, b, c, d, last));
                horizontal = !horizontal;
            }
            m->top = 0;
            break;
        }
        case 10:
            TRY(m_call(m, &m->local, ended));
            if (*ended) return OK;
            break;
        case 29:
            TRY(m_call(m, &m->p->cff_global_subrs, ended));
            if (*ended) return OK;
            break;
        case 11:
            return OK;
        case 14:
            take_width(m, m->top == 1 || m->top == 5);
            if (m->top == 4) {
                m->seac = 1;
                m->seac_dx = arg(m, 0);
                m->seac_dy = arg(m, 1);
                m->seac_base = lossy_u8(arg(m, 2));
                m->seac_accent = lossy_u8(arg(m, 3));
            }
            m->top = 0;
            *ended = 1;
            return OK;
        case 12: {
            R8(op, code, at);
            at++;
            TRY(m_escaped(m, op));
            break;
        }
        default:
            return MALFORMED;
        }
    }
    return OK;
}

static int cff_read(const parsed *p, const allocator *a, uint16_t glyph, outline *out, int depth) {
    if (depth > MAX_SEAC_DEPTH) return MALFORMED;
    if (glyph >= p->cff_char_strings.count) return OK;
    machine m;
    memset(&m, 0, sizeof m);
    m.p = p;
    m.b = builder_init(a, out);
    TRY(local_subrs_for(p, glyph, &m.local));
    view code;
    TRY(index_get(&p->cff_char_strings, glyph, &code));
    int ended;
    TRY(m_run(&m, code, &ended));
    TRY(b_close(&m.b));
    if (!m.seac) return OK;
    uint16_t base, accent_glyph;
    TRY(glyph_for_standard_code(p, m.seac_base, &base));
    TRY(cff_read(p, a, base, out, depth + 1));
    outline accent = {0};
    int status = glyph_for_standard_code(p, m.seac_accent, &accent_glyph);
    if (!status) status = cff_read(p, a, accent_glyph, &accent, depth + 1);
    if (!status) {
        fx_font_outline_transform(&accent, 1, 1, m.seac_dx, m.seac_dy);
        status = fx_font_outline_append(out, a, &accent);
    }
    fx_font_outline_free(&accent, a);
    return status;
}

int fx_font_outline_of(const fx_font *font, const allocator *a, uint16_t glyph, outline *out) {
    const parsed *p = &font->parsed;
    out->len = 0;
    if (p->outlines == FX_FONT_OUTLINES_TRUETYPE) return glyf_read(p, a, glyph, out, 0);
    if (p->outlines == FX_FONT_OUTLINES_POSTSCRIPT) return cff_read(p, a, glyph, out, 0);
    return OK;
}

