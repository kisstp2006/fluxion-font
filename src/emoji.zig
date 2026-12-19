// SPDX-License-Identifier: MIT OR Apache-2.0

//! Where one emoji ends: the characters that are drawn as one picture.
//!
//! An emoji is often several characters. A heart in colour is the heart and
//! a presentation selector after it; a thumbs-up with a skin tone is two; a
//! family is people joined by zero-width joiners; a flag is a pair of
//! regional letters; a keycap is a digit, a selector and an enclosing
//! square; England's flag is a black flag followed by tag letters. A caret
//! stepping through one of them a character at a time lands inside it, and a
//! renderer drawing each on its own draws the pieces - so both need to know
//! where the cluster ends.
//!
//! The rule here is Unicode's emoji sequence grammar, simplified to what a
//! font draws: a character, then any presentation selectors, skin tones,
//! enclosing keycaps and tag characters after it; and while a joiner follows,
//! the joiner and the next such run. Regional indicators go in pairs. It is
//! not the whole of grapheme clustering - combining accents are their own
//! business - and it does not need to be: it is the part emoji are.

const std = @import("std");
const testing = std.testing;
const api = @import("c.zig").api;

pub const zero_width_joiner: u21 = 0x200D;
pub const text_presentation: u21 = 0xFE0E;
pub const emoji_presentation: u21 = 0xFE0F;
pub const enclosing_keycap: u21 = 0x20E3;

/// A skin tone: what follows a person to colour them.
pub fn isModifier(cp: u21) bool {
    return cp >= 0x1F3FB and cp <= 0x1F3FF;
}

/// A regional indicator letter. Two of them are a country's flag.
pub fn isRegional(cp: u21) bool {
    return cp >= 0x1F1E6 and cp <= 0x1F1FF;
}

/// A tag character: the letters after a black flag that name a subdivision.
pub fn isTag(cp: u21) bool {
    return cp >= 0xE0020 and cp <= 0xE007F;
}

/// Whether a character draws nothing and takes no room - a joiner, a
/// selector, a direction mark - and should be dropped rather than drawn as a
/// box when a font has no glyph for it.
pub fn isInvisible(cp: u21) bool {
    return api.fx_font_is_invisible(cp) != 0;
}

/// The character that is exactly `bytes`: what `std.unicode.utf8Decode` did,
/// by the length, which is how the standard library asks it to be said now.
pub fn decodeOne(bytes: []const u8) !u21 {
    return switch (bytes.len) {
        1 => bytes[0],
        2 => std.unicode.utf8Decode2(bytes[0..2].*),
        3 => std.unicode.utf8Decode3(bytes[0..3].*),
        4 => std.unicode.utf8Decode4(bytes[0..4].*),
        else => error.Utf8InvalidStartByte,
    };
}

/// One character, and how many bytes it took. Invalid UTF-8 is one byte that
/// stands for itself, so nothing that walks text this way gets stuck on it.
pub fn decode(text: []const u8, at: usize) struct { cp: u21, len: usize } {
    var len: usize = undefined;
    const cp = api.fx_font_decode(text.ptr, text.len, at, &len);
    return .{ .cp = @intCast(cp), .len = len };
}

/// Where the cluster starting at `start` ends, in bytes.
pub fn clusterEnd(text: []const u8, start: usize) usize {
    return api.fx_font_cluster_end(text.ptr, text.len, start);
}

/// Where the cluster that ends at `end` starts. What a caret moving left, or
/// a backspace, wants.
pub fn clusterStart(text: []const u8, end: usize) usize {
    return api.fx_font_cluster_start(text.ptr, text.len, end);
}

/// Whether a cluster asks to be drawn as an emoji: what follows its first
/// character makes an emoji sequence of it, or it is a flag, or it is one of
/// the characters that are emoji unless asked otherwise. A digit on its own
/// is a digit; a digit, a selector and a keycap are a key; a grinning face is
/// a face, and a heart is a heart until a selector says to colour it.
pub fn wantsEmoji(cluster: []const u8) bool {
    return api.fx_font_wants_emoji(cluster.ptr, cluster.len) != 0;
}

/// The characters drawn as emoji with no selector after them - Unicode's
/// `Emoji_Presentation` - near enough: in the planes above the first, the
/// emoji blocks as a whole, and below them the short list of symbols that
/// became emoji.
pub fn isEmojiByDefault(cp: u21) bool {
    return api.fx_font_is_emoji_by_default(cp) != 0;
}

// -------------------------------------------------------------------------
// Tests
// -------------------------------------------------------------------------

fn clusters(text: []const u8, out: [][]const u8) [][]const u8 {
    var n: usize = 0;
    var at: usize = 0;
    while (at < text.len) : (n += 1) {
        const end = clusterEnd(text, at);
        out[n] = text[at..end];
        at = end;
    }
    return out[0..n];
}

test "an emoji sequence is one cluster, and plain text is one a character" {
    var out: [16][]const u8 = undefined;
    const text = "a❤️👍🏽👨‍👩‍👧🇭🇺🇩🇪#️⃣b";
    const found = clusters(text, &out);
    try testing.expectEqual(@as(usize, 8), found.len);
    try testing.expectEqualStrings("a", found[0]);
    try testing.expectEqualStrings("❤️", found[1]);
    try testing.expectEqualStrings("👍🏽", found[2]);
    try testing.expectEqualStrings("👨‍👩‍👧", found[3]);
    try testing.expectEqualStrings("🇭🇺", found[4]);
    try testing.expectEqualStrings("🇩🇪", found[5]);
    try testing.expectEqualStrings("#️⃣", found[6]);
    try testing.expectEqualStrings("b", found[7]);
}

test "a cluster ends where it ends whichever side it is found from" {
    const text = "x👨‍👩‍👧🇭🇺🇩🇪y🏴󠁧󠁢󠁳󠁣󠁴󠁿";
    var at: usize = 0;
    while (at < text.len) {
        const end = clusterEnd(text, at);
        try testing.expectEqual(at, clusterStart(text, end));
        at = end;
    }
    try testing.expectEqual(@as(usize, 0), clusterStart(text, 0));
}

test "stray continuation bytes are a character each, both ways" {
    const broken = @as([1000]u8, @splat(0x80));
    try testing.expectEqual(@as(usize, 1), clusterEnd(&broken, 0));
    try testing.expectEqual(@as(usize, 999), clusterStart(&broken, 1000));
    try testing.expectEqual(@as(usize, 0), clusterStart(&broken, 1));
}

test "a joiner at the end stays with what it follows" {
    try testing.expectEqual(@as(usize, 7), clusterEnd("👨\u{200D}", 0));
    try testing.expectEqual(@as(usize, 1), clusterEnd(&.{ 0xFF, 'a' }, 0));
}

test "a digit is a digit until it is a keycap" {
    try testing.expect(!wantsEmoji("1"));
    try testing.expect(wantsEmoji("😀"));
    try testing.expect(!wantsEmoji("❤"));
    try testing.expect(wantsEmoji("❤️"));
    try testing.expect(wantsEmoji("1️⃣"));
    try testing.expect(!wantsEmoji("❤\u{FE0E}"));
    try testing.expect(wantsEmoji("🇭🇺"));
    try testing.expect(isInvisible(0x200D) and isInvisible(0xFE0F) and !isInvisible('a'));
}
