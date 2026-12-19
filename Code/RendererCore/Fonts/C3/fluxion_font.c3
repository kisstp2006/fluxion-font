// SPDX-License-Identifier: MIT OR Apache-2.0
<*
 Fluxion Font for C3: a TrueType or OpenType file, and the pixels it
 describes, through its C core (../fluxion_font.h). Link the static library
 (`zig build native` -> zig-out/lib/fluxion_font_static.lib or
 libfluxion_font_static.a) or the shared one.

 ```c3
 import fluxion::renderercore::font;

 font::Font face = font::open(bytes)!;
 defer face.free();
 float width = face.measure(face.scale_for(16), "Hello")!;
 font::Rendered glyph = face.render(face.glyph_for('H'), face.scale_for(64))!;
 defer glyph.free();
 ```

 The bytes are borrowed: they must outlive the font. Pixels come from the C
 heap and go back with `free`. Every fallible function returns an Optional
 whose excuse names what the core said.
*>
module fluxion::renderercore::font;
import libc;

// ------------------------------------------------------------------- C ABI

const uint ABI_VERSION = 1;
const ushort NOTDEF = 0;
const usz GLYPHS_CAPACITY = 64;

alias ReallocFn = fn void*(void* context, void* memory, usz old_size, usz new_size, usz align);

struct CAllocator
{
	ReallocFn realloc;
	void* context;
}

struct Point { float x, y; }
struct Bounds { float min_x, min_y, max_x, max_y; }

<* What a `Command` is: its `kind`. *>
const uint MOVE = 0;
const uint LINE = 1;
const uint QUADRATIC = 2;
const uint CUBIC = 3;
const uint CLOSE = 4;

struct Command
{
	uint kind;
	Point[3] p;
}

<* A glyph's shape in font units, y up, from `Font.outline_of`. *>
struct Outline
{
	Command* commands;
	usz len;
	usz capacity;
}

struct Placement
{
	float scale;
	uint width, height;
	float offset_x, offset_y;
	int left, top;
}

<* A glyph's coverage, a byte a pixel, and where it sits relative to the pen. *>
struct Rendered
{
	char* pixels;
	uint width, height;
	int left, top;
	float advance;
}

struct Decoded
{
	char* pixels;
	usz len;
	uint width, height;
}

alias DecodeFn = fn CInt(void* context, CAllocator* allocator, char* png, usz len, Decoded* out);

<* A colour glyph: straight RGBA, where it sits, and its advance. *>
struct Colored
{
	char* pixels;
	uint width, height;
	int left, top;
	float advance;
}

struct Glyphs
{
	ushort[GLYPHS_CAPACITY] items;
	usz len;
}

<* One glyph of a run of text, which font draws it, and the bytes it draws. *>
struct Placed
{
	char face;
	ushort glyph;
	uint start, end;
}

<* A run of text, a cluster at a time, each in the font that has it. *>
struct Run
{
	Font* faces;
	usz face_count;
	char* text;
	usz len;
	usz at;
	Glyphs pending;
	usz taken;
	char face;
	uint start, end;
}

<* An open font: the core's `fx_font`, on the C heap. *>
typedef Font = void*;

extern fn uint fx_font_abi_version();
extern fn ZString fx_font_status_name(CInt status);
extern fn usz fx_font_size();
extern fn CInt fx_font_init_member(Font font, char* bytes, usz len, uint index);
extern fn CInt fx_font_collection_count(char* bytes, usz len, uint* count);
extern fn CInt fx_font_is_postscript(Font font);
extern fn ushort fx_font_glyph_count(Font font);
extern fn ushort fx_font_glyph_for(Font font, uint codepoint);
extern fn float fx_font_scale_for(Font font, float pixels_per_em);
extern fn CInt fx_font_advance(Font font, ushort glyph, ushort* advance);
extern fn CInt fx_font_kern(Font font, ushort left, ushort right, short* value);
extern fn float fx_font_ascent(Font font, float scale);
extern fn float fx_font_descent(Font font, float scale);
extern fn float fx_font_line_height(Font font, float scale);
extern fn CInt fx_font_measure(Font font, float scale, char* text, usz len, float* width);
extern fn CInt fx_font_outline_of(Font font, CAllocator* allocator, ushort glyph, Outline* out);
extern fn void fx_font_outline_free(Outline* outline, CAllocator* allocator);
extern fn Bounds fx_font_outline_bounds(Outline* outline);
extern fn usz fx_font_outline_contours(Outline* outline);
extern fn void fx_font_outline_transform(Outline* outline, float sx, float sy, float ox, float oy);
extern fn Placement fx_font_place(Bounds bounds, float scale);
extern fn void fx_font_placement_apply(Placement* placement, Outline* outline);
extern fn CInt fx_font_rasterize(CAllocator* allocator, Outline* outline, uint width, uint height, char** pixels);
extern fn CInt fx_font_render(Font font, CAllocator* allocator, ushort glyph, float scale, Rendered* out);
extern fn CInt fx_font_has_color(Font font, ushort glyph);
extern fn CInt fx_font_render_color(Font font, CAllocator* allocator, ushort glyph, float pixels_per_em, char* foreground, DecodeFn decode, void* decode_context, Colored* out, CInt* found);
extern fn CInt fx_font_substitute(Font font, Glyphs* glyphs, uint* features, usz feature_count);
extern fn void fx_font_run_init(Run* run, Font* faces, usz face_count, char* text, usz len);
extern fn CInt fx_font_run_next(Run* run, Placed* out);
extern fn char fx_font_face_for(Font* faces, usz face_count, char* cluster, usz len);
extern fn CInt fx_font_fallback_measure(Font* faces, usz face_count, float pixels_per_em, char* text, usz len, float* width);
extern fn uint fx_font_decode(char* text, usz len, usz at, usz* length);
extern fn usz fx_font_cluster_end(char* text, usz len, usz start);
extern fn usz fx_font_cluster_start(char* text, usz len, usz end);
extern fn CInt fx_font_wants_emoji(char* cluster, usz len);
extern fn CInt fx_font_is_invisible(uint codepoint);

// ------------------------------------------------------------------ status

faultdef OUT_OF_BOUNDS, NOT_A_FONT, IS_A_COLLECTION, MISSING_TABLE, MALFORMED, OUT_OF_MEMORY, TOO_LARGE, BAD_PICTURE;

fn fault status_fault(CInt status)
{
	switch (status)
	{
		case 1: return OUT_OF_BOUNDS;
		case 2: return NOT_A_FONT;
		case 3: return IS_A_COLLECTION;
		case 4: return MISSING_TABLE;
		case 6: return OUT_OF_MEMORY;
		case 7: return TOO_LARGE;
		case 8: return BAD_PICTURE;
		default: return MALFORMED;
	}
}

macro void? check(CInt status) @local
{
	if (status != 0) return status_fault(status)~;
}

fn ZString status_name(CInt status) => fx_font_status_name(status);
fn uint abi_version() => fx_font_abi_version();

fn void* heap_realloc(void* context, void* memory, usz old_size, usz new_size, usz align) @local
{
	if (new_size == 0)
	{
		libc::free(memory);
		return null;
	}
	return libc::realloc(memory, new_size);
}

<* The C heap, as the core asks for memory. *>
CAllocator heap = { &heap_realloc, null };

// ------------------------------------------------------------------- fonts

<*
 Open the `index`th font of a file: nought for a file that is one font, or
 any of a collection's.
*>
fn Font? open(char[] bytes, uint index = 0)
{
	Font font = (Font)libc::malloc(fx_font_size());
	if (!font) return OUT_OF_MEMORY~;
	CInt status = fx_font_init_member(font, bytes.ptr, bytes.len, index);
	if (status != 0)
	{
		libc::free((void*)font);
		return status_fault(status)~;
	}
	return font;
}

fn uint? collection_count(char[] bytes)
{
	uint count;
	check(fx_font_collection_count(bytes.ptr, bytes.len, &count))!;
	return count;
}

fn void Font.free(self) => libc::free((void*)self);
fn bool Font.is_postscript(self) => fx_font_is_postscript(self) != 0;
fn ushort Font.glyph_count(self) => fx_font_glyph_count(self);
fn ushort Font.glyph_for(self, uint codepoint) => fx_font_glyph_for(self, codepoint);
fn float Font.scale_for(self, float pixels_per_em) => fx_font_scale_for(self, pixels_per_em);
fn float Font.ascent(self, float scale) => fx_font_ascent(self, scale);
fn float Font.descent(self, float scale) => fx_font_descent(self, scale);
fn float Font.line_height(self, float scale) => fx_font_line_height(self, scale);
fn bool Font.has_color(self, ushort glyph) => fx_font_has_color(self, glyph) != 0;

fn ushort? Font.advance(self, ushort glyph)
{
	ushort value;
	check(fx_font_advance(self, glyph, &value))!;
	return value;
}

fn short? Font.kern(self, ushort left, ushort right)
{
	short value;
	check(fx_font_kern(self, left, right, &value))!;
	return value;
}

<* How wide UTF-8 text is at `scale`, kerned. *>
fn float? Font.measure(self, float scale, String text)
{
	float width;
	check(fx_font_measure(self, scale, text.ptr, text.len, &width))!;
	return width;
}

<* The shape of a glyph into `out`, which keeps its memory for the next. *>
fn void? Font.outline_of(self, ushort glyph, Outline* out) => check(fx_font_outline_of(self, &heap, glyph, out));

fn Rendered? Font.render(self, ushort glyph, float scale)
{
	Rendered out;
	check(fx_font_render(self, &heap, glyph, scale, &out))!;
	return out;
}

<*
 A glyph in colour: COLR layers or paints, or a CBDT picture through
 `decode` (which allocates its pixels with `libc::malloc`). Whether it has a
 colour form at all is `found`.
*>
fn Colored? Font.render_color(self, ushort glyph, float pixels_per_em, char[4] foreground = { 0, 0, 0, 255 }, bool* found = null, DecodeFn decode = null, void* context = null)
{
	Colored out;
	CInt has;
	check(fx_font_render_color(self, &heap, glyph, pixels_per_em, &foreground, decode, context, &out, &has))!;
	if (found) *found = has != 0;
	return out;
}

fn void? Font.substitute(self, Glyphs* glyphs, uint[] features) => check(fx_font_substitute(self, glyphs, features.ptr, features.len));

fn void Rendered.free(&self) => libc::free(self.pixels);
fn char[] Rendered.coverage(&self) => self.pixels[:(usz)self.width * self.height];
fn void Colored.free(&self) => libc::free(self.pixels);

fn void Outline.free(&self) => fx_font_outline_free(self, &heap);
fn Bounds Outline.bounds(&self) => fx_font_outline_bounds(self);
fn usz Outline.contours(&self) => fx_font_outline_contours(self);

fn Placement place(Bounds bounds, float scale) => fx_font_place(bounds, scale);
fn void Placement.apply(&self, Outline* outline) => fx_font_placement_apply(self, outline);

<* An outline already in pixels, y down, to a `width` by `height` coverage. *>
fn char*? rasterize(Outline* outline, uint width, uint height)
{
	char* pixels;
	check(fx_font_rasterize(&heap, outline, width, height, &pixels))!;
	return pixels;
}

// ---------------------------------------------------- clusters and fallback

fn usz cluster_end(String text, usz start) => fx_font_cluster_end(text.ptr, text.len, start);
fn usz cluster_start(String text, usz end) => fx_font_cluster_start(text.ptr, text.len, end);
fn bool wants_emoji(String cluster) => fx_font_wants_emoji(cluster.ptr, cluster.len) != 0;
fn bool is_invisible(uint codepoint) => fx_font_is_invisible(codepoint) != 0;

fn Run run(Font[] faces, String text)
{
	Run r;
	fx_font_run_init(&r, faces.ptr, faces.len, text.ptr, text.len);
	return r;
}

fn bool Run.next(&self, Placed* out) => fx_font_run_next(self, out) != 0;

fn float? fallback_measure(Font[] faces, float pixels_per_em, String text)
{
	float width;
	check(fx_font_fallback_measure(faces.ptr, faces.len, pixels_per_em, text.ptr, text.len, &width))!;
	return width;
}
