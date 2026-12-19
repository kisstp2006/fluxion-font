// SPDX-License-Identifier: MIT OR Apache-2.0

//! Which of several fonts draws each part of a run of text.
//!
//! A text font has no emoji, and an emoji font has no letters. Given the
//! text's own font first and the ones to fall back on after it, `Glyphs`
//! walks the text a cluster at a time - an emoji sequence is one cluster,
//! see `emoji` - and says which font draws it and with which glyphs:
//!
//!   * a cluster that wants to be an emoji goes to the first fallback that
//!     has its first character, and its own font only when none does;
//!   * anything else stays in its own font, and goes to a fallback only when
//!     its own font has no glyph for it;
//!   * a cluster drawn by a fallback, or made of more than one character, has
//!     the font's `ccmp` substitutions run over it - which is what puts a
//!     family, a flag or a skin tone back together into one glyph;
//!   * a joiner or a selector no font has a glyph for is dropped rather than
//!     drawn as a box.
//!
//! Which fonts to pass, and in what order, is the caller's: this chooses
//! between them and never goes looking for one.

const std = @import("std");
const testing = std.testing;
const c = @import("c.zig");
const Font = @import("Font.zig").Font;
const notdef = Font.notdef;

/// One glyph of the text, and which font it is in.
pub const Placed = extern struct {
    /// Which of the fonts: 0 is the text's own, the rest the fallbacks in
    /// the order they were given.
    face: u8,
    glyph: u16,
    /// The bytes of the text it draws. Every glyph of one cluster has the
    /// same range - a ligature draws the whole of it.
    start: u32,
    end: u32,
};

/// The text's glyphs, a cluster at a time. The fonts and the text are
/// borrowed.
pub const Glyphs = struct {
    run: c.api.fx_font_run,

    pub fn init(faces: []const *const Font, text: []const u8) Glyphs {
        var self: Glyphs = undefined;
        c.api.fx_font_run_init(&self.run, @ptrCast(faces.ptr), faces.len, text.ptr, text.len);
        return self;
    }

    pub fn next(self: *Glyphs) ?Placed {
        var placed: Placed = undefined;
        return if (c.api.fx_font_run_next(&self.run, @ptrCast(&placed)) != 0) placed else null;
    }
};

/// Which font draws a cluster. See the top of the file.
pub fn faceFor(faces: []const *const Font, cluster: []const u8) u8 {
    return c.api.fx_font_face_for(@ptrCast(faces.ptr), faces.len, cluster.ptr, cluster.len);
}

/// How wide a run of UTF-8 is at `pixels_per_em`, each glyph in the font
/// that draws it, kerned within a font.
pub fn measure(faces: []const *const Font, pixels_per_em: f32, text: []const u8) Font.Error!f32 {
    var width: f32 = undefined;
    try c.ok(c.api.fx_font_fallback_measure(@ptrCast(faces.ptr), faces.len, pixels_per_em, text.ptr, text.len, &width));
    return width;
}

// -------------------------------------------------------------------------
// Tests
// -------------------------------------------------------------------------
fn read(path: []const u8) ?[]u8 {
    return std.Io.Dir.cwd().readFileAlloc(testing.io, path, testing.allocator, .limited(64 << 20)) catch null;
}

test "letters stay in their font and an emoji goes to the one that has it" {
    const text_bytes = read("C:/Windows/Fonts/segoeui.ttf") orelse return error.SkipZigTest;
    defer testing.allocator.free(text_bytes);
    const emoji_bytes = read("C:/Windows/Fonts/seguiemj.ttf") orelse return error.SkipZigTest;
    defer testing.allocator.free(emoji_bytes);

    const own: Font = try .init(text_bytes);
    const colour: Font = try .init(emoji_bytes);
    const faces = [_]*const Font{ &own, &colour };

    // A family is joined by the font's own rules: Segoe UI Emoji draws its
    // people side by side, a glyph each, and drops the joiners between them;
    // and it has no flags, so a flag stays its two letters.
    const Expect = struct { text: []const u8, face: u8, most: usize };
    for ([_]Expect{
        .{ .text = "a", .face = 0, .most = 1 },
        .{ .text = "😀", .face = 1, .most = 1 },
        .{ .text = "👍🏽", .face = 1, .most = 1 },
        .{ .text = "👨‍👩‍👧", .face = 1, .most = 3 },
        .{ .text = "🇭🇺", .face = 1, .most = 2 },
        .{ .text = "❤️", .face = 1, .most = 1 },
        .{ .text = "1", .face = 0, .most = 1 },
    }) |expect| {
        var glyphs: Glyphs = .init(&faces, expect.text);
        var count: usize = 0;
        while (glyphs.next()) |placed| : (count += 1) {
            try testing.expectEqual(expect.face, placed.face);
            try testing.expect(placed.glyph != notdef);
            try testing.expectEqual(@as(u32, 0), placed.start);
            try testing.expectEqual(@as(u32, @intCast(expect.text.len)), placed.end);
        }
        try testing.expect(count >= 1 and count <= expect.most);
    }

    // A whole line measures as its parts.
    const parts = try measure(&faces, 20, "a") + try measure(&faces, 20, "😀");
    try testing.expectApproxEqAbs(parts, try measure(&faces, 20, "a😀"), 0.01);
}

test "with only its own font, a character it lacks is its box and a joiner is nothing" {
    const text_bytes = read("C:/Windows/Fonts/segoeui.ttf") orelse return error.SkipZigTest;
    defer testing.allocator.free(text_bytes);
    const own: Font = try .init(text_bytes);
    const faces = [_]*const Font{&own};

    // The two people are boxes; the joiner, if the font draws it at all,
    // takes no room.
    var glyphs: Glyphs = .init(&faces, "👨\u{200D}👩");
    var boxes: usize = 0;
    while (glyphs.next()) |placed| {
        if (placed.glyph == notdef) {
            boxes += 1;
        } else try testing.expectEqual(@as(u16, 0), try own.advance(placed.glyph));
    }
    try testing.expectEqual(@as(usize, 2), boxes);
}
