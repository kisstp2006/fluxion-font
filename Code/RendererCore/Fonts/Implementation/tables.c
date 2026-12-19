/* SPDX-License-Identifier: MIT OR Apache-2.0 */
/* Fluxion Font - the font file: its directory, cmap, metrics and opening. */
#include "internal.h"

uint32_t fx_font_abi_version(void) { return FX_FONT_ABI_VERSION; }
size_t fx_font_size(void) { return sizeof(fx_font); }

const char *fx_font_status_name(int status) {
    switch (status) {
    case OK: return "ok";
    case OOB: return "out of bounds";
    case NOT_A_FONT: return "not a font";
    case COLLECTION: return "is a collection";
    case MISSING: return "missing table";
    case MALFORMED: return "malformed";
    case NO_MEMORY: return "out of memory";
    case TOO_LARGE: return "too large";
    case BAD_PICTURE: return "bad picture";
    default: return "unknown status";
    }
}

/* ---- the table directory ------------------------------------------------------ */

enum { T_CBLC, T_CBDT, T_HEAD, T_HHEA, T_MAXP, T_OS2, T_HMTX, T_CMAP, T_GLYF, T_LOCA, T_CFF, T_GPOS, T_KERN, T_COLR, T_CPAL, T_GSUB, T_COUNT };
static const uint32_t wanted_tags[T_COUNT] = {
    TAG('C', 'B', 'L', 'C'), TAG('C', 'B', 'D', 'T'), TAG('h', 'e', 'a', 'd'), TAG('h', 'h', 'e', 'a'),
    TAG('m', 'a', 'x', 'p'), TAG('O', 'S', '/', '2'), TAG('h', 'm', 't', 'x'), TAG('c', 'm', 'a', 'p'),
    TAG('g', 'l', 'y', 'f'), TAG('l', 'o', 'c', 'a'), TAG('C', 'F', 'F', ' '), TAG('G', 'P', 'O', 'S'),
    TAG('k', 'e', 'r', 'n'), TAG('C', 'O', 'L', 'R'), TAG('C', 'P', 'A', 'L'), TAG('G', 'S', 'U', 'B'),
};

enum { ABSENT, FOUND, BROKEN };

/* What a linear search of the directory for each tag would find - the first
   entry with it, or OOB where the search would have run off the end of the
   file first - worked out in one pass rather than sixteen. */
typedef struct directory {
    view all;
    uint8_t state[T_COUNT];
    uint32_t offset[T_COUNT], length[T_COUNT];
} directory;

static void scan(const fx_font_file *file, directory *d) {
    d->all.data = file->bytes;
    d->all.len = file->len;
    memset(d->state, ABSENT, sizeof d->state);
    size_t at = file->directory_at + 12;
    for (uint32_t i = 0; i < file->table_count; i++, at += 16) {
        uint32_t tag, offset, length;
        if (rd32(d->all, at, &tag)) {
            for (int k = 0; k < T_COUNT; k++)
                if (d->state[k] == ABSENT) d->state[k] = BROKEN;
            return;
        }
        int k = 0;
        while (k < T_COUNT && wanted_tags[k] != tag) k++;
        if (k == T_COUNT || d->state[k] != ABSENT) continue;
        if (rd32(d->all, at + 8, &offset) || rd32(d->all, at + 12, &length)) {
            d->state[k] = BROKEN;
            continue;
        }
        d->state[k] = FOUND;
        d->offset[k] = offset;
        d->length[k] = length;
    }
}

/* A table, clipped to the file, or *present = 0. */
static int table(const directory *d, int k, view *out, int *present) {
    *present = 0;
    if (d->state[k] == BROKEN) return OOB;
    if (d->state[k] == ABSENT) return OK;
    view rest;
    TRY(vfrom(d->all, d->offset[k], &rest));
    out->data = rest.data;
    out->len = d->length[k] < rest.len ? d->length[k] : rest.len;
    *present = 1;
    return OK;
}

static int required(const directory *d, int k, view *out) {
    int present;
    TRY(table(d, k, out, &present));
    return present ? OK : MISSING;
}

static const uint32_t v_truetype = 0x00010000, v_otto = TAG('O', 'T', 'T', 'O'), v_ttcf = TAG('t', 't', 'c', 'f'), v_apple = TAG('t', 'r', 'u', 'e');

static int file_init(fx_font_file *file, const uint8_t *bytes, size_t len) {
    view v = {bytes, len};
    R32(version, v, 0);
    if (version == v_ttcf) return COLLECTION;
    if (version != v_truetype && version != v_otto && version != v_apple) return NOT_A_FONT;
    R16(count, v, 4);
    file->bytes = bytes;
    file->len = len;
    file->directory_at = 0;
    file->table_count = count;
    return OK;
}

static int file_member(fx_font_file *file, const uint8_t *bytes, size_t len, uint32_t index) {
    view v = {bytes, len};
    R32(version, v, 0);
    if (version != v_ttcf) return NOT_A_FONT;
    R32(count, v, 8);
    if (index >= count) return OOB;
    R32(at, v, (uint32_t)(12u + 4u * index));
    FROM(directory, v, at);
    R32(inner, directory, 0);
    if (inner != v_truetype && inner != v_otto && inner != v_apple) return NOT_A_FONT;
    R16(tables, directory, 4);
    file->bytes = bytes;
    file->len = len;
    file->directory_at = at;
    file->table_count = tables;
    return OK;
}

int fx_font_collection_count(const uint8_t *bytes, size_t len, uint32_t *count) {
    view v = {bytes, len};
    R32(version, v, 0);
    if (version != v_ttcf) {
        *count = 1;
        return OK;
    }
    return rd32(v, 8, count);
}

/* ---- cmap ------------------------------------------------------------------------ */

static int cmap_parse(parsed *p, view t) {
    R16(count, t, 2);
    int have = 0, best_rank = 0, best_symbol = 0;
    uint32_t best_offset = 0;
    for (size_t i = 0; i < count; i++) {
        size_t at = 4 + i * 8;
        R16(platform, t, at);
        R16(encoding, t, at + 2);
        R32(offset, t, at + 4);
        int rank, symbol = 0;
        if (platform == 0 && (encoding == 4 || encoding == 6)) rank = 1;
        else if (platform == 0 && encoding <= 3) rank = 3;
        else if (platform == 3 && encoding == 10) rank = 0;
        else if (platform == 3 && encoding == 1) rank = 2;
        else if (platform == 3 && encoding == 0) rank = 4, symbol = 1;
        else continue;
        if (!have || rank < best_rank) have = 1, best_rank = rank, best_symbol = symbol, best_offset = offset;
    }
    if (!have) return MALFORMED;
    FROM(sub, t, best_offset);
    R16(format, sub, 0);
    if (format != 0 && format != 4 && format != 6 && format != 12) return MALFORMED;
    p->cmap = sub;
    p->cmap_format = format;
    p->cmap_symbol = (uint8_t)best_symbol;
    return OK;
}

static int cmap_find(const parsed *p, uint32_t cp, uint16_t *out) {
    view t = p->cmap;
    *out = 0;
    switch (p->cmap_format) {
    case 0: {
        if (cp > 0xFF) return OK;
        R8(g, t, 6 + cp);
        *out = g;
        return OK;
    }
    case 6: {
        R16(first, t, 6);
        R16(count, t, 8);
        if (cp < first || cp >= (uint32_t)first + count) return OK;
        return rd16(t, 10 + (cp - first) * 2, out);
    }
    case 4: {
        if (cp > 0xFFFF) return OK;
        uint16_t character = (uint16_t)cp;
        R16(seg2, t, 6);
        size_t segments = seg2 / 2;
        if (segments == 0) return OK;
        size_t ends_at = 14, starts_at = ends_at + segments * 2 + 2, deltas_at = starts_at + segments * 2, ranges_at = deltas_at + segments * 2;
        size_t low = 0, high = segments;
        while (low < high) {
            size_t middle = low + (high - low) / 2;
            R16(end, t, ends_at + middle * 2);
            if (end < character) low = middle + 1;
            else high = middle;
        }
        if (low >= segments) return OK;
        R16(start, t, starts_at + low * 2);
        if (character < start) return OK;
        R16(delta, t, deltas_at + low * 2);
        size_t range_offset_at = ranges_at + low * 2;
        R16(range_offset, t, range_offset_at);
        if (range_offset == 0) {
            *out = (uint16_t)(character + delta);
            return OK;
        }
        R16(found, t, range_offset_at + range_offset + (uint16_t)((character - start) * 2));
        if (found != 0) *out = (uint16_t)(found + delta);
        return OK;
    }
    case 12: {
        R32(groups, t, 12);
        uint32_t low = 0, high = groups;
        while (low < high) {
            uint32_t middle = low + (high - low) / 2;
            size_t at = 16 + (size_t)middle * 12;
            R32(first, t, at);
            R32(last, t, at + 4);
            if (cp < first) high = middle;
            else if (cp > last) low = middle + 1;
            else {
                R32(start_glyph, t, at + 8);
                uint32_t found = start_glyph + (cp - first);
                *out = found > 0xFFFF ? 0 : (uint16_t)found;
                return OK;
            }
        }
        return OK;
    }
    default: return OK;
    }
}

static uint16_t cmap_lookup(const parsed *p, uint32_t cp) {
    uint32_t wanted = p->cmap_symbol && cp < 0x100 ? 0xF000 + cp : cp;
    uint16_t found;
    if (cmap_find(p, wanted, &found)) return 0;
    if (found != 0 || !p->cmap_symbol || wanted == cp) return found;
    if (cmap_find(p, cp, &found)) return 0;
    return found;
}

uint16_t fx_font_glyph_for(const fx_font *font, uint32_t cp) {
    if (cp >= 128) return cmap_lookup(&font->parsed, cp);
    uint32_t *slot = (uint32_t *)&font->parsed.ascii[cp];
    uint32_t known = __atomic_load_n(slot, __ATOMIC_RELAXED);
    if (known) return (uint16_t)(known - 1);
    uint16_t glyph = cmap_lookup(&font->parsed, cp);
    __atomic_store_n(slot, (uint32_t)glyph + 1, __ATOMIC_RELAXED);
    return glyph;
}

/* ---- opening a font ------------------------------------------------------------- */

static int open_font(fx_font *font, const fx_font_file *file) {
    memset(font, 0, sizeof *font);
    font->file = *file;
    parsed *p = &font->parsed;
    directory d;
    scan(file, &d);
    view t;
    int present;

    /* CBLC and CBDT: pictures, which are a font too without outlines. */
    TRY(table(&d, T_CBLC, &t, &present));
    if (present) {
        view data;
        TRY(table(&d, T_CBDT, &data, &present));
        if (present) {
            R32(strikes, t, 4);
            if (strikes != 0) p->has_bitmaps = 1, p->cblc = t, p->cbdt = data;
        }
    }

    TRY(required(&d, T_HEAD, &t));
    R32(magic, t, 12);
    if (magic != 0x5F0F3CF5) return MALFORMED;
    R16(units, t, 18);
    if (units < 16) return MALFORMED;
    RI16(loca_format, t, 50);
    if (loca_format != 0 && loca_format != 1) return MALFORMED;
    RI16(x_min, t, 36);
    RI16(y_min, t, 38);
    RI16(x_max, t, 40);
    RI16(y_max, t, 42);
    p->units_per_em = units;
    p->x_min = x_min, p->y_min = y_min, p->x_max = x_max, p->y_max = y_max;
    p->long_loca = loca_format == 1;

    TRY(required(&d, T_HHEA, &t));
    RI16(ascender, t, 4);
    RI16(descender, t, 6);
    RI16(line_gap, t, 8);
    R16(advance_width_max, t, 10);
    R16(metric_count, t, 34);
    p->ascender = ascender, p->descender = descender, p->line_gap = line_gap;
    p->advance_width_max = advance_width_max, p->metric_count = metric_count;

    TRY(required(&d, T_MAXP, &t));
    TRY(rd16(t, 4, &p->glyph_count));

    /* OS/2: a table too short or too old for its typographic metrics is as
       if it were not there. */
    TRY(table(&d, T_OS2, &t, &present));
    if (present) {
        uint16_t version, selection, a, b, c;
        if (!rd16(t, 0, &version) && !(version == 0 && t.len < 78) && !rd16(t, 62, &selection) && !rd16(t, 68, &a) &&
            !rd16(t, 70, &b) && !rd16(t, 72, &c)) {
            p->has_os2 = 1;
            p->typo_ascender = (int16_t)a, p->typo_descender = (int16_t)b, p->typo_line_gap = (int16_t)c;
            p->use_typo_metrics = version >= 4 && (selection & 0x80);
        }
    }

    TRY(required(&d, T_HMTX, &p->hmtx));
    TRY(required(&d, T_CMAP, &t));
    TRY(cmap_parse(p, t));

    /* glyf wins if both are there. Missing either half is no outlines in a
       font of pictures, and an error in any other. */
    int status;
    TRY(table(&d, T_GLYF, &t, &present));
    if (present) {
        status = required(&d, T_GLYF, &p->glyf);
        if (!status) status = required(&d, T_LOCA, &p->loca);
        if (!status) p->outlines = FX_FONT_OUTLINES_TRUETYPE;
    } else {
        TRY(table(&d, T_CFF, &t, &present));
        status = present ? fx_font__cff_parse(p, t) : MISSING;
        if (!status) p->outlines = FX_FONT_OUTLINES_POSTSCRIPT;
    }
    if (status == MISSING && p->has_bitmaps) status = OK;
    TRY(status);

    /* Never an error: a GPOS too broken to walk is no kerning. */
    if (!table(&d, T_GPOS, &t, &present) && present) fx_font__kerning(p, t);

    TRY(table(&d, T_KERN, &p->kern, &present));
    p->has_kern = (uint8_t)present;

    TRY(table(&d, T_COLR, &t, &present));
    if (present) {
        R16(version, t, 0);
        if (version <= 1) p->has_colr = 1, p->colr = t, p->colr_version = version;
    }
    TRY(table(&d, T_CPAL, &t, &present));
    if (present) {
        R16(palettes, t, 4);
        if (palettes != 0) {
            R16(entries, t, 2);
            R16(first, t, 12);
            p->has_cpal = 1, p->cpal = t, p->cpal_entries = entries, p->cpal_first = first;
        }
    }
    TRY(table(&d, T_GSUB, &t, &present));
    if (present) {
        R16(version, t, 0);
        if (version == 1) p->has_gsub = 1, p->gsub = t;
    }
    return OK;
}

int fx_font_init(fx_font *font, const uint8_t *bytes, size_t len) {
    fx_font_file file;
    TRY(file_init(&file, bytes, len));
    return open_font(font, &file);
}

int fx_font_init_member(fx_font *font, const uint8_t *bytes, size_t len, uint32_t index) {
    fx_font_file file;
    int status = file_init(&file, bytes, len);
    if (status == COLLECTION) {
        TRY(file_member(&file, bytes, len, index));
        return open_font(font, &file);
    }
    TRY(status);
    if (index != 0) return OOB;
    return open_font(font, &file);
}

int fx_font_is_postscript(const fx_font *font) { return font->parsed.outlines == FX_FONT_OUTLINES_POSTSCRIPT; }
uint16_t fx_font_glyph_count(const fx_font *font) { return font->parsed.glyph_count; }
float fx_font_scale_for(const fx_font *font, float pixels_per_em) { return pixels_per_em / (float)font->parsed.units_per_em; }

int fx_font_advance(const fx_font *font, uint16_t glyph, uint16_t *advance) {
    const parsed *p = &font->parsed;
    *advance = 0;
    if (p->metric_count == 0) return OK;
    uint16_t index = glyph < p->metric_count - 1 ? glyph : (uint16_t)(p->metric_count - 1);
    return rd16(p->hmtx, (size_t)index * 4, advance);
}

static void line_metrics(const parsed *p, int16_t *ascender, int16_t *descender, int16_t *gap) {
    if (p->has_os2 && p->use_typo_metrics) {
        *ascender = p->typo_ascender, *descender = p->typo_descender, *gap = p->typo_line_gap;
    } else {
        *ascender = p->ascender, *descender = p->descender, *gap = p->line_gap;
    }
}
float fx_font_ascent(const fx_font *font, float scale) {
    int16_t a, d, g;
    line_metrics(&font->parsed, &a, &d, &g);
    return (float)a * scale;
}
float fx_font_descent(const fx_font *font, float scale) {
    int16_t a, d, g;
    line_metrics(&font->parsed, &a, &d, &g);
    return (float)d * scale;
}
float fx_font_line_height(const fx_font *font, float scale) {
    int16_t a, d, g;
    line_metrics(&font->parsed, &a, &d, &g);
    return (float)((int32_t)a - (int32_t)d + (int32_t)g) * scale;
}

