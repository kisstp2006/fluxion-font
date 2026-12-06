/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Fluxion Font - the C core.
 *
 * A TrueType or OpenType file, and the pixels it describes: the tables
 * parsed, a character to its glyph, a glyph to its outline (TrueType
 * contours or CFF charstrings), the outline to antialiased coverage, colour
 * glyphs (COLR layers and paints, CBDT pictures) to RGBA, kerning from GPOS
 * or kern, an emoji sequence put together by GSUB, and which of several
 * fonts draws each part of a run of text.
 *
 * The Zig module, the C# binding and the C3 module all call these, so a
 * glyph comes out the same bytes whichever language asked for it.
 *
 * Conventions
 *   - Every function that can fail returns an fx_font_status (0 = FX_FONT_OK).
 *   - The font's bytes are borrowed: an fx_font holds pointers into them, so
 *     they must outlive it.
 *   - Nothing allocates except through an fx_font_allocator the caller hands
 *     in, and only outlines, bitmaps and colour pictures need one. What the
 *     library hands back is freed through the same allocator, with the same
 *     size and alignment it was asked for with.
 *   - An fx_font may be read from several threads at once. Its two caches
 *     (the ASCII glyphs, recent kerning pairs) are filled with single atomic
 *     stores of self-checking words, so a reader never sees half of one.
 *   - Nothing here trusts the file: every offset is checked against the
 *     length it points into.
 */
#ifndef FLUXION_FONT_H
#define FLUXION_FONT_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(FX_FONT_SHARED)
# ifdef FX_FONT_BUILD
#  define FX_FONT_API __declspec(dllexport)
# else
#  define FX_FONT_API __declspec(dllimport)
# endif
#elif defined(FX_FONT_SHARED) && defined(FX_FONT_BUILD) && defined(__GNUC__)
# define FX_FONT_API __attribute__((visibility("default")))
#else
# define FX_FONT_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define FX_FONT_ABI_VERSION 1u

typedef enum fx_font_status {
    FX_FONT_OK = 0,
    /* A read ran past the end of what it was reading: a truncated file, or
       an offset that points outside it. */
    FX_FONT_OUT_OF_BOUNDS = 1,
    /* The file does not begin with a version this can read. */
    FX_FONT_NOT_A_FONT = 2,
    /* A TrueType collection: fx_font_init_member opens one of its fonts. */
    FX_FONT_IS_A_COLLECTION = 3,
    /* A table the font cannot do without is not there. */
    FX_FONT_MISSING_TABLE = 4,
    /* A table whose contents make no sense. */
    FX_FONT_MALFORMED = 5,
    /* The allocator said no. */
    FX_FONT_OUT_OF_MEMORY = 6,
    /* A colour glyph larger than FX_FONT_MAX_SIDE pixels a side. */
    FX_FONT_TOO_LARGE = 7,
    /* A colour picture the decoder refused, or one smaller than it said. */
    FX_FONT_BAD_PICTURE = 8
} fx_font_status;

/* The glyph a font draws for a character it has nothing for. */
#define FX_FONT_NOTDEF 0u
/* The largest colour picture drawn, a side. */
#define FX_FONT_MAX_SIDE 1024u
/* The most glyphs fx_font_glyphs holds: one cluster's worth. */
#define FX_FONT_GLYPHS_CAPACITY 64u
/* Pair adjustment subtables kept from GPOS, in lookup order. */
#define FX_FONT_KERN_SUBTABLES 64u
/* Kerning pairs remembered per font, direct-mapped. */
#define FX_FONT_KERN_CACHE 1024u

/* Memory, the one way. `memory` NULL is an allocation; `new_size` 0 is a
   free (and returns NULL); otherwise a resize that keeps the contents. */
typedef void *(*fx_font_realloc_fn)(void *context, void *memory, size_t old_size, size_t new_size, size_t align);

typedef struct fx_font_allocator {
    fx_font_realloc_fn realloc;
    void *context;
} fx_font_allocator;

/* A window onto part of the file. */
typedef struct fx_font_view {
    const uint8_t *data;
    size_t len;
} fx_font_view;

/* A CFF INDEX: a counted list of byte strings. */
typedef struct fx_font_cff_index {
    fx_font_view offsets;
    fx_font_view data;
    uint16_t count;
    uint8_t offset_size;
} fx_font_cff_index;

/* The container: the whole file, and where this font's directory is in it -
   zero for a plain font, elsewhere for one taken out of a collection. */
typedef struct fx_font_file {
    const uint8_t *bytes;
    size_t len;
    size_t directory_at;
    uint16_t table_count;
} fx_font_file;

/* Outline kinds. */
#define FX_FONT_OUTLINES_NONE 0u
#define FX_FONT_OUTLINES_TRUETYPE 1u
#define FX_FONT_OUTLINES_POSTSCRIPT 2u

/* Everything fx_font_init read, kept as numbers and views into the file. */
typedef struct fx_font_parsed {
    /* head */
    uint16_t units_per_em;
    int16_t x_min, y_min, x_max, y_max;
    uint8_t long_loca;
    /* hhea */
    int16_t ascender, descender, line_gap;
    uint16_t advance_width_max, metric_count;
    /* maxp */
    uint16_t glyph_count;
    /* OS/2, when it is there and long enough */
    uint8_t has_os2, use_typo_metrics;
    int16_t typo_ascender, typo_descender, typo_line_gap;
    fx_font_view hmtx;
    /* cmap: the chosen subtable */
    fx_font_view cmap;
    uint16_t cmap_format;
    uint8_t cmap_symbol;
    /* glyf and loca, or CFF */
    uint8_t outlines;
    uint8_t cff_cid;
    fx_font_view glyf, loca;
    fx_font_view cff, cff_fd_select;
    fx_font_cff_index cff_char_strings, cff_global_subrs, cff_local_subrs, cff_fd_array;
    uint32_t cff_charset;
    /* GPOS pair kerning: where each subtable starts, and which start a lookup */
    fx_font_view gpos;
    uint64_t kern_firsts;
    uint32_t kern_subtables[FX_FONT_KERN_SUBTABLES];
    uint8_t kern_count;
    /* kern, COLR, CPAL, CBLC and CBDT, GSUB */
    uint8_t has_kern, has_colr, has_cpal, has_bitmaps, has_gsub;
    fx_font_view kern, colr, cpal, cblc, cbdt, gsub;
    uint16_t colr_version, cpal_entries, cpal_first;
    /* Caches: glyph + 1 per ASCII character, and recent kerning pairs as
       (1 << 63) | (uint16 value) << 32 | left << 16 | right. Zero is empty. */
    uint32_t ascii[128];
    uint64_t kern_cache[FX_FONT_KERN_CACHE];
} fx_font_parsed;

typedef struct fx_font {
    fx_font_file file;
    fx_font_parsed parsed;
} fx_font;

FX_FONT_API uint32_t fx_font_abi_version(void);
FX_FONT_API const char *fx_font_status_name(int status);
/* sizeof(fx_font), for a binding that keeps one in memory of its own. */
FX_FONT_API size_t fx_font_size(void);

/* ---- opening ---------------------------------------------------------- */

/* Open a font. A collection is FX_FONT_IS_A_COLLECTION. */
FX_FONT_API int fx_font_init(fx_font *font, const uint8_t *bytes, size_t len);
/* The index'th font of a collection or, at zero, a file that is one font. */
FX_FONT_API int fx_font_init_member(fx_font *font, const uint8_t *bytes, size_t len, uint32_t index);
/* How many fonts a file holds: one for a plain font. */
FX_FONT_API int fx_font_collection_count(const uint8_t *bytes, size_t len, uint32_t *count);

/* ---- what a renderer asks --------------------------------------------- */

FX_FONT_API int fx_font_is_postscript(const fx_font *font);
FX_FONT_API uint16_t fx_font_glyph_count(const fx_font *font);
/* The glyph that draws a character, or FX_FONT_NOTDEF. */
FX_FONT_API uint16_t fx_font_glyph_for(const fx_font *font, uint32_t codepoint);
/* Pixels per font unit at `pixels_per_em`. */
FX_FONT_API float fx_font_scale_for(const fx_font *font, float pixels_per_em);
/* How far the pen moves after a glyph, in font units. */
FX_FONT_API int fx_font_advance(const fx_font *font, uint16_t glyph, uint16_t *advance);
/* How much closer two glyphs sit, in font units: GPOS pair adjustments, or
   the kern table when the font has no GPOS kerning. */
FX_FONT_API int fx_font_kern(const fx_font *font, uint16_t left, uint16_t right, int16_t *value);
/* Ascent, descent (negative) and baseline to baseline, at `scale`: OS/2's
   typographic metrics when the font asks for them, hhea's otherwise. */
FX_FONT_API float fx_font_ascent(const fx_font *font, float scale);
FX_FONT_API float fx_font_descent(const fx_font *font, float scale);
FX_FONT_API float fx_font_line_height(const fx_font *font, float scale);
/* How wide a run of UTF-8 is at `scale`, kerning included. Invalid UTF-8 is
   skipped. */
FX_FONT_API int fx_font_measure(const fx_font *font, float scale, const uint8_t *text, size_t len, float *width);

/* ---- outlines ----------------------------------------------------------- */

typedef struct fx_font_point {
    float x, y;
} fx_font_point;

typedef struct fx_font_bounds {
    float min_x, min_y, max_x, max_y;
} fx_font_bounds;

#define FX_FONT_MOVE 0u
#define FX_FONT_LINE 1u
#define FX_FONT_QUADRATIC 2u
#define FX_FONT_CUBIC 3u
#define FX_FONT_CLOSE 4u

/* One step of a contour. A move or a line uses p[0]; a quadratic is its
   control and its end; a cubic its two controls and its end. */
typedef struct fx_font_command {
    uint32_t kind;
    fx_font_point p[3];
} fx_font_command;

/* A glyph's shape, owning its commands. Zero-initialised is empty. */
typedef struct fx_font_outline {
    fx_font_command *commands;
    size_t len;
    size_t capacity;
} fx_font_outline;

/* A glyph's shape in font units, y up, into `out` (cleared first). */
FX_FONT_API int fx_font_outline_of(const fx_font *font, const fx_font_allocator *allocator, uint16_t glyph, fx_font_outline *out);
FX_FONT_API void fx_font_outline_free(fx_font_outline *outline, const fx_font_allocator *allocator);
FX_FONT_API fx_font_bounds fx_font_outline_bounds(const fx_font_outline *outline);
FX_FONT_API size_t fx_font_outline_contours(const fx_font_outline *outline);
/* x * sx + ox, y * sy + oy. */
FX_FONT_API void fx_font_outline_transform(fx_font_outline *outline, float sx, float sy, float ox, float oy);
/* x' = a x + c y + dx, y' = b x + d y + dy. */
FX_FONT_API void fx_font_outline_affine(fx_font_outline *outline, float a, float b, float c, float d, float dx, float dy);
FX_FONT_API int fx_font_outline_append(fx_font_outline *outline, const fx_font_allocator *allocator, const fx_font_outline *other);

/* ---- rasterising -------------------------------------------------------- */

/* Where a glyph of `bounds` (font units) goes at `scale`, and how big its
   bitmap is. */
typedef struct fx_font_placement {
    float scale;
    uint32_t width, height;
    float offset_x, offset_y;
    int32_t left, top;
} fx_font_placement;

FX_FONT_API fx_font_placement fx_font_place(fx_font_bounds bounds, float scale);
/* Scale, flip y and move the outline into the placement's bitmap. */
FX_FONT_API void fx_font_placement_apply(const fx_font_placement *placement, fx_font_outline *outline);
/* An outline already in pixels (y down) to `width` x `height` bytes of
   coverage, through the allocator (alignment 1). Nothing for an empty size. */
FX_FONT_API int fx_font_rasterize(const fx_font_allocator *allocator, const fx_font_outline *outline, uint32_t width, uint32_t height, uint8_t **pixels);

/* A glyph rasterised: the bitmap (width * height bytes, NULL when empty),
   where it sits relative to the pen, and how far the pen moves. */
typedef struct fx_font_rendered {
    uint8_t *pixels;
    uint32_t width, height;
    int32_t left, top;
    float advance;
} fx_font_rendered;

FX_FONT_API int fx_font_render(const fx_font *font, const fx_font_allocator *allocator, uint16_t glyph, float scale, fx_font_rendered *out);

/* ---- colour ------------------------------------------------------------- */

/* A picture decoded: straight RGBA, top row first. `pixels` is allocated
   through the allocator the decoder was handed (alignment 1, `len` bytes),
   and freed by the library. */
typedef struct fx_font_decoded {
    uint8_t *pixels;
    size_t len;
    uint32_t width, height;
} fx_font_decoded;

/* Turns a PNG into pixels. Nonzero is a refusal. */
typedef int (*fx_font_decode_fn)(void *context, const fx_font_allocator *allocator, const uint8_t *png, size_t len, fx_font_decoded *out);

/* A colour glyph drawn: straight RGBA, width * height * 4 bytes. */
typedef struct fx_font_colored {
    uint8_t *pixels;
    uint32_t width, height;
    int32_t left, top;
    float advance;
} fx_font_colored;

FX_FONT_API int fx_font_has_color(const fx_font *font, uint16_t glyph);
/* Draw a glyph in colour at `pixels_per_em`: COLR layers or paints, else a
   CBDT picture through `decode` (which may be NULL). `*found` is zero when
   the glyph has no colour form here. `foreground` is palette entry 0xFFFF. */
FX_FONT_API int fx_font_render_color(const fx_font *font, const fx_font_allocator *allocator, uint16_t glyph, float pixels_per_em,
                                     const uint8_t foreground[4], fx_font_decode_fn decode, void *decode_context,
                                     fx_font_colored *out, int *found);

/* ---- substitution and fallback ------------------------------------------ */

/* A short run of glyphs, substituted in place. */
typedef struct fx_font_glyphs {
    uint16_t items[FX_FONT_GLYPHS_CAPACITY];
    size_t len;
} fx_font_glyphs;

/* Run the GSUB lookups that `features` (tags, big-endian as numbers) name,
   for the default script. A font without GSUB leaves the glyphs alone. */
FX_FONT_API int fx_font_substitute(const fx_font *font, fx_font_glyphs *glyphs, const uint32_t *features, size_t feature_count);

/* One glyph of a run of text: which font (0 the text's own, then the
   fallbacks in order), and the bytes of the text it draws. */
typedef struct fx_font_placed {
    uint8_t face;
    uint16_t glyph;
    uint32_t start, end;
} fx_font_placed;

/* Walking a run of text a cluster at a time across several fonts. */
typedef struct fx_font_run {
    const fx_font *const *faces;
    size_t face_count;
    const uint8_t *text;
    size_t len;
    size_t at;
    fx_font_glyphs pending;
    size_t taken;
    uint8_t face;
    uint32_t start, end;
} fx_font_run;

FX_FONT_API void fx_font_run_init(fx_font_run *run, const fx_font *const *faces, size_t face_count, const uint8_t *text, size_t len);
/* The next glyph; zero at the end. */
FX_FONT_API int fx_font_run_next(fx_font_run *run, fx_font_placed *out);
/* Which font draws a cluster. */
FX_FONT_API uint8_t fx_font_face_for(const fx_font *const *faces, size_t face_count, const uint8_t *cluster, size_t len);
/* How wide a run of UTF-8 is at `pixels_per_em`, each glyph in the font that
   draws it, kerned within a font. */
FX_FONT_API int fx_font_fallback_measure(const fx_font *const *faces, size_t face_count, float pixels_per_em, const uint8_t *text, size_t len, float *width);

/* ---- emoji clusters ----------------------------------------------------- */

/* One character at `at` and its length; invalid UTF-8 is U+FFFD, one byte. */
FX_FONT_API uint32_t fx_font_decode(const uint8_t *text, size_t len, size_t at, size_t *length);
FX_FONT_API size_t fx_font_cluster_end(const uint8_t *text, size_t len, size_t start);
FX_FONT_API size_t fx_font_cluster_start(const uint8_t *text, size_t len, size_t end);
FX_FONT_API int fx_font_wants_emoji(const uint8_t *cluster, size_t len);
FX_FONT_API int fx_font_is_emoji_by_default(uint32_t codepoint);
FX_FONT_API int fx_font_is_invisible(uint32_t codepoint);

#ifdef __cplusplus
}
#endif

#endif
