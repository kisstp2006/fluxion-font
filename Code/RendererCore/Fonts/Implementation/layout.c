/* SPDX-License-Identifier: MIT OR Apache-2.0 */
/* Fluxion Font - layout: coverage, GPOS and kern kerning, GSUB, UTF-8, emoji clusters and fallback. */
#include "internal.h"

/* ---- coverage and class tables ------------------------------------------- */

/* The glyph's index in a coverage table, or -1. */
static int coverage_index(view t, uint16_t glyph, int32_t *out) {
    *out = -1;
    R16(format, t, 0);
    if (format != 1 && format != 2) return OK;
    R16(count, t, 2);
    size_t low = 0, high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (format == 1) {
            R16(value, t, 4 + middle * 2);
            if (value < glyph) low = middle + 1;
            else if (value > glyph) high = middle;
            else return *out = (int32_t)middle, OK;
        } else {
            size_t at = 4 + middle * 6;
            R16(first, t, at);
            R16(last, t, at + 2);
            if (last < glyph) low = middle + 1;
            else if (first > glyph) high = middle;
            else {
                R16(start, t, at + 4);
                uint32_t index = (uint32_t)start + glyph - first;
                if (index > 0xFFFF) return MALFORMED;
                return *out = (int32_t)index, OK;
            }
        }
    }
    return OK;
}

/* Coverage at `offset` from `parent`. */
static int coverage_at(view parent, size_t offset, uint16_t glyph, int32_t *out) {
    FROM(t, parent, offset);
    return coverage_index(t, glyph, out);
}

static int class_of(view t, uint16_t glyph, uint16_t *out) {
    *out = 0;
    R16(format, t, 0);
    if (format == 1) {
        R16(first, t, 2);
        R16(count, t, 4);
        if (glyph < first || (uint16_t)(glyph - first) >= count) return OK;
        return rd16(t, 6 + (size_t)(uint16_t)(glyph - first) * 2, out);
    }
    if (format != 2) return OK;
    R16(count, t, 2);
    size_t low = 0, high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        size_t at = 4 + middle * 6;
        R16(first, t, at);
        R16(last, t, at + 2);
        if (last < glyph) low = middle + 1;
        else if (first > glyph) high = middle;
        else return rd16(t, at + 4, out);
    }
    return OK;
}

static int class_at(view parent, size_t offset, uint16_t glyph, uint16_t *out) {
    FROM(t, parent, offset);
    return class_of(t, glyph, out);
}

static void sort_u16(uint16_t *v, size_t n) {
    for (size_t i = 1; i < n; i++) {
        uint16_t x = v[i];
        size_t j = i;
        while (j > 0 && v[j - 1] > x) v[j] = v[j - 1], j--;
        v[j] = x;
    }
}

/* ---- GPOS pair kerning --------------------------------------------------------- */

#define MAX_LOOKUPS 256

typedef struct found_lookups {
    uint16_t items[MAX_LOOKUPS];
    size_t len;
} found_lookups;

static int kern_feature(found_lookups *f, view features, uint16_t index) {
    R16(count, features, 0);
    if (index >= count) return OK;
    size_t record = 2 + (size_t)index * 6;
    R32(tag, features, record);
    if (tag != TAG('k', 'e', 'r', 'n')) return OK;
    R16(offset, features, record + 4);
    FROM(t, features, offset);
    R16(n, t, 2);
    for (size_t k = 0; k < n; k++) {
        R16(lookup, t, 4 + k * 2);
        size_t i = 0;
        while (i < f->len && f->items[i] != lookup) i++;
        if (i < f->len || f->len == MAX_LOOKUPS) continue;
        f->items[f->len++] = lookup;
    }
    return OK;
}

static int kern_language(found_lookups *f, view system, view features) {
    R16(required_feature, system, 2);
    if (required_feature != 0xFFFF) TRY(kern_feature(f, features, required_feature));
    R16(n, system, 4);
    for (size_t k = 0; k < n; k++) {
        R16(index, system, 6 + k * 2);
        TRY(kern_feature(f, features, index));
    }
    return OK;
}

static int kern_lookups(view t, found_lookups *f) {
    f->len = 0;
    R16(scripts_at, t, 4);
    R16(features_at, t, 6);
    if (scripts_at == 0 || features_at == 0) return OK;
    FROM(scripts, t, scripts_at);
    FROM(features, t, features_at);
    R16(script_count, scripts, 0);
    for (size_t s = 0; s < script_count; s++) {
        R16(script_offset, scripts, 2 + s * 6 + 4);
        FROM(script, scripts, script_offset);
        R16(def, script, 0);
        if (def != 0) {
            FROM(system, script, def);
            TRY(kern_language(f, system, features));
        }
        R16(languages, script, 2);
        for (size_t l = 0; l < languages; l++) {
            R16(offset, script, 4 + l * 6 + 4);
            if (offset != 0) {
                FROM(system, script, offset);
                TRY(kern_language(f, system, features));
            }
        }
    }
    sort_u16(f->items, f->len);
    return OK;
}

/* *present stays 0 when there is no kerning to keep. */
static int kerning_resolve(parsed *p, view t) {
    p->kern_count = 0;
    p->kern_firsts = 0;
    R16(version, t, 0);
    if (version != 1) return OK;
    R16(lookups_at, t, 8);
    if (lookups_at == 0) return OK;
    found_lookups wanted;
    TRY(kern_lookups(t, &wanted));
    FROM(list, t, lookups_at);
    R16(lookup_count, list, 0);
    for (size_t i = 0; i < wanted.len; i++) {
        uint16_t index = wanted.items[i];
        if (index >= lookup_count) continue;
        R16(lookup_offset, list, 2 + (size_t)index * 2);
        size_t lookup_at = (size_t)lookups_at + lookup_offset;
        FROM(lookup, t, lookup_at);
        R16(kind, lookup, 0);
        if (kind != 2 && kind != 9) continue;
        int first = 1;
        R16(subtables, lookup, 4);
        for (size_t k = 0; k < subtables; k++) {
            R16(sub, lookup, 6 + k * 2);
            size_t at = lookup_at + sub;
            if (kind == 9) {
                FROM(wrapper, t, at);
                R16(wformat, wrapper, 0);
                if (wformat != 1) continue;
                R16(wkind, wrapper, 2);
                if (wkind != 2) continue;
                R32(offset, wrapper, 4);
                if (offset > wrapper.len) return OOB;
                at += offset;
            }
            R16(format, t, at);
            if (format != 1 && format != 2) continue;
            if (p->kern_count == FX_FONT_KERN_SUBTABLES) return OK;
            if (first) p->kern_firsts |= (uint64_t)1 << p->kern_count;
            first = 0;
            p->kern_subtables[p->kern_count++] = (uint32_t)at;
        }
    }
    return OK;
}

void fx_font__kerning(parsed *p, view t) {
    p->gpos = t;
    if (kerning_resolve(p, t)) p->kern_count = 0;
    if (p->kern_count == 0) p->kern_firsts = 0;
}

/* One value record's horizontal advance. */
static int value_advance(uint16_t format, view v, size_t at, int16_t *out) {
    *out = 0;
    if (!(format & 4)) return OK;
    int before = __builtin_popcount(format & 3);
    uint16_t raw;
    TRY(rd16(v, at + (size_t)before * 2, &raw));
    *out = (int16_t)raw;
    return OK;
}

/* One subtable's adjustment for a pair; *has = 0 when it has not got it. */
static int pair_in(const parsed *p, uint32_t offset, uint16_t left, uint16_t right, int16_t *value, int *has) {
    *has = 0;
    FROM(t, p->gpos, offset);
    R16(coverage_offset, t, 2);
    int32_t covered;
    TRY(coverage_at(t, coverage_offset, left, &covered));
    if (covered < 0) return OK;
    R16(first_format, t, 4);
    R16(second_format, t, 6);
    size_t sizes = (size_t)__builtin_popcount(first_format) * 2 + (size_t)__builtin_popcount(second_format) * 2;
    R16(format, t, 0);
    if (format == 1) {
        R16(sets, t, 8);
        if ((uint32_t)covered >= sets) return OK;
        R16(set_offset, t, 10 + (size_t)covered * 2);
        FROM(set, t, set_offset);
        size_t record = 2 + sizes;
        R16(n, set, 0);
        size_t low = 0, high = n;
        while (low < high) {
            size_t middle = low + (high - low) / 2;
            size_t at = 2 + middle * record;
            R16(glyph, set, at);
            if (glyph < right) low = middle + 1;
            else if (glyph > right) high = middle;
            else {
                *has = 1;
                return value_advance(first_format, set, at + 2, value);
            }
        }
        return OK;
    }
    if (format == 2) {
        R16(left_offset, t, 8);
        uint16_t left_class, right_class;
        TRY(class_at(t, left_offset, left, &left_class));
        R16(right_offset, t, 10);
        TRY(class_at(t, right_offset, right, &right_class));
        R16(rows, t, 12);
        R16(columns, t, 14);
        if (left_class >= rows || right_class >= columns) return OK;
        size_t cell = (size_t)left_class * columns + right_class;
        *has = 1;
        return value_advance(first_format, t, 16 + cell * sizes, value);
    }
    return OK;
}

static int gpos_find(const parsed *p, uint16_t left, uint16_t right, int16_t *out) {
    int32_t total = 0;
    size_t k = 0;
    while (k < p->kern_count) {
        int16_t value;
        int has;
        TRY(pair_in(p, p->kern_subtables[k], left, right, &value, &has));
        k++;
        if (has) {
            total += value;
            while (k < p->kern_count && !(p->kern_firsts >> k & 1)) k++;
        }
    }
    *out = (int16_t)(total < -32768 ? -32768 : total > 32767 ? 32767 : total);
    return OK;
}

/* The kern table, format 0, Microsoft's header. */
static int kern_table(const parsed *p, uint16_t left, uint16_t right, int16_t *out) {
    view t = p->kern;
    *out = 0;
    if (t.len < 4) return OK;
    R16(version, t, 0);
    if (version != 0) return OK;
    R16(subtables, t, 2);
    size_t cursor = 4;
    for (size_t s = 0; s < subtables; s++) {
        if (cursor + 6 > t.len) break;
        R16(length, t, cursor + 2);
        R16(coverage, t, cursor + 4);
        if ((coverage >> 8) == 0 && (coverage & 1) && !(coverage & 2)) {
            size_t at = cursor + 6;
            R16(count, t, at);
            size_t pairs_at = at + 8;
            uint32_t wanted = (uint32_t)left << 16 | right;
            size_t low = 0, high = count;
            while (low < high) {
                size_t middle = low + (high - low) / 2;
                size_t entry_at = pairs_at + middle * 6;
                R32(key, t, entry_at);
                if (key < wanted) low = middle + 1;
                else if (key > wanted) high = middle;
                else {
                    R16(value, t, entry_at + 4);
                    *out = (int16_t)value;
                    return OK;
                }
            }
        }
        if (length == 0) break;
        cursor += length;
    }
    return OK;
}

int fx_font_kern(const fx_font *font, uint16_t left, uint16_t right, int16_t *value) {
    const parsed *p = &font->parsed;
    *value = 0;
    if (!p->kern_count && !p->has_kern) return OK;
    uint32_t key = (uint32_t)left << 16 | right;
    uint64_t *slot = (uint64_t *)&p->kern_cache[(key * 2654435761u) >> 22];
    uint64_t known = __atomic_load_n(slot, __ATOMIC_RELAXED);
    if ((known >> 63) && (uint32_t)known == key) {
        *value = (int16_t)(uint16_t)(known >> 32);
        return OK;
    }
    int16_t found;
    /* A GPOS pair whose subtable cannot be read is a pair not kerned; the
       kern table's errors are the caller's. */
    if (p->kern_count) {
        if (gpos_find(p, left, right, &found)) found = 0;
    } else {
        TRY(kern_table(p, left, right, &found));
    }
    __atomic_store_n(slot, (uint64_t)1 << 63 | (uint64_t)(uint16_t)found << 32 | key, __ATOMIC_RELAXED);
    *value = found;
    return OK;
}

/* ---- GSUB -------------------------------------------------------------------------- */

typedef fx_font_glyphs glyphs_t;

static int glyphs_append(glyphs_t *g, uint16_t glyph) {
    if (g->len == FX_FONT_GLYPHS_CAPACITY) return 0;
    g->items[g->len++] = glyph;
    return 1;
}

static int glyphs_replace(glyphs_t *g, size_t at, size_t count, const uint16_t *with, size_t n) {
    size_t after = g->len - count + n;
    if (after > FX_FONT_GLYPHS_CAPACITY) return 0;
    memmove(g->items + at + n, g->items + at + count, (g->len - at - count) * sizeof(uint16_t));
    memcpy(g->items + at, with, n * sizeof(uint16_t));
    g->len = after;
    return 1;
}

#define GSUB_MAX_DEPTH 8

/* The entries of a rule: glyphs, classes (`classes` set) or coverage offsets
   from `coverages` (`has_coverages` set). */
typedef struct sequence {
    view values;
    view classes;
    view coverages;
    int has_classes, has_coverages;
} sequence;

static int seq_matches(const sequence *s, size_t k, uint16_t glyph, int *yes) {
    R16(value, s->values, k * 2);
    if (s->has_coverages) {
        int32_t index;
        TRY(coverage_at(s->coverages, value, glyph, &index));
        *yes = index >= 0;
    } else if (s->has_classes) {
        uint16_t c;
        TRY(class_of(s->classes, glyph, &c));
        *yes = c == value;
    } else {
        *yes = glyph == value;
    }
    return OK;
}

static int seq_from(const sequence *s, const glyphs_t *g, size_t from, size_t count, int *yes) {
    *yes = 0;
    if (from + count > g->len) return OK;
    for (size_t k = 0; k < count; k++) {
        TRY(seq_matches(s, k, g->items[from + k], yes));
        if (!*yes) return OK;
    }
    *yes = 1;
    return OK;
}

static int seq_before(const sequence *s, const glyphs_t *g, size_t at, size_t count, int *yes) {
    *yes = 0;
    if (count > at) return OK;
    for (size_t k = 0; k < count; k++) {
        TRY(seq_matches(s, k, g->items[at - 1 - k], yes));
        if (!*yes) return OK;
    }
    *yes = 1;
    return OK;
}

static int gsub_apply_at(const parsed *p, uint16_t index, glyphs_t *g, size_t at, int depth, size_t *next, int *applied);

static int gsub_records(const parsed *p, view records, uint16_t count, glyphs_t *g, size_t at, uint16_t length, int depth, size_t *out) {
    size_t places[FX_FONT_GLYPHS_CAPACITY];
    size_t span = length > 1 ? length : 1;
    if (span > FX_FONT_GLYPHS_CAPACITY) span = FX_FONT_GLYPHS_CAPACITY;
    for (size_t k = 0; k < span; k++) places[k] = at + k;
    size_t end = at + span;
    if (depth >= GSUB_MAX_DEPTH) return *out = end, OK;
    for (size_t k = 0; k < count; k++) {
        R16(sequence_index, records, k * 4);
        R16(lookup_index, records, k * 4 + 2);
        if (sequence_index >= span) continue;
        size_t place = places[sequence_index];
        if (place >= g->len) continue;
        size_t before = g->len, ignored;
        int applied;
        TRY(gsub_apply_at(p, lookup_index, g, place, depth + 1, &ignored, &applied));
        if (g->len == before) continue;
        ptrdiff_t grew = (ptrdiff_t)g->len - (ptrdiff_t)before;
        for (size_t i = 0; i < span; i++) {
            if (places[i] > place) {
                ptrdiff_t moved = (ptrdiff_t)places[i] + grew;
                places[i] = (size_t)(moved > (ptrdiff_t)place ? moved : (ptrdiff_t)place);
            }
        }
        ptrdiff_t moved = (ptrdiff_t)end + grew;
        end = (size_t)(moved > (ptrdiff_t)(place + 1) ? moved : (ptrdiff_t)(place + 1));
    }
    *out = end < g->len ? end : g->len;
    return OK;
}

static int gsub_context(const parsed *p, view t, uint16_t format, glyphs_t *g, size_t at, int depth, size_t *next, int *applied) {
    uint16_t glyph = g->items[at];
    if (format == 1 || format == 2) {
        R16(coverage_offset, t, 2);
        int32_t covered;
        TRY(coverage_at(t, coverage_offset, glyph, &covered));
        if (covered < 0) return OK;
        sequence input = {{0}, {0}, {0}, 0, 0};
        if (format == 2) {
            R16(class_offset, t, 4);
            TRY(vfrom(t, class_offset, &input.classes));
            input.has_classes = 1;
        }
        size_t sets_at = format == 2 ? 6 : 4;
        uint16_t set_index = (uint16_t)covered;
        if (input.has_classes) TRY(class_of(input.classes, glyph, &set_index));
        R16(sets, t, sets_at);
        if (set_index >= sets) return OK;
        R16(set_offset, t, sets_at + 2 + (size_t)set_index * 2);
        if (set_offset == 0) return OK;
        FROM(set, t, set_offset);
        R16(rules, set, 0);
        for (size_t k = 0; k < rules; k++) {
            R16(rule_offset, set, 2 + k * 2);
            FROM(rule, set, rule_offset);
            R16(count, rule, 0);
            R16(records, rule, 2);
            TRY(vfrom(rule, 4, &input.values));
            size_t inputs = count ? count - 1u : 0;
            int yes;
            TRY(seq_from(&input, g, at + 1, inputs, &yes));
            if (!yes) continue;
            FROM(lookups, rule, 4 + inputs * 2);
            *applied = 1;
            return gsub_records(p, lookups, records, g, at, count, depth, next);
        }
        return OK;
    }
    if (format == 3) {
        R16(count, t, 2);
        R16(records, t, 4);
        sequence input = {{0}, {0}, t, 0, 1};
        TRY(vfrom(t, 6, &input.values));
        int yes;
        TRY(seq_from(&input, g, at, count, &yes));
        if (!yes) return OK;
        FROM(lookups, t, 6 + (size_t)count * 2);
        *applied = 1;
        return gsub_records(p, lookups, records, g, at, count, depth, next);
    }
    return OK;
}

static int gsub_chained(const parsed *p, view t, uint16_t format, glyphs_t *g, size_t at, int depth, size_t *next, int *applied) {
    uint16_t glyph = g->items[at];
    if (format == 1 || format == 2) {
        R16(coverage_offset, t, 2);
        int32_t covered;
        TRY(coverage_at(t, coverage_offset, glyph, &covered));
        if (covered < 0) return OK;
        sequence backtrack = {{0}, {0}, {0}, 0, 0}, input = backtrack, lookahead = backtrack;
        size_t sets_at = 4;
        uint16_t set_index = (uint16_t)covered;
        if (format == 2) {
            R16(b_offset, t, 4);
            TRY(vfrom(t, b_offset, &backtrack.classes));
            R16(i_offset, t, 6);
            TRY(vfrom(t, i_offset, &input.classes));
            R16(l_offset, t, 8);
            TRY(vfrom(t, l_offset, &lookahead.classes));
            backtrack.has_classes = input.has_classes = lookahead.has_classes = 1;
            sets_at = 10;
            TRY(class_of(input.classes, glyph, &set_index));
        }
        R16(sets, t, sets_at);
        if (set_index >= sets) return OK;
        R16(set_offset, t, sets_at + 2 + (size_t)set_index * 2);
        if (set_offset == 0) return OK;
        FROM(set, t, set_offset);
        R16(rules, set, 0);
        for (size_t k = 0; k < rules; k++) {
            R16(rule_offset, set, 2 + k * 2);
            FROM(rule, set, rule_offset);
            size_t cursor = 0;
            R16(back_count, rule, cursor);
            TRY(vfrom(rule, cursor + 2, &backtrack.values));
            cursor += 2 + (size_t)back_count * 2;
            R16(input_count, rule, cursor);
            TRY(vfrom(rule, cursor + 2, &input.values));
            size_t inputs = input_count ? input_count - 1u : 0;
            cursor += 2 + inputs * 2;
            R16(ahead_count, rule, cursor);
            TRY(vfrom(rule, cursor + 2, &lookahead.values));
            cursor += 2 + (size_t)ahead_count * 2;
            R16(records, rule, cursor);
            int yes;
            TRY(seq_before(&backtrack, g, at, back_count, &yes));
            if (!yes) continue;
            TRY(seq_from(&input, g, at + 1, inputs, &yes));
            if (!yes) continue;
            TRY(seq_from(&lookahead, g, at + (input_count > 1 ? input_count : 1), ahead_count, &yes));
            if (!yes) continue;
            FROM(lookups, rule, cursor + 2);
            *applied = 1;
            return gsub_records(p, lookups, records, g, at, input_count, depth, next);
        }
        return OK;
    }
    if (format == 3) {
        size_t cursor = 2;
        sequence backtrack = {{0}, {0}, t, 0, 1}, input = backtrack, lookahead = backtrack;
        R16(back_count, t, cursor);
        TRY(vfrom(t, cursor + 2, &backtrack.values));
        cursor += 2 + (size_t)back_count * 2;
        R16(input_count, t, cursor);
        TRY(vfrom(t, cursor + 2, &input.values));
        cursor += 2 + (size_t)input_count * 2;
        R16(ahead_count, t, cursor);
        TRY(vfrom(t, cursor + 2, &lookahead.values));
        cursor += 2 + (size_t)ahead_count * 2;
        R16(records, t, cursor);
        if (input_count == 0) return OK;
        int yes;
        TRY(seq_before(&backtrack, g, at, back_count, &yes));
        if (!yes) return OK;
        TRY(seq_from(&input, g, at, input_count, &yes));
        if (!yes) return OK;
        TRY(seq_from(&lookahead, g, at + input_count, ahead_count, &yes));
        if (!yes) return OK;
        FROM(lookups, t, cursor + 2);
        *applied = 1;
        return gsub_records(p, lookups, records, g, at, input_count, depth, next);
    }
    return OK;
}

static int gsub_subtable(const parsed *p, uint16_t kind, view t, glyphs_t *g, size_t at, int depth, size_t *next, int *applied) {
    uint16_t glyph = g->items[at];
    R16(format, t, 0);
    switch (kind) {
    case 1: {
        R16(coverage_offset, t, 2);
        int32_t covered;
        TRY(coverage_at(t, coverage_offset, glyph, &covered));
        if (covered < 0) return OK;
        uint16_t with;
        if (format == 1) {
            R16(delta, t, 4);
            with = (uint16_t)(glyph + delta);
        } else if (format == 2) {
            R16(count, t, 4);
            if ((uint32_t)covered >= count) return OK;
            TRY(rd16(t, 6 + (size_t)covered * 2, &with));
        } else {
            return OK;
        }
        g->items[at] = with;
        *applied = 1, *next = at + 1;
        return OK;
    }
    case 2: {
        if (format != 1) return OK;
        R16(coverage_offset, t, 2);
        int32_t covered;
        TRY(coverage_at(t, coverage_offset, glyph, &covered));
        if (covered < 0) return OK;
        R16(sequences, t, 4);
        if ((uint32_t)covered >= sequences) return OK;
        R16(sequence_offset, t, 6 + (size_t)covered * 2);
        FROM(seq, t, sequence_offset);
        R16(count, seq, 0);
        uint16_t with[FX_FONT_GLYPHS_CAPACITY];
        if (count > FX_FONT_GLYPHS_CAPACITY) return OK;
        for (size_t k = 0; k < count; k++) TRY(rd16(seq, 2 + k * 2, &with[k]));
        if (!glyphs_replace(g, at, 1, with, count)) return OK;
        *applied = 1, *next = at + count;
        return OK;
    }
    case 4: {
        if (format != 1) return OK;
        R16(coverage_offset, t, 2);
        int32_t covered;
        TRY(coverage_at(t, coverage_offset, glyph, &covered));
        if (covered < 0) return OK;
        R16(sets, t, 4);
        if ((uint32_t)covered >= sets) return OK;
        R16(set_offset, t, 6 + (size_t)covered * 2);
        FROM(set, t, set_offset);
        R16(ligatures, set, 0);
        for (size_t k = 0; k < ligatures; k++) {
            R16(ligature_offset, set, 2 + k * 2);
            FROM(ligature, set, ligature_offset);
            R16(components, ligature, 2);
            if (components == 0 || at + components > g->len) continue;
            int matched = 1;
            for (size_t c = 1; c < components; c++) {
                R16(want, ligature, 4 + (c - 1) * 2);
                if (g->items[at + c] != want) {
                    matched = 0;
                    break;
                }
            }
            if (!matched) continue;
            R16(result, ligature, 0);
            glyphs_replace(g, at, components, &result, 1);
            *applied = 1, *next = at + 1;
            return OK;
        }
        return OK;
    }
    case 5: return gsub_context(p, t, format, g, at, depth, next, applied);
    case 6: return gsub_chained(p, t, format, g, at, depth, next, applied);
    default: return OK;
    }
}

static int gsub_apply_at(const parsed *p, uint16_t index, glyphs_t *g, size_t at, int depth, size_t *next, int *applied) {
    *applied = 0;
    view t = p->gsub;
    R16(list_offset, t, 8);
    FROM(list, t, list_offset);
    R16(count, list, 0);
    if (index >= count) return OK;
    R16(lookup_offset, list, 2 + (size_t)index * 2);
    FROM(lookup, list, lookup_offset);
    R16(kind, lookup, 0);
    R16(subtables, lookup, 4);
    for (size_t k = 0; k < subtables; k++) {
        R16(sub_offset, lookup, 6 + k * 2);
        FROM(sub, lookup, sub_offset);
        uint16_t sub_kind = kind;
        if (kind == 7) {
            TRY(rd16(sub, 2, &sub_kind));
            R32(extension, sub, 4);
            TRY(vfrom(sub, extension, &sub));
        }
        TRY(gsub_subtable(p, sub_kind, sub, g, at, depth, next, applied));
        if (*applied) return OK;
    }
    return OK;
}

/* The language system to use: DFLT's default, else the first script's. */
static int gsub_language(view scripts, view *out, int *present) {
    *present = 0;
    R16(count, scripts, 0);
    if (count == 0) return OK;
    size_t chosen = 0;
    for (size_t k = 0; k < count; k++) {
        R32(tag, scripts, 2 + k * 6);
        if (tag == TAG('D', 'F', 'L', 'T')) {
            chosen = k;
            break;
        }
    }
    R16(script_offset, scripts, 2 + chosen * 6 + 4);
    FROM(script, scripts, script_offset);
    R16(def, script, 0);
    if (def != 0) return *present = 1, vfrom(script, def, out);
    R16(languages, script, 2);
    if (languages == 0) return OK;
    R16(first, script, 4 + 4);
    return *present = 1, vfrom(script, first, out);
}

static int gsub_feature(view list, uint16_t index, const uint32_t *features, size_t feature_count, uint16_t *lookups, size_t *n) {
    R16(records, list, 0);
    if (index >= records) return OK;
    size_t record = 2 + (size_t)index * 6;
    R32(tag, list, record);
    size_t f = 0;
    while (f < feature_count && features[f] != tag) f++;
    if (f == feature_count) return OK;
    R16(offset, list, record + 4);
    FROM(t, list, offset);
    R16(indices, t, 2);
    for (size_t k = 0; k < indices; k++) {
        if (*n == MAX_LOOKUPS) return OK;
        TRY(rd16(t, 4 + k * 2, &lookups[*n]));
        ++*n;
    }
    return OK;
}

static int gsub_apply(const parsed *p, glyphs_t *g, const uint32_t *features, size_t feature_count) {
    view t = p->gsub;
    R16(scripts_offset, t, 4);
    FROM(scripts, t, scripts_offset);
    R16(features_offset, t, 6);
    FROM(feature_list, t, features_offset);
    view system;
    int present;
    TRY(gsub_language(scripts, &system, &present));
    if (!present) return OK;
    uint16_t lookups[MAX_LOOKUPS];
    size_t n = 0;
    R16(required_feature, system, 2);
    if (required_feature != 0xFFFF) TRY(gsub_feature(feature_list, required_feature, features, feature_count, lookups, &n));
    R16(feature_count_here, system, 4);
    for (size_t k = 0; k < feature_count_here; k++) {
        R16(index, system, 6 + k * 2);
        TRY(gsub_feature(feature_list, index, features, feature_count, lookups, &n));
    }
    sort_u16(lookups, n);
    size_t unique = 0;
    for (size_t k = 0; k < n; k++) {
        if (k > 0 && lookups[k] == lookups[k - 1]) continue;
        lookups[unique++] = lookups[k];
    }
    for (size_t k = 0; k < unique; k++) {
        size_t at = 0;
        while (at < g->len) {
            size_t next;
            int applied;
            TRY(gsub_apply_at(p, lookups[k], g, at, 0, &next, &applied));
            at = applied ? next : at + 1;
        }
    }
    return OK;
}

int fx_font_substitute(const fx_font *font, glyphs_t *glyphs, const uint32_t *features, size_t feature_count) {
    if (!font->parsed.has_gsub) return OK;
    return gsub_apply(&font->parsed, glyphs, features, feature_count);
}

/* ---- UTF-8 and emoji clusters ---------------------------------------------------- */

static size_t utf8_length(uint8_t b) {
    if (b < 0x80) return 1;
    if (b >= 0xC0 && b <= 0xDF) return 2;
    if (b >= 0xE0 && b <= 0xEF) return 3;
    if (b >= 0xF0 && b <= 0xF7) return 4;
    return 0;
}

/* Exactly `n` bytes as one character, as std.unicode decodes them. */
static int utf8_exact(const uint8_t *s, size_t n, uint32_t *cp) {
    if (n == 1) return *cp = s[0], 1;
    uint32_t v = s[0] & (n == 2 ? 0x1F : n == 3 ? 0x0F : 0x07);
    for (size_t i = 1; i < n; i++) {
        if ((s[i] & 0xC0) != 0x80) return 0;
        v = v << 6 | (s[i] & 0x3F);
    }
    if (n == 2 && v < 0x80) return 0;
    if (n == 3 && (v < 0x800 || (v >= 0xD800 && v <= 0xDFFF))) return 0;
    if (n == 4 && (v < 0x10000 || v > 0x10FFFF)) return 0;
    *cp = v;
    return 1;
}

uint32_t fx_font_decode(const uint8_t *text, size_t len, size_t at, size_t *length) {
    size_t n = utf8_length(text[at]);
    uint32_t cp;
    if (n == 0 || at + n > len || !utf8_exact(text + at, n, &cp)) return *length = 1, 0xFFFD;
    *length = n;
    return cp;
}

int fx_font_measure(const fx_font *font, float scale, const uint8_t *text, size_t len, float *width) {
    float total = 0;
    int have_previous = 0;
    uint16_t previous = 0;
    size_t i = 0;
    while (i < len) {
        size_t n = utf8_length(text[i]);
        if (n == 0) {
            i++;
            continue;
        }
        if (i + n > len) break;
        uint32_t cp;
        if (!utf8_exact(text + i, n, &cp)) {
            i += n;
            continue;
        }
        i += n;
        uint16_t glyph = fx_font_glyph_for(font, cp);
        if (have_previous) {
            int16_t k;
            TRY(fx_font_kern(font, previous, glyph, &k));
            total += (float)k * scale;
        }
        uint16_t advance;
        TRY(fx_font_advance(font, glyph, &advance));
        total += (float)advance * scale;
        previous = glyph;
        have_previous = 1;
    }
    *width = total;
    return OK;
}

static int is_modifier(uint32_t cp) { return cp >= 0x1F3FB && cp <= 0x1F3FF; }
static int is_regional(uint32_t cp) { return cp >= 0x1F1E6 && cp <= 0x1F1FF; }
static int is_tag(uint32_t cp) { return cp >= 0xE0020 && cp <= 0xE007F; }
static int extends(uint32_t cp) { return cp == 0xFE0E || cp == 0xFE0F || cp == 0x20E3 || is_modifier(cp) || is_tag(cp); }

int fx_font_is_invisible(uint32_t cp) {
    switch (cp) {
    case 0x00AD: case 0x034F: case 0x061C: case 0x115F: case 0x1160: case 0x17B4: case 0x17B5: case 0x3164: case 0xFEFF: case 0xFFA0:
        return 1;
    default:
        return (cp >= 0x180B && cp <= 0x180F) || (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202E) ||
               (cp >= 0x2060 && cp <= 0x206F) || (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0x1BCA0 && cp <= 0x1BCA3) ||
               (cp >= 0x1D173 && cp <= 0x1D17A) || (cp >= 0xE0000 && cp <= 0xE0FFF);
    }
}

size_t fx_font_cluster_end(const uint8_t *text, size_t len, size_t start) {
    if (start >= len) return len;
    size_t n;
    uint32_t first = fx_font_decode(text, len, start, &n);
    size_t at = start + n;
    if (is_regional(first)) {
        if (at < len && is_regional(fx_font_decode(text, len, at, &n))) at += n;
        return at;
    }
    while (at < len) {
        uint32_t next = fx_font_decode(text, len, at, &n);
        if (extends(next)) {
            at += n;
            continue;
        }
        if (next == 0x200D) {
            at += n;
            if (at < len) {
                fx_font_decode(text, len, at, &n);
                at += n;
            }
            continue;
        }
        break;
    }
    return at;
}

static size_t character_start(const uint8_t *text, size_t at) {
    size_t i = at;
    for (size_t steps = 0; i > 0 && steps < 3 && (text[i] & 0xC0) == 0x80; steps++) i--;
    return (text[i] & 0xC0) == 0x80 ? at : i;
}

static int is_continuation(const uint8_t *text, size_t len, size_t at) {
    size_t n;
    uint32_t here = fx_font_decode(text, len, at, &n);
    if (extends(here) || here == 0x200D) return 1;
    if (at == 0) return 0;
    uint32_t previous = fx_font_decode(text, len, character_start(text, at - 1), &n);
    return previous == 0x200D || (is_regional(here) && is_regional(previous));
}

size_t fx_font_cluster_start(const uint8_t *text, size_t len, size_t end) {
    if (end == 0) return 0;
    size_t from = end;
    for (size_t steps = 0; from > 0 && steps < 64; steps++) {
        from = character_start(text, from - 1);
        if (!is_continuation(text, len, from)) break;
    }
    size_t at = from, start = from;
    while (at < end) {
        start = at;
        at = fx_font_cluster_end(text, len, at);
    }
    return start;
}

int fx_font_is_emoji_by_default(uint32_t cp) {
    static const uint32_t ranges[][2] = {
        {0x231A, 0x231B},   {0x23E9, 0x23EC},   {0x23F0, 0x23F0},   {0x23F3, 0x23F3},   {0x25FD, 0x25FE},   {0x2614, 0x2615},
        {0x2648, 0x2653},   {0x267F, 0x267F},   {0x2693, 0x2693},   {0x26A1, 0x26A1},   {0x26AA, 0x26AB},   {0x26BD, 0x26BE},
        {0x26C4, 0x26C5},   {0x26CE, 0x26CE},   {0x26D4, 0x26D4},   {0x26EA, 0x26EA},   {0x26F2, 0x26F3},   {0x26F5, 0x26F5},
        {0x26FA, 0x26FA},   {0x26FD, 0x26FD},   {0x2705, 0x2705},   {0x270A, 0x270B},   {0x2728, 0x2728},   {0x274C, 0x274C},
        {0x274E, 0x274E},   {0x2753, 0x2755},   {0x2757, 0x2757},   {0x2795, 0x2797},   {0x27B0, 0x27B0},   {0x27BF, 0x27BF},
        {0x2B1B, 0x2B1C},   {0x2B50, 0x2B50},   {0x2B55, 0x2B55},   {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E},
        {0x1F191, 0x1F19A}, {0x1F1E6, 0x1F1FF}, {0x1F201, 0x1F201}, {0x1F21A, 0x1F21A}, {0x1F22F, 0x1F22F}, {0x1F232, 0x1F236},
        {0x1F238, 0x1F23A}, {0x1F250, 0x1F251}, {0x1F300, 0x1F5FF}, {0x1F600, 0x1F64F}, {0x1F680, 0x1F6FF}, {0x1F7E0, 0x1F7F0},
        {0x1F90C, 0x1F9FF}, {0x1FA70, 0x1FAFF},
    };
    for (size_t i = 0; i < sizeof ranges / sizeof ranges[0]; i++)
        if (cp >= ranges[i][0] && cp <= ranges[i][1]) return 1;
    return 0;
}

int fx_font_wants_emoji(const uint8_t *cluster, size_t len) {
    if (len == 0) return 0;
    size_t n;
    uint32_t first = fx_font_decode(cluster, len, 0, &n);
    if (is_regional(first)) return 1;
    if (n >= len) return fx_font_is_emoji_by_default(first);
    size_t m;
    return fx_font_decode(cluster, len, n, &m) != 0xFE0E;
}

/* ---- fallback ---------------------------------------------------------------------- */

uint8_t fx_font_face_for(const fx_font *const *faces, size_t count, const uint8_t *cluster, size_t len) {
    size_t n;
    uint32_t first = fx_font_decode(cluster, len, 0, &n);
    int wanted = fx_font_wants_emoji(cluster, len);
    if (!wanted && fx_font_glyph_for(faces[0], first) != 0) return 0;
    for (size_t k = 1; k < count; k++)
        if (fx_font_glyph_for(faces[k], first) != 0) return (uint8_t)k;
    return 0;
}

void fx_font_run_init(fx_font_run *run, const fx_font *const *faces, size_t face_count, const uint8_t *text, size_t len) {
    memset(run, 0, sizeof *run);
    run->faces = faces;
    run->face_count = face_count;
    run->text = text;
    run->len = len;
}

static const uint32_t run_features[2] = {TAG('c', 'c', 'm', 'p'), TAG('l', 'i', 'g', 'a')};

static void run_fill(fx_font_run *run) {
    size_t start = run->at, end = fx_font_cluster_end(run->text, run->len, start);
    run->at = end;
    const uint8_t *cluster = run->text + start;
    size_t len = end - start;
    run->face = fx_font_face_for(run->faces, run->face_count, cluster, len);
    run->start = (uint32_t)start;
    run->end = (uint32_t)end;
    run->pending.len = 0;
    run->taken = 0;

    const fx_font *font = run->faces[run->face];
    size_t at = 0, characters = 0, hidden_count = 0;
    uint16_t hidden[8];
    while (at < len) {
        size_t n;
        uint32_t cp = fx_font_decode(cluster, len, at, &n);
        at += n;
        characters++;
        uint16_t glyph = fx_font_glyph_for(font, cp);
        if (fx_font_is_invisible(cp)) {
            if (glyph == 0) continue;
            if (hidden_count < 8) hidden[hidden_count++] = glyph;
        }
        if (!glyphs_append(&run->pending, glyph)) break;
    }
    if ((run->face != 0 || characters > 1) && font->parsed.has_gsub) (void)gsub_apply(&font->parsed, &run->pending, run_features, 2);
    if (hidden_count == 0) return;
    size_t kept = 0;
    for (size_t i = 0; i < run->pending.len; i++) {
        uint16_t glyph = run->pending.items[i];
        size_t h = 0;
        while (h < hidden_count && hidden[h] != glyph) h++;
        if (h < hidden_count) continue;
        run->pending.items[kept++] = glyph;
    }
    run->pending.len = kept;
}

int fx_font_run_next(fx_font_run *run, fx_font_placed *out) {
    while (run->taken >= run->pending.len) {
        if (run->at >= run->len || run->face_count == 0) return 0;
        run_fill(run);
    }
    out->face = run->face;
    out->glyph = run->pending.items[run->taken++];
    out->start = run->start;
    out->end = run->end;
    return 1;
}

int fx_font_fallback_measure(const fx_font *const *faces, size_t face_count, float pixels_per_em, const uint8_t *text, size_t len, float *width) {
    float total = 0;
    int have_previous = 0;
    fx_font_placed previous = {0, 0, 0, 0}, placed;
    fx_font_run run;
    fx_font_run_init(&run, faces, face_count, text, len);
    while (fx_font_run_next(&run, &placed)) {
        const fx_font *font = faces[placed.face];
        float scale = fx_font_scale_for(font, pixels_per_em);
        if (have_previous && previous.face == placed.face) {
            int16_t k;
            TRY(fx_font_kern(font, previous.glyph, placed.glyph, &k));
            total += (float)k * scale;
        }
        uint16_t advance;
        TRY(fx_font_advance(font, placed.glyph, &advance));
        total += (float)advance * scale;
        previous = placed;
        have_previous = 1;
    }
    *width = total;
    return OK;
}

