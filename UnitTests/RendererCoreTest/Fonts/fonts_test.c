/* SPDX-License-Identifier: BSD-2-Clause */
/* The C API against a font built byte by byte (the same one the Zig, C3 and
   C# tests open), and every pixel of it pinned: the numbers here are the
   ones every binding has to give. Run with `zig build test-native`. */
#include <fluxion_font.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Two glyphs over a 1000-unit em: A is a quadratic arch with a square hole,
   B is A again as a composite, halved and moved; B after A kerns by -70. */
static const char fixture_hex[] = "000100000008000000000000636d6170000000000000008c0000002c676c796600000000000000b8000000486865616400000000000001000000003668686561000000000000013800000024686d7478000000000000015c0000000c6b65726e0000000000000168000000186c6f63610000000000000180000000086d61787000000000000001880000000600000001000300010000000c00040020000000040004000100000042ffff00000041ffffffc00001000000000002006400000384038400020006000001000101010101006401900190fe0c000000c8000000000384fc7c006400c80000ff3800ffff0064ffec01f401ae000b00010032ffec20000001000000010000000000005f0f3cf5000003e8000000000000000000000000000000000000ffec03e80384000000080002000000000000000100000320ff38005a03e800000000000000010000000000000000000000000000000301f4000003e800640258003200000001000000140001000100060000000000010002ffba00000000001a00240000500000030000";

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

static void *heap(void *context, void *memory, size_t old_size, size_t new_size, size_t align) {
    (void)context, (void)old_size, (void)align;
    if (new_size == 0) {
        free(memory);
        return NULL;
    }
    return realloc(memory, new_size);
}
static const fx_font_allocator gpa = {heap, NULL};

static uint32_t fnv(const uint8_t *bytes, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) h = (h ^ bytes[i]) * 16777619u;
    return h;
}

int main(void) {
    static uint8_t bytes[sizeof fixture_hex / 2];
    for (size_t i = 0; i < sizeof bytes; i++) {
        unsigned v;
        sscanf(fixture_hex + 2 * i, "%2x", &v);
        bytes[i] = (uint8_t)v;
    }
    CHECK(fx_font_abi_version() == FX_FONT_ABI_VERSION);
    CHECK(strcmp(fx_font_status_name(FX_FONT_MISSING_TABLE), "missing table") == 0);

    fx_font *font = malloc(fx_font_size());
    CHECK(fx_font_init(font, bytes, sizeof bytes) == FX_FONT_OK);
    CHECK(fx_font_glyph_count(font) == 3);
    CHECK(fx_font_glyph_for(font, 'A') == 1 && fx_font_glyph_for(font, 'B') == 2 && fx_font_glyph_for(font, 'C') == FX_FONT_NOTDEF);
    CHECK(!fx_font_is_postscript(font));

    uint16_t advance;
    int16_t kern;
    CHECK(fx_font_advance(font, 2, &advance) == FX_FONT_OK && advance == 600);
    CHECK(fx_font_kern(font, 1, 2, &kern) == FX_FONT_OK && kern == -70);
    CHECK(fx_font_kern(font, 2, 1, &kern) == FX_FONT_OK && kern == 0);

    float scale = fx_font_scale_for(font, 20), width;
    CHECK(scale == 0.02f);
    CHECK(fx_font_line_height(font, scale) == 1090 * 0.02f);
    CHECK(fx_font_measure(font, 1, (const uint8_t *)"AB", 2, &width) == FX_FONT_OK && width == 1530);

    fx_font_outline shape = {0};
    CHECK(fx_font_outline_of(font, &gpa, 2, &shape) == FX_FONT_OK);
    CHECK(fx_font_outline_contours(&shape) == 2);
    fx_font_bounds box = fx_font_outline_bounds(&shape);
    CHECK(box.min_x == 100 && box.min_y == -20 && box.max_x == 500 && box.max_y == 430);
    fx_font_outline_free(&shape, &gpa);

    for (uint16_t glyph = 1; glyph <= 2; glyph++) {
        fx_font_rendered r;
        CHECK(fx_font_render(font, &gpa, glyph, 0.05f, &r) == FX_FONT_OK);
        uint32_t hash = fnv(r.pixels, (size_t)r.width * r.height);
        printf("glyph %u: %ux%u at %d,%d advance %g hash %08x\n", glyph, r.width, r.height, r.left, r.top, r.advance, hash);
        if (glyph == 1) CHECK(r.advance == 50 && r.width == 40 && r.height == 45 && r.left == 5 && r.top == 45 && hash == 0x24db4a53u);
        else CHECK(r.advance == 30 && r.width == 20 && r.height == 23 && r.left == 5 && r.top == 22 && hash == 0x269bad41u);
        free(r.pixels);
    }

    /* A file cut short fails the same way everywhere. */
    CHECK(fx_font_init(font, bytes, 100) == FX_FONT_OUT_OF_BOUNDS);
    CHECK(fx_font_init(font, bytes + 1, sizeof bytes - 1) == FX_FONT_NOT_A_FONT);
    uint32_t members;
    CHECK(fx_font_collection_count(bytes, sizeof bytes, &members) == FX_FONT_OK && members == 1);

    /* Clusters: a family is one, and so is a flag. */
    const char *family = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9x";
    CHECK(fx_font_cluster_end((const uint8_t *)family, strlen(family), 0) == 11);
    CHECK(fx_font_cluster_start((const uint8_t *)family, strlen(family), 11) == 0);
    CHECK(fx_font_wants_emoji((const uint8_t *)family, 11));

    free(font);
    if (failures) return 1;
    puts("fluxion font C tests passed");
    return 0;
}
