// SPDX-License-Identifier: MIT OR Apache-2.0

//! A font, opened: the tables parsed, and everything a renderer asks of it.
//!
//! The front door, over the C core every language shares
//! (`Code/RendererCore/Fonts`): the parsing, outlines, rasteriser, colour
//! glyphs and kerning are all there, so a glyph drawn here is byte for byte
//! the glyph C, C3 or C# draws. A TrueType font and a PostScript one open the
//! same way and answer the same questions.
//!
//! ```zig
//! var font: Font = try .init(bytes);
//!
//! const text = font.at(16);            // sixteen pixels per em
//! const width = try text.measure("Hello");
//! const line = text.lineHeight();
//!
//! var glyph = try font.render(gpa, font.glyphFor('H'), text.scale);
//! defer glyph.deinit(gpa);
//! ```
//!
//! **The bytes are borrowed.** A `Font` holds views into the file it was
//! given and copies none of it, so the file has to outlive the font. That is
//! what makes opening one nearly free - a few dozen bounds-checked reads -
//! and it is why a `@embedFile` is the usual way to carry one.
//!
//! **No hinting, and no shaping.** What is here is a good antialiased
//! rasteriser, and one glyph per codepoint plus pair kerning - from `GPOS`
//! where the font keeps it, from `kern` where it does not. The one exception
//! is an emoji sequence: `substitute` runs a font's `GSUB` over a cluster,
//! which is what an emoji font needs to put a family or a flag together. See
//! `fallback`.
//!
//! **Colour glyphs.** An emoji font draws in colour, from layered outlines
//! or paints (`COLR` and `CPAL`) or from pictures (`CBDT`). `renderColor`
//! draws one into RGBA; `render` still gives the coverage of its outline,
//! which is its silhouette.
//!
//! **A font remembers.** The glyphs of ASCII and the pairs it has kerned are
//! cached inside it, as it is asked - so a `Font` is best kept in one place
//! and pointed at, and is safe to share between threads.

const std = @import("std");
const testing = std.testing;
const Allocator = std.mem.Allocator;

const c = @import("c.zig");
const api = c.api;
const gsub = @import("gsub.zig");
const outline = @import("outline.zig");
const raster = @import("raster.zig");

const Outline = outline.Outline;

pub const Font = extern struct {
    /// Where the font is in its file: the bytes, and where its directory is
    /// - not at zero for one taken out of a collection.
    file: File,
    /// The tables, as the core read them, and its caches.
    parsed: api.fx_font_parsed,

    pub const File = api.fx_font_file;
    pub const Error = c.Error;

    /// The glyph a font draws for a character it has nothing for: the box.
    pub const notdef: u16 = 0;

    /// Open a font. A collection is `error.IsACollection`: which of its
    /// fonts is meant is `initMember`'s to be told.
    pub fn init(bytes: []const u8) Error!Font {
        var self: Font = undefined;
        try c.ok(api.fx_font_init(self.raw(), bytes.ptr, bytes.len));
        return self;
    }

    /// Open the `index`th font of a TrueType collection - a `.ttc` - or, at
    /// nought, a file that is one font and not a collection at all.
    pub fn initMember(bytes: []const u8, index: u32) Error!Font {
        var self: Font = undefined;
        try c.ok(api.fx_font_init_member(self.raw(), bytes.ptr, bytes.len, index));
        return self;
    }

    /// How many fonts a file holds: one, unless it is a collection.
    pub fn collectionCount(bytes: []const u8) Error!u32 {
        var count: u32 = undefined;
        try c.ok(api.fx_font_collection_count(bytes.ptr, bytes.len, &count));
        return count;
    }

    inline fn raw(self: anytype) switch (@TypeOf(self)) {
        *Font => *api.fx_font,
        else => *const api.fx_font,
    } {
        return @ptrCast(self);
    }

    /// Whether the shapes are PostScript charstrings rather than TrueType
    /// contours.
    pub fn isPostScript(self: *const Font) bool {
        return self.parsed.outlines == api.FX_FONT_OUTLINES_POSTSCRIPT;
    }

    /// How many glyphs the font has.
    pub fn glyphCount(self: *const Font) u16 {
        return self.parsed.glyph_count;
    }

    /// The glyph that draws a character, or `notdef`. No error: a character
    /// the font cannot draw is the normal case, and the box is what should
    /// be drawn while another font is looked for.
    pub fn glyphFor(self: *const Font, codepoint: u21) u16 {
        return api.fx_font_glyph_for(self.raw(), codepoint);
    }

    /// Whether the font can draw this character at all.
    pub fn has(self: *const Font, codepoint: u21) bool {
        return self.glyphFor(codepoint) != notdef;
    }

    /// How many pixels one font unit is, when the em square is
    /// `pixels_per_em` pixels across.
    pub fn scaleFor(self: *const Font, pixels_per_em: f32) f32 {
        return pixels_per_em / @as(f32, @floatFromInt(self.parsed.units_per_em));
    }

    /// How far the pen moves after drawing this glyph, in font units.
    pub fn advance(self: *const Font, glyph: u16) Error!u16 {
        var value: u16 = undefined;
        try c.ok(api.fx_font_advance(self.raw(), glyph, &value));
        return value;
    }

    /// How much closer these two glyphs sit than their advances alone would
    /// put them, in font units: negative for `AV`, zero for almost every
    /// pair. From `GPOS` when the font kerns there, else from `kern` - never
    /// both. The error is the `kern` table's: a `GPOS` pair whose subtable
    /// cannot be read is a pair that is not kerned.
    pub fn kern(self: *const Font, left: u16, right: u16) Error!i16 {
        var value: i16 = undefined;
        try c.ok(api.fx_font_kern(self.raw(), left, right, &value));
        return value;
    }

    /// The shape of a glyph, in font units, into `out` (what was there
    /// goes). Empty in a font of pictures.
    pub fn outlineOf(self: *const Font, gpa: Allocator, glyph: u16, out: *Outline) Error!void {
        const a = c.allocator(&gpa);
        try c.ok(api.fx_font_outline_of(self.raw(), &a, glyph, out.raw()));
    }

    /// Run the font's substitutions for `features` - `ccmp` is the one an
    /// emoji font puts its sequences in - over a cluster of glyphs. A font
    /// with no `GSUB` leaves them as they are.
    pub fn substitute(self: *const Font, glyphs: *gsub.Glyphs, features: []const u32) Error!void {
        try c.ok(api.fx_font_substitute(self.raw(), @ptrCast(glyphs), features.ptr, features.len));
    }

    /// Whether a glyph has a colour form for `renderColor` to draw.
    pub fn hasColor(self: *const Font, glyph: u16) bool {
        return api.fx_font_has_color(self.raw(), glyph) != 0;
    }

    /// A picture decoded for `renderColor`: straight RGBA, top row first, in
    /// memory from the allocator it was given.
    pub const Decoded = struct {
        pixels: []u8,
        width: u32,
        height: u32,
    };

    /// What `renderColor` is told: the colour of the text, for the layers
    /// drawn in it, and how to decode a `CBDT` picture - a PNG, which this
    /// library does not read itself. No decoder, no pictures.
    pub const ColorOptions = struct {
        foreground: [4]u8 = .{ 0, 0, 0, 255 },
        decode_png: ?*const fn (gpa: Allocator, png: []const u8) anyerror!Decoded = null,
    };

    /// A colour glyph drawn: straight RGBA, where it sits relative to the
    /// pen, and the glyph's advance.
    pub const Colored = struct {
        pixels: []u8,
        width: u32,
        height: u32,
        left: i32,
        top: i32,
        advance: f32,

        pub fn deinit(self: *Colored, gpa: Allocator) void {
            gpa.free(self.pixels);
            self.* = undefined;
        }
    };

    /// Draw a glyph in colour at `pixels_per_em`: its layers or paints if the
    /// font has `COLR`, else its picture if it has `CBDT` and a decoder was
    /// given. Null when the glyph has no colour form.
    pub fn renderColor(self: *const Font, gpa: Allocator, glyph: u16, pixels_per_em: f32, options: ColorOptions) (Error || error{ TooLarge, BadPicture })!?Colored {
        const Decoding = struct {
            gpa: Allocator,
            decode: *const fn (gpa: Allocator, png: []const u8) anyerror!Decoded,

            fn call(context: ?*anyopaque, _: [*c]const api.fx_font_allocator, png: [*c]const u8, len: usize, out: [*c]api.fx_font_decoded) callconv(.c) c_int {
                const d: *const @This() = @ptrCast(@alignCast(context));
                const got = d.decode(d.gpa, png[0..len]) catch return 1;
                out.* = .{ .pixels = got.pixels.ptr, .len = got.pixels.len, .width = got.width, .height = got.height };
                return 0;
            }
        };
        const a = c.allocator(&gpa);
        var decoding: Decoding = undefined;
        if (options.decode_png) |decode| decoding = .{ .gpa = gpa, .decode = decode };
        var out: api.fx_font_colored = undefined;
        var found: c_int = 0;
        try c.check(api.fx_font_render_color(self.raw(), &a, glyph, pixels_per_em, &options.foreground, if (options.decode_png != null) Decoding.call else null, &decoding, &out, &found));
        if (found == 0) return null;
        return .{
            .pixels = out.pixels[0 .. @as(usize, out.width) * out.height * 4],
            .width = out.width,
            .height = out.height,
            .left = out.left,
            .top = out.top,
            .advance = out.advance,
        };
    }

    /// A glyph rasterised, with where it sits relative to the pen.
    pub const Rendered = struct {
        bitmap: raster.Bitmap,
        /// From the pen to the bitmap's left edge, in pixels.
        left: i32,
        /// From the baseline up to the bitmap's top row, in pixels.
        top: i32,
        /// How far the pen moves, in pixels.
        advance: f32,

        pub fn deinit(self: *Rendered, gpa: Allocator) void {
            self.bitmap.deinit(gpa);
            self.* = undefined;
        }
    };

    /// Draw a glyph's coverage at `scale` (see `scaleFor`). A glyph with no
    /// outline - a space - has an empty bitmap and still an advance.
    pub fn render(self: *const Font, gpa: Allocator, glyph: u16, scale: f32) Error!Rendered {
        const a = c.allocator(&gpa);
        var out: api.fx_font_rendered = undefined;
        try c.ok(api.fx_font_render(self.raw(), &a, glyph, scale, &out));
        return .{ .bitmap = .adopt(out.pixels, out.width, out.height), .left = out.left, .top = out.top, .advance = out.advance };
    }

    /// A font at a size: measuring, line height, and the scale to render at.
    pub const Scaled = struct {
        font: *const Font,
        scale: f32,

        /// How far above the baseline the font reaches, in pixels.
        pub fn ascent(self: Scaled) f32 {
            return api.fx_font_ascent(self.font.raw(), self.scale);
        }

        /// How far below it, negative.
        pub fn descent(self: Scaled) f32 {
            return api.fx_font_descent(self.font.raw(), self.scale);
        }

        /// From one baseline to the next: ascent, descent and the gap the
        /// font asks for - `OS/2`'s typographic metrics when the font says to
        /// use them, `hhea`'s otherwise.
        pub fn lineHeight(self: Scaled) f32 {
            return api.fx_font_line_height(self.font.raw(), self.scale);
        }

        pub fn advance(self: Scaled, glyph: u16) Error!f32 {
            return @as(f32, @floatFromInt(try self.font.advance(glyph))) * self.scale;
        }

        pub fn advanceOf(self: Scaled, codepoint: u21) Error!f32 {
            return self.advance(self.font.glyphFor(codepoint));
        }

        /// How wide a run of UTF-8 is, kerned. Invalid UTF-8 is skipped,
        /// not refused.
        pub fn measure(self: Scaled, text: []const u8) Error!f32 {
            var width: f32 = undefined;
            try c.ok(api.fx_font_measure(self.font.raw(), self.scale, text.ptr, text.len, &width));
            return width;
        }
    };

    pub fn at(self: *const Font, pixels_per_em: f32) Scaled {
        return .{ .font = self, .scale = self.scaleFor(pixels_per_em) };
    }

    comptime {
        std.debug.assert(@sizeOf(Font) == @sizeOf(api.fx_font));
        std.debug.assert(@offsetOf(Font, "parsed") == @offsetOf(api.fx_font, "parsed"));
    }
};

// -------------------------------------------------------------------------
// Tests
// -------------------------------------------------------------------------
//
// The parsing is checked exactly by the corpus the core was ported against;
// what is checked here is the whole: that a real font opens and its numbers
// hang together, and fixtures built byte by byte for kerning.

const init = Font.init;
const initMember = Font.initMember;

/// A font file with a directory and nothing else in it, built byte by byte.
const TestTable = struct {
    tag: *const [4]u8,
    body: []const u8,
};

fn buildTestFont(gpa: Allocator, tables: []const TestTable) ![]u8 {
    var out: std.ArrayList(u8) = .empty;
    errdefer out.deinit(gpa);
    var header: [12]u8 = @splat(0);
    std.mem.writeInt(u32, header[0..4], 0x00010000, .big);
    std.mem.writeInt(u16, header[4..6], @intCast(tables.len), .big);
    try out.appendSlice(gpa, &header);
    var body_at: u32 = @intCast(12 + 16 * tables.len);
    for (tables) |t| {
        var entry: [16]u8 = @splat(0);
        @memcpy(entry[0..4], t.tag);
        std.mem.writeInt(u32, entry[8..12], body_at, .big);
        std.mem.writeInt(u32, entry[12..16], @intCast(t.body.len), .big);
        try out.appendSlice(gpa, &entry);
        body_at += @intCast(t.body.len);
    }
    for (tables) |t| try out.appendSlice(gpa, t.body);
    return out.toOwnedSlice(gpa);
}

fn systemFont(gpa: Allocator) !?[]u8 {
    const candidates = [_][]const u8{
        "C:/Windows/Fonts/consola.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    for (candidates) |path| {
        return std.Io.Dir.cwd().readFileAlloc(testing.io, path, gpa, .limited(32 << 20)) catch continue;
    }
    return null;
}

/// A TrueType collection from the system, or null: Yu Gothic beside Yu Gothic
/// UI on Windows, Cambria beside Cambria Math, and the Noto CJK fonts on a
/// Linux box that has them.
fn systemCollection(gpa: Allocator) !?[]u8 {
    const candidates = [_][]const u8{
        "C:/Windows/Fonts/YuGothM.ttc",
        "C:/Windows/Fonts/cambria.ttc",
        "C:/Windows/Fonts/msgothic.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/System/Library/Fonts/Helvetica.ttc",
    };
    for (candidates) |path| {
        return std.Io.Dir.cwd().readFileAlloc(testing.io, path, gpa, .limited(64 << 20)) catch continue;
    }
    return null;
}

test "a font out of a collection opens by its place in the file" {
    const bytes = try systemCollection(testing.allocator) orelse return error.SkipZigTest;
    defer testing.allocator.free(bytes);

    try testing.expectError(error.IsACollection, init(bytes));
    const count = try Font.collectionCount(bytes);
    try testing.expect(count >= 2);

    // Two fonts sharing one file: each is a whole font, at a directory of
    // its own, and each draws the letters.
    const first = try initMember(bytes, 0);
    const second = try initMember(bytes, 1);
    try testing.expect(first.file.directory_at != second.file.directory_at);
    try testing.expect(first.has('A') and second.has('A'));
    try testing.expect(try first.at(16).measure("Hello") > 0);

    try testing.expectError(error.OutOfBounds, initMember(bytes, count));
}

test "a font that is not a collection is its own only member" {
    const bytes = try systemFont(testing.allocator) orelse return error.SkipZigTest;
    defer testing.allocator.free(bytes);

    const whole = try init(bytes);
    const member = try initMember(bytes, 0);
    try testing.expectEqual(whole.glyphCount(), member.glyphCount());
    try testing.expectEqual(whole.glyphFor('A'), member.glyphFor('A'));
    try testing.expectError(error.OutOfBounds, initMember(bytes, 1));
}

test "measuring a string is more than adding up the letters" {
    const bytes = try systemFont(testing.allocator) orelse return error.SkipZigTest;
    defer testing.allocator.free(bytes);

    const font: Font = try .init(bytes);
    const text = font.at(16);

    try testing.expectEqual(@as(f32, 0), try text.measure(""));

    const one = try text.measure("i");
    try testing.expect(try text.measure("iiiii") > one * 4);

    // A longer string measures wider, and a space is not free.
    try testing.expect(try text.measure("Hello world") > try text.measure("Hello"));
    try testing.expect(try text.measure("a a") > try text.measure("aa"));
}

test "a scaled font is the font times a number, and the number is per em" {
    const bytes = try systemFont(testing.allocator) orelse return error.SkipZigTest;
    defer testing.allocator.free(bytes);

    const font: Font = try .init(bytes);
    const small = font.at(16);
    const large = font.at(32);

    // Twice the size is twice everything.
    try testing.expectApproxEqRel(small.lineHeight() * 2, large.lineHeight(), 0.001);
    try testing.expectApproxEqRel(try small.measure("Hello"), try large.measure("Hello") / 2, 0.001);

    // Up is positive, down is negative, and a line is taller than the em
    // square it is named after - which is the thing that surprises people.
    try testing.expect(small.ascent() > 0);
    try testing.expect(small.descent() < 0);
    try testing.expect(small.lineHeight() > small.ascent());
}

test "invalid UTF-8 is measured, not refused" {
    const bytes = try systemFont(testing.allocator) orelse return error.SkipZigTest;
    defer testing.allocator.free(bytes);

    const font: Font = try .init(bytes);
    // Text off a network is not this function's to police.
    try testing.expect(try font.at(16).measure(&.{ 'a', 0xFF, 0xFE, 'b' }) > 0);
}

test "a rendered glyph knows where it sits relative to the pen" {
    const bytes = try systemFont(testing.allocator) orelse return error.SkipZigTest;
    defer testing.allocator.free(bytes);

    const font: Font = try .init(bytes);

    var glyph = try font.render(testing.allocator, font.glyphFor('H'), font.scaleFor(64));
    defer glyph.deinit(testing.allocator);

    try testing.expect(!glyph.bitmap.isEmpty());
    // A capital sits on the baseline and reaches up, so its top is above it
    // and its bitmap is no taller than that reach.
    try testing.expect(glyph.top > 0);
    try testing.expect(glyph.advance > 0);

    // A space moves the pen and draws nothing.
    var space = try font.render(testing.allocator, font.glyphFor(' '), font.scaleFor(64));
    defer space.deinit(testing.allocator);
    try testing.expect(space.bitmap.isEmpty());
    try testing.expect(space.advance > 0);
}

test "kerning is a small number of font units, or nothing at all" {
    const bytes = try systemFont(testing.allocator) orelse return error.SkipZigTest;
    defer testing.allocator.free(bytes);

    const font: Font = try .init(bytes);
    const value = try font.kern(font.glyphFor('A'), font.glyphFor('V'));

    // Whatever the font has, a pair moves by a fraction of an em - one that
    // moved by a whole em would be unreadable.
    const limit: i32 = font.parsed.units_per_em;
    try testing.expect(@as(i32, value) > -limit and @as(i32, value) < limit);

    // And a font with no kerning at all answers zero rather than failing.
    if (font.parsed.has_kern == 0 and font.parsed.kern_count == 0) try testing.expectEqual(0, value);
}

/// Inter from the system, by weight, or null. It keeps all of its kerning in
/// `GPOS` and has no `kern` table, which is what makes it the font to check
/// that `GPOS` is read.
fn systemInter(gpa: Allocator, comptime weight: []const u8) !?[]u8 {
    const candidates = [_][]const u8{
        "/usr/share/fonts/rsms-inter-fonts/Inter-" ++ weight ++ ".ttf",
        "/usr/share/fonts/inter/Inter-" ++ weight ++ ".ttf",
        "/usr/share/fonts/truetype/inter/Inter-" ++ weight ++ ".ttf",
        "/usr/share/fonts/opentype/inter/Inter-" ++ weight ++ ".otf",
        "C:/Windows/Fonts/Inter-" ++ weight ++ ".ttf",
    };
    for (candidates) |path| {
        return std.Io.Dir.cwd().readFileAlloc(testing.io, path, gpa, .limited(32 << 20)) catch continue;
    }
    return null;
}

test "Inter's kerning, which is only in GPOS, is read" {
    var found = false;
    inline for (.{ "Regular", "SemiBold" }) |weight| {
        if (try systemInter(testing.allocator, weight)) |bytes| {
            defer testing.allocator.free(bytes);
            found = true;

            const font: Font = try .init(bytes);
            try testing.expect(font.parsed.kern_count != 0);

            // The pairs everybody notices when they are not kerned.
            for ([_]*const [2]u8{ "To", "AV", "Yo", "Ty", "VA" }) |pair| {
                try testing.expect(try font.kern(font.glyphFor(pair[0]), font.glyphFor(pair[1])) < 0);
            }
            // And two straight stems are spaced by their sidebearings alone.
            try testing.expectEqual(0, try font.kern(font.glyphFor('H'), font.glyphFor('H')));

            // A measurement takes the kerning in: "AVATAR" is narrower than
            // its letters' advances added up.
            const text = font.at(16);
            var letters: f32 = 0;
            for ("AVATAR") |ch| letters += try text.advanceOf(ch);
            try testing.expect(try text.measure("AVATAR") < letters - 1);
        }
    }
    if (!found) return error.SkipZigTest;
}

/// A font with only what opening one needs, plus `extra`: twenty-seven
/// glyphs of five hundred units on a thousand-unit em, `A` to `Z` drawn by
/// glyphs 1 to 26, and no outlines. Built byte by byte so a test can give it
/// exactly the kerning it is about.
fn testFont(gpa: Allocator, extra: []const TestTable) ![]u8 {
    const glyphs = 27;

    var head: [54]u8 = @splat(0);
    std.mem.writeInt(u32, head[12..16], 0x5F0F3CF5, .big);
    std.mem.writeInt(u16, head[18..20], 1000, .big);

    var hhea: [36]u8 = @splat(0);
    std.mem.writeInt(i16, hhea[4..6], 800, .big);
    std.mem.writeInt(i16, hhea[6..8], -200, .big);
    std.mem.writeInt(u16, hhea[34..36], glyphs, .big);

    var maxp: [6]u8 = @splat(0);
    std.mem.writeInt(u16, maxp[4..6], glyphs, .big);

    var hmtx: [glyphs * 4]u8 = @splat(0);
    for (0..glyphs) |g| std.mem.writeInt(u16, hmtx[g * 4 ..][0..2], 500, .big);

    // One Windows Unicode subtable, in format 6: 26 characters from `A`.
    var characters: [12 + 10 + 26 * 2]u8 = @splat(0);
    std.mem.writeInt(u16, characters[2..4], 1, .big);
    std.mem.writeInt(u16, characters[4..6], 3, .big);
    std.mem.writeInt(u16, characters[6..8], 1, .big);
    std.mem.writeInt(u32, characters[8..12], 12, .big);
    std.mem.writeInt(u16, characters[12..14], 6, .big);
    std.mem.writeInt(u16, characters[14..16], 10 + 26 * 2, .big);
    std.mem.writeInt(u16, characters[18..20], 'A', .big);
    std.mem.writeInt(u16, characters[20..22], 26, .big);
    for (0..26) |k| std.mem.writeInt(u16, characters[22 + k * 2 ..][0..2], @intCast(k + 1), .big);

    // Every glyph empty: a `loca` of zeros, over a `glyf` of nothing.
    const loca: [(glyphs + 1) * 2]u8 = @splat(0);

    var list: [16]TestTable = undefined;
    const required = [_]TestTable{
        .{ .tag = "head", .body = &head },
        .{ .tag = "hhea", .body = &hhea },
        .{ .tag = "maxp", .body = &maxp },
        .{ .tag = "hmtx", .body = &hmtx },
        .{ .tag = "cmap", .body = &characters },
        .{ .tag = "loca", .body = &loca },
        .{ .tag = "glyf", .body = &.{} },
    };
    @memcpy(list[0..required.len], &required);
    @memcpy(list[required.len..][0..extra.len], extra);
    return buildTestFont(gpa, list[0 .. required.len + extra.len]);
}

/// A `kern` table in format 0 with one pair in it.
fn testKern(left: u16, right: u16, value: i16) [24]u8 {
    var bytes: [24]u8 = @splat(0);
    std.mem.writeInt(u16, bytes[2..4], 1, .big); // one subtable
    std.mem.writeInt(u16, bytes[6..8], 20, .big); // its length
    std.mem.writeInt(u16, bytes[8..10], 0x0001, .big); // format 0, horizontal
    std.mem.writeInt(u16, bytes[10..12], 1, .big); // one pair, after the search hints
    std.mem.writeInt(u16, bytes[18..20], left, .big);
    std.mem.writeInt(u16, bytes[20..22], right, .big);
    std.mem.writeInt(i16, bytes[22..24], value, .big);
    return bytes;
}

/// A `GPOS` that kerns `A` then `V` - glyphs 1 and 22 of `testFont` - by
/// -80, and nothing else: one script, one `kern` feature, one lookup, one
/// list of pairs. Each number is sixteen bits; the comments count in bytes.
const test_gpos = gposBytes(&.{
    1, 0, 10, 30, 44, // version 1.0, then the script, feature and lookup lists
    1, 0x4446, 0x4C54, 8, // 10: one script, "DFLT", at +8
    4, 0, // 18: its default language system at +4
    0, 0xFFFF, 1, 0, // 22: no required feature, and feature 0
    1, 0x6B65, 0x726E, 8, // 30: one feature, "kern", at +8
    0, 1, 0, // 38: lookup 0
    1, 4, // 44: one lookup, at +4
    2, 0, 1, 8, // 48: a pair adjustment, one subtable at +8
    1, 12, 0x0004, 0, 1, 18, // 56: a list of pairs, its coverage, an advance, one set
    1, 1, 1, // 68: glyph 1 is covered
    1, 22, -80, // 74: glyph 1 then glyph 22 moves by -80
});

fn gposBytes(comptime words: []const i32) [words.len * 2]u8 {
    var out: [words.len * 2]u8 = undefined;
    for (words, 0..) |word, k| {
        std.mem.writeInt(u16, out[k * 2 ..][0..2], @truncate(@as(u32, @bitCast(word))), .big);
    }
    return out;
}

test "a font with no GPOS kerns from its kern table" {
    const kerning = testKern(1, 22, -50);
    const bytes = try testFont(testing.allocator, &.{.{ .tag = "kern", .body = &kerning }});
    defer testing.allocator.free(bytes);

    const font: Font = try .init(bytes);
    try testing.expect(font.parsed.kern_count == 0);
    try testing.expectEqual(-50, try font.kern(font.glyphFor('A'), font.glyphFor('V')));
    try testing.expectEqual(0, try font.kern(font.glyphFor('V'), font.glyphFor('A')));

    // At a thousand pixels to a thousand-unit em, a unit is a pixel: two
    // advances of 500, less 50.
    try testing.expectApproxEqAbs(@as(f32, 950), try font.at(1000).measure("AV"), 0.001);
}

test "a font that kerns in GPOS uses that, and not its kern table as well" {
    const kerning = testKern(1, 22, -50);
    const bytes = try testFont(testing.allocator, &.{
        .{ .tag = "GPOS", .body = &test_gpos },
        .{ .tag = "kern", .body = &kerning },
    });
    defer testing.allocator.free(bytes);

    const font: Font = try .init(bytes);
    try testing.expect(font.parsed.kern_count != 0);
    // -80 from `GPOS`: not the `kern` table's -50, and not the two added.
    try testing.expectEqual(-80, try font.kern(font.glyphFor('A'), font.glyphFor('V')));
    try testing.expectEqual(0, try font.kern(font.glyphFor('A'), font.glyphFor('W')));
    try testing.expectApproxEqAbs(@as(f32, 920), try font.at(1000).measure("AV"), 0.001);
}

test "a GPOS too broken to read falls back to the kern table, and opens" {
    // The lookup list pointed past the end of the table.
    var broken = test_gpos;
    std.mem.writeInt(u16, broken[8..10], 0xFFF0, .big);
    const kerning = testKern(1, 22, -50);

    const with_kern = try testFont(testing.allocator, &.{
        .{ .tag = "GPOS", .body = &broken },
        .{ .tag = "kern", .body = &kerning },
    });
    defer testing.allocator.free(with_kern);
    const font: Font = try .init(with_kern);
    try testing.expect(font.parsed.kern_count == 0);
    try testing.expectEqual(-50, try font.kern(font.glyphFor('A'), font.glyphFor('V')));

    // With nothing to fall back on, nothing is kerned - and nothing fails.
    const alone = try testFont(testing.allocator, &.{.{ .tag = "GPOS", .body = &broken }});
    defer testing.allocator.free(alone);
    const bare: Font = try .init(alone);
    try testing.expectEqual(0, try bare.kern(bare.glyphFor('A'), bare.glyphFor('V')));
    try testing.expectApproxEqAbs(@as(f32, 1000), try bare.at(1000).measure("AV"), 0.001);
}

/// A PostScript-flavoured OpenType font from the system, or null. Windows
/// ships a handful of `.otf` files with its Hebrew fonts; a Linux box with
/// the Adobe or Noto CJK fonts installed has them by the dozen.
fn systemPostScriptFont(gpa: Allocator) !?[]u8 {
    const candidates = [_][]const u8{
        "C:/Windows/Fonts/FrankRuhlHofshi-Regular.otf",
        "C:/Windows/Fonts/DavidCLM-Medium.otf",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/OTF/SourceSans3-Regular.otf",
    };
    for (candidates) |path| {
        return std.Io.Dir.cwd().readFileAlloc(testing.io, path, gpa, .limited(32 << 20)) catch continue;
    }
    return null;
}

test "a PostScript font opens the same way and draws the same letters" {
    const bytes = try systemPostScriptFont(testing.allocator) orelse return error.SkipZigTest;
    defer testing.allocator.free(bytes);

    const font: Font = try .init(bytes);
    try testing.expect(font.isPostScript());

    // The metrics are the same tables whichever kind of outline the font
    // has, so the scaled questions answer the same way.
    const text = font.at(16);
    try testing.expect(text.ascent() > 0);
    try testing.expect(try text.measure("Hello") > try text.measure("Hell"));

    // And a capital comes out as ink where a capital has it.
    var glyph = try font.render(testing.allocator, font.glyphFor('H'), font.scaleFor(64));
    defer glyph.deinit(testing.allocator);
    try testing.expect(!glyph.bitmap.isEmpty());
    try testing.expect(glyph.top > 0);

    // The shapes are cubics, which is what says the charstrings were run
    // rather than a `glyf` table found by accident.
    var shape: Outline = .empty;
    defer shape.deinit(testing.allocator);
    try font.outlineOf(testing.allocator, font.glyphFor('o'), &shape);
    var cubics: usize = 0;
    for (shape.items()) |command| {
        if (command.kind == .cubic) cubics += 1;
    }
    try testing.expect(cubics > 0);
}

/// An emoji font in colour from the system, or null: Segoe UI Emoji on
/// Windows - paints, with layers beside them - then Noto Color Emoji in its
/// paint-only form wherever a copy is, then the Linux one.
fn systemColorFont(gpa: Allocator) !?[]u8 {
    const candidates = [_][]const u8{
        "C:/Windows/Fonts/seguiemj.ttf",
        "C:/Program Files/Android/Android Studio/plugins/design-tools/resources/layoutlib/data/fonts/NotoColorEmoji.ttf",
        "/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf",
    };
    for (candidates) |path| {
        return std.Io.Dir.cwd().readFileAlloc(testing.io, path, gpa, .limited(64 << 20)) catch continue;
    }
    return null;
}

/// Whether a picture has colour in it - a pixel that is drawn and is not
/// grey - rather than one shade.
fn isColourful(pixels: []const u8) bool {
    var i: usize = 0;
    while (i + 4 <= pixels.len) : (i += 4) {
        const p = pixels[i..][0..4];
        if (p[3] > 200 and (@max(p[0], p[1], p[2]) - @min(p[0], p[1], p[2])) > 60) return true;
    }
    return false;
}

test "an emoji is drawn in colour, and a letter has no colour form" {
    const bytes = try systemColorFont(testing.allocator) orelse return error.SkipZigTest;
    defer testing.allocator.free(bytes);
    const font: Font = try .init(bytes);

    const smile = font.glyphFor(0x1F600);
    try testing.expect(smile != Font.notdef);
    try testing.expect(font.hasColor(smile));

    var picture = (try font.renderColor(testing.allocator, smile, 48, .{})).?;
    defer picture.deinit(testing.allocator);
    // About an em, and coloured.
    try testing.expect(picture.width > 30 and picture.width < 80);
    try testing.expect(picture.height > 30 and picture.height < 80);
    try testing.expect(picture.top > 20);
    try testing.expect(picture.advance > 30);
    try testing.expect(isColourful(picture.pixels));

    // Twice the size is about twice as wide.
    var big = (try font.renderColor(testing.allocator, smile, 96, .{})).?;
    defer big.deinit(testing.allocator);
    try testing.expect(big.width >= picture.width * 2 - 4 and big.width <= picture.width * 2 + 4);

    // A digit is drawn in the font's outline, not in colour.
    const one = font.glyphFor('1');
    if (one != Font.notdef and !font.hasColor(one)) {
        try testing.expect(try font.renderColor(testing.allocator, one, 48, .{}) == null);
    }
}

test "a font of pictures opens, and its pictures are scaled to the size asked for" {
    // The flags Android draws, kept as pictures: Android Studio carries a
    // copy, and a Linux box with Noto has its own.
    const candidates = [_][]const u8{
        "C:/Program Files/Android/Android Studio/plugins/design-tools/resources/layoutlib/data/fonts/NotoColorEmojiFlags.ttf",
        "/usr/share/fonts/truetype/noto/NotoColorEmojiFlags.ttf",
    };
    const bytes = for (candidates) |path| {
        break std.Io.Dir.cwd().readFileAlloc(testing.io, path, testing.allocator, .limited(64 << 20)) catch continue;
    } else return error.SkipZigTest;
    defer testing.allocator.free(bytes);

    const font: Font = try .init(bytes);
    try testing.expect(font.parsed.outlines == api.FX_FONT_OUTLINES_NONE);
    const flag = for (1..font.glyphCount()) |g| {
        if (font.hasColor(@intCast(g))) break @as(u16, @intCast(g));
    } else return error.TestUnexpectedResult;

    // No decoder: no colour form here.
    try testing.expect(try font.renderColor(testing.allocator, flag, 32, .{}) == null);

    // A stand-in decoder: whatever the PNG, a red square 136 pixels across,
    // which is what the strike's pictures measure.
    const Red = struct {
        fn decode(gpa: Allocator, png: []const u8) anyerror!Font.Decoded {
            try testing.expect(std.mem.startsWith(u8, png, "\x89PNG"));
            const pixels = try gpa.alloc(u8, 136 * 128 * 4);
            var i: usize = 0;
            while (i < pixels.len) : (i += 4) pixels[i..][0..4].* = .{ 255, 0, 0, 255 };
            return .{ .pixels = pixels, .width = 136, .height = 128 };
        }
    };
    var picture = (try font.renderColor(testing.allocator, flag, 32, .{ .decode_png = Red.decode })).?;
    defer picture.deinit(testing.allocator);
    // 109 pixels per em in the strike, 32 asked for.
    try testing.expectEqual(@as(u32, 40), picture.width);
    try testing.expectEqual(@as(u32, 38), picture.height);
    try testing.expectEqualSlices(u8, &.{ 255, 0, 0, 255 }, picture.pixels[0..4]);
}

test "a font missing a table it cannot do without says so" {
    var head: [54]u8 = @splat(0);
    std.mem.writeInt(u32, head[12..16], 0x5F0F3CF5, .big);
    std.mem.writeInt(u16, head[18..20], 1000, .big);

    const bytes = try buildTestFont(testing.allocator, &.{
        .{ .tag = "head", .body = &head },
    });
    defer testing.allocator.free(bytes);

    try testing.expectError(error.MissingTable, Font.init(bytes));
}
