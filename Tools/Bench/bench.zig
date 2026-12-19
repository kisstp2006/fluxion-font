// SPDX-License-Identifier: MIT OR Apache-2.0

//! Opening fonts, rasterising glyphs, filling an atlas with them, and
//! measuring kerned text, timed.
//!
//!   zig build bench                              timings, printed
//!   zig build bench -- --out font.json           and written as fluxion-bench-v1
//!   zig build bench -- --only atlas              the cases whose name has "atlas" in it
//!   zig build bench -- --fonts /usr/share/fonts/truetype/dejavu
//!
//! The fonts are the system's, read as the program runs and never kept in
//! this repository: a text face, a monospaced one, a CJK one with tens of
//! thousands of glyphs, and a colour emoji one. A case whose font this
//! machine lacks is skipped and says so. Every other input - which
//! characters, which strings - is fixed here or comes from a fixed seed.
//!
//! The atlas cases pack with a shelf packer of their own, one byte a pixel:
//! this library hands out coverage and leaves the texture to its caller, so
//! what is timed is the rasterising and the copying a caller has to do.

const std = @import("std");
const builtin = @import("builtin");
const font = @import("fluxion_font");

const Allocator = std.mem.Allocator;
const Io = std.Io;
const Font = font.Font;

/// Each round runs an operation enough times to take at least this long.
const min_round_ns = 30 * std.time.ns_per_ms;
const max_rounds = 64;

pub fn main(init: std.process.Init) !void {
    const gpa = init.gpa;
    const io = init.io;
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);

    var fonts_dir: []const u8 = switch (builtin.os.tag) {
        .windows => "C:/Windows/Fonts",
        .macos => "/System/Library/Fonts/Supplemental",
        else => "/usr/share/fonts/truetype/dejavu",
    };
    var out_path: ?[]const u8 = null;
    var rounds: usize = 9;
    var only: ?[]const u8 = null;
    var i: usize = 1;
    while (i < args.len) : (i += 1) {
        const a = args[i];
        const value = if (i + 1 < args.len) args[i + 1] else "";
        if (std.mem.eql(u8, a, "--out")) {
            out_path = value;
            i += 1;
        } else if (std.mem.eql(u8, a, "--fonts")) {
            fonts_dir = value;
            i += 1;
        } else if (std.mem.eql(u8, a, "--only")) {
            only = value;
            i += 1;
        } else if (std.mem.eql(u8, a, "--rounds")) {
            rounds = std.math.clamp(try std.fmt.parseInt(usize, value, 10), 1, max_rounds);
            i += 1;
        } else if (std.mem.eql(u8, a, "--quick")) {
            rounds = 5;
        } else {
            std.debug.print("unknown argument: {s}\n", .{a});
            return error.BadArgument;
        }
    }

    var stdout_buffer: [4096]u8 = undefined;
    var stdout: Io.File.Writer = .init(.stdout(), io, &stdout_buffer);
    const out = &stdout.interface;
    defer out.flush() catch {};

    var bench: Bench = .{ .arena = arena, .io = io, .rounds = rounds, .only = only, .out = out };
    try bench.header();

    // ------------------------------------------------------------- fonts
    const text_file = try readFirst(arena, io, fonts_dir, &.{ "segoeui.ttf", "arial.ttf", "DejaVuSans.ttf", "Arial.ttf" });
    const mono_file = try readFirst(arena, io, fonts_dir, &.{ "consola.ttf", "DejaVuSansMono.ttf", "Courier New.ttf" });
    const cjk_file = try readFirst(arena, io, fonts_dir, &.{ "msyh.ttc", "simsun.ttc", "NotoSansCJK-Regular.ttc" });
    const emoji_file = try readFirst(arena, io, fonts_dir, &.{ "seguiemj.ttf", "NotoColorEmoji.ttf" });

    var text_face: ?Font = if (text_file) |f| try Font.initMember(f.bytes, 0) else null;
    var mono_face: ?Font = if (mono_file) |f| try Font.initMember(f.bytes, 0) else null;
    var cjk_face: ?Font = if (cjk_file) |f| try Font.initMember(f.bytes, 0) else null;
    var emoji_face: ?Font = if (emoji_file) |f| try Font.initMember(f.bytes, 0) else null;

    // The printable ASCII letters, a UI's whole alphabet most of the time.
    var ascii: [94]u21 = undefined;
    for (&ascii, 0..) |*c, k| c.* = @intCast(0x21 + k);

    // ------------------------------------------------------------- opening
    if (text_file) |f| {
        var op: OpenFont = .{ .bytes = f.bytes };
        if (try bench.measure("open-text-face", &op)) |t| {
            try bench.add("open-text-face", t, f.bytes.len, "\"font\": \"{s}\", \"glyphs\": {d}, \"gpos_kerning\": {}", .{ f.name, text_face.?.glyphCount(), text_face.?.parsed.kern_count != 0 });
        }
    } else try bench.skip("open-text-face", "no text font");
    if (cjk_file) |f| {
        var op: OpenFont = .{ .bytes = f.bytes };
        if (try bench.measure("open-cjk-face", &op)) |t| {
            try bench.add("open-cjk-face", t, f.bytes.len, "\"font\": \"{s}\", \"glyphs\": {d}", .{ f.name, cjk_face.?.glyphCount() });
        }
    } else try bench.skip("open-cjk-face", "no CJK font");

    // ------------------------------------------------------------- rasterising
    if (text_face) |*face| {
        const glyphs = try glyphsOf(arena, face, &ascii);
        inline for (.{ 16, 48 }) |px| {
            const name = std.fmt.comptimePrint("raster-ascii-{d}px-text", .{px});
            var op: Render = .{ .gpa = gpa, .face = face, .glyphs = glyphs, .pixels_per_em = px };
            if (try bench.measure(name, &op)) |t| try bench.addGlyphRate(name, t, glyphs.len, op.covered, text_file.?.name);
        }
    } else try bench.skip("raster-ascii-*-text", "no text font");
    if (mono_face) |*face| {
        const glyphs = try glyphsOf(arena, face, &ascii);
        var op: Render = .{ .gpa = gpa, .face = face, .glyphs = glyphs, .pixels_per_em = 16 };
        if (try bench.measure("raster-ascii-16px-mono", &op)) |t| try bench.addGlyphRate("raster-ascii-16px-mono", t, glyphs.len, op.covered, mono_file.?.name);
    } else try bench.skip("raster-ascii-16px-mono", "no monospaced font");
    if (cjk_face) |*face| {
        const glyphs = try cjkGlyphs(arena, face, 500);
        var op: Render = .{ .gpa = gpa, .face = face, .glyphs = glyphs, .pixels_per_em = 24 };
        if (try bench.measure("raster-cjk-500-24px", &op)) |t| try bench.addGlyphRate("raster-cjk-500-24px", t, glyphs.len, op.covered, cjk_file.?.name);
    } else try bench.skip("raster-cjk-500-24px", "no CJK font");
    if (emoji_face) |*face| {
        // The faces row of the emoji block: COLR layers, drawn in colour.
        var faces: [64]u21 = undefined;
        for (&faces, 0..) |*c, k| c.* = @intCast(0x1F600 + k);
        const glyphs = try glyphsOf(arena, face, &faces);
        var op: RenderColor = .{ .gpa = gpa, .face = face, .glyphs = glyphs, .pixels_per_em = 32 };
        if (try bench.measure("raster-color-emoji-64-32px", &op)) |t| try bench.addGlyphRate("raster-color-emoji-64-32px", t, glyphs.len, op.covered, emoji_file.?.name);
    } else try bench.skip("raster-color-emoji-64-32px", "no emoji font");

    // ------------------------------------------------------------- atlases
    if (text_face) |*face| {
        const glyphs = try glyphsOf(arena, face, &ascii);
        var atlas: Atlas = try .init(arena, 256, 256);
        var op: FillAtlas = .{ .gpa = gpa, .face = face, .glyphs = glyphs, .pixels_per_em = 16, .atlas = &atlas, .reuse = null };
        if (try bench.measure("atlas-fill-ascii-16px", &op)) |t| try bench.addAtlas("atlas-fill-ascii-16px", t, &atlas, op.placed, text_file.?.name);

        // Every glyph the face has, by index: what a renderer that warms its
        // atlas from a whole font does, and the worst of an atlas thrown away.
        const all = try arena.alloc(u16, face.glyphCount() - 1);
        for (all, 1..) |*g, k| g.* = @intCast(k);
        var big: Atlas = try .init(arena, 2048, 2048);
        var every: FillAtlas = .{ .gpa = gpa, .face = face, .glyphs = all, .pixels_per_em = 16, .atlas = &big, .reuse = null };
        if (try bench.measure("atlas-rebuild-all-glyphs-16px-text", &every)) |t| try bench.addAtlas("atlas-rebuild-all-glyphs-16px-text", t, &big, every.placed, text_file.?.name);
    } else try bench.skip("atlas-*-text", "no text font");
    if (cjk_face) |*face| {
        const glyphs = try cjkGlyphs(arena, face, 3000);
        var atlas: Atlas = try .init(arena, 2048, 2048);
        var op: FillAtlas = .{ .gpa = gpa, .face = face, .glyphs = glyphs, .pixels_per_em = 24, .atlas = &atlas, .reuse = null };
        if (try bench.measure("atlas-rebuild-cjk-3000-24px", &op)) |t| try bench.addAtlas("atlas-rebuild-cjk-3000-24px", t, &atlas, op.placed, cjk_file.?.name);

        // The same, reading every outline into one allocation and
        // rasterising through `raster` directly: what `Font.render`'s own
        // allocations cost a caller filling a whole atlas.
        var reuse: Reuse = .{};
        defer reuse.shape.deinit(gpa);
        var lean: FillAtlas = .{ .gpa = gpa, .face = face, .glyphs = glyphs, .pixels_per_em = 24, .atlas = &atlas, .reuse = &reuse };
        if (try bench.measure("atlas-rebuild-cjk-3000-24px-reused-outline", &lean)) |t| try bench.addAtlas("atlas-rebuild-cjk-3000-24px-reused-outline", t, &atlas, lean.placed, cjk_file.?.name);
    } else try bench.skip("atlas-rebuild-cjk-*", "no CJK font");

    // ------------------------------------------------------------- measuring
    if (text_face) |*face| {
        var prng = std.Random.DefaultPrng.init(0xF0_17_5EED);
        const labels = try makeLabels(arena, prng.random(), 64);
        var chars: u64 = 0;
        for (labels) |l| chars += l.len;

        var op: Measure = .{ .scaled = face.at(16), .strings = labels };
        if (try bench.measure("measure-kerned-labels-64", &op)) |t| {
            try bench.add("measure-kerned-labels-64", t, chars, "\"strings\": {d}, \"chars\": {d}, \"ns_per_string\": {d:.1}, \"ns_per_char\": {d:.2}, \"font\": \"{s}\"", .{
                labels.len, chars, per(t.ns_median, labels.len), per(t.ns_median, chars), text_file.?.name,
            });
        }

        const paragraph = [_][]const u8{try makeParagraph(arena, prng.random(), 4096)};
        var para: Measure = .{ .scaled = face.at(16), .strings = &paragraph };
        if (try bench.measure("measure-kerned-paragraph-4k", &para)) |t| {
            try bench.add("measure-kerned-paragraph-4k", t, paragraph[0].len, "\"chars\": {d}, \"ns_per_char\": {d:.2}, \"font\": \"{s}\"", .{
                paragraph[0].len, per(t.ns_median, paragraph[0].len), text_file.?.name,
            });
        }

        // Every pair of the 52 letters: the lookups behind a measure.
        var letters: [52]u21 = undefined;
        for (0..26) |k| {
            letters[k] = @intCast('A' + k);
            letters[26 + k] = @intCast('a' + k);
        }
        var kern: KernPairs = .{ .face = face, .glyphs = try glyphsOf(arena, face, &letters) };
        if (try bench.measure("kern-pairs-letters-2704", &kern)) |t| {
            try bench.add("kern-pairs-letters-2704", t, 0, "\"pairs\": 2704, \"kerned_pairs\": {d}, \"ns_per_pair\": {d:.2}, \"source\": \"{s}\", \"font\": \"{s}\"", .{
                kern.nonzero, per(t.ns_median, 2704), if (face.parsed.kern_count != 0) "GPOS" else "kern", text_file.?.name,
            });
        }
    } else try bench.skip("measure-*", "no text font");

    if (out_path) |path| try bench.writeJson(gpa, path, "font");
}

// -------------------------------------------------------------------------
// The operations
// -------------------------------------------------------------------------

const OpenFont = struct {
    bytes: []const u8,

    fn run(self: *OpenFont) !void {
        const face = try Font.initMember(self.bytes, 0);
        std.mem.doNotOptimizeAway(&face);
    }
};

/// Each glyph rasterised by `Font.render` and let go.
const Render = struct {
    gpa: Allocator,
    face: *const Font,
    glyphs: []const u16,
    pixels_per_em: f32,
    /// Pixels drawn, all glyphs together: the same every time.
    covered: u64 = 0,

    fn run(self: *Render) !void {
        const scale = self.face.scaleFor(self.pixels_per_em);
        var covered: u64 = 0;
        for (self.glyphs) |g| {
            var r = try self.face.render(self.gpa, g, scale);
            defer r.deinit(self.gpa);
            covered += @as(u64, r.bitmap.width) * r.bitmap.height;
            std.mem.doNotOptimizeAway(r.bitmap.pixels.ptr);
        }
        self.covered = covered;
    }
};

const RenderColor = struct {
    gpa: Allocator,
    face: *const Font,
    glyphs: []const u16,
    pixels_per_em: f32,
    covered: u64 = 0,

    fn run(self: *RenderColor) !void {
        var covered: u64 = 0;
        for (self.glyphs) |g| {
            var drawn = (try self.face.renderColor(self.gpa, g, self.pixels_per_em, .{})) orelse continue;
            defer drawn.deinit(self.gpa);
            covered += @as(u64, drawn.width) * drawn.height;
            std.mem.doNotOptimizeAway(drawn.pixels.ptr);
        }
        self.covered = covered;
    }
};

/// One outline kept between glyphs, for `FillAtlas` to read into.
const Reuse = struct {
    shape: font.outline.Outline = .empty,
};

/// The atlas emptied and every glyph rasterised into it again.
const FillAtlas = struct {
    gpa: Allocator,
    face: *const Font,
    glyphs: []const u16,
    pixels_per_em: f32,
    atlas: *Atlas,
    /// Null: through `Font.render`, as a caller would first write it.
    reuse: ?*Reuse,
    placed: u32 = 0,

    fn run(self: *FillAtlas) !void {
        self.atlas.clear();
        const scale = self.face.scaleFor(self.pixels_per_em);
        var placed: u32 = 0;
        for (self.glyphs) |g| {
            if (self.reuse) |reuse| {
                try self.face.outlineOf(self.gpa, g, &reuse.shape);
                if (reuse.shape.isEmpty()) continue;
                const place: font.raster.Placement = .init(reuse.shape.bounds(), scale);
                place.apply(&reuse.shape);
                var bitmap = try font.raster.rasterize(self.gpa, reuse.shape, place.width, place.height);
                defer bitmap.deinit(self.gpa);
                if (!self.atlas.put(bitmap)) break;
            } else {
                var r = try self.face.render(self.gpa, g, scale);
                defer r.deinit(self.gpa);
                if (!self.atlas.put(r.bitmap)) break;
            }
            placed += 1;
        }
        self.placed = placed;
        std.mem.doNotOptimizeAway(self.atlas.pixels.ptr);
    }
};

const Measure = struct {
    scaled: Font.Scaled,
    strings: []const []const u8,

    fn run(self: *Measure) !void {
        var total: f32 = 0;
        for (self.strings) |s| total += try self.scaled.measure(s);
        std.mem.doNotOptimizeAway(total);
    }
};

const KernPairs = struct {
    face: *const Font,
    glyphs: []const u16,
    nonzero: u32 = 0,

    fn run(self: *KernPairs) !void {
        var sum: i64 = 0;
        var nonzero: u32 = 0;
        for (self.glyphs) |left| for (self.glyphs) |right| {
            const k = try self.face.kern(left, right);
            sum += k;
            nonzero += @intFromBool(k != 0);
        };
        self.nonzero = nonzero;
        std.mem.doNotOptimizeAway(sum);
    }
};

/// One byte a pixel, packed on shelves: a row as tall as the tallest glyph
/// in it, filled left to right, a new one below when the next will not fit.
const Atlas = struct {
    pixels: []u8,
    width: u32,
    height: u32,
    pen_x: u32 = 1,
    pen_y: u32 = 1,
    shelf: u32 = 0,
    used: u64 = 0,

    fn init(arena: Allocator, width: u32, height: u32) !Atlas {
        const pixels = try arena.alloc(u8, @as(usize, width) * height);
        @memset(pixels, 0);
        return .{ .pixels = pixels, .width = width, .height = height };
    }

    fn clear(self: *Atlas) void {
        @memset(self.pixels, 0);
        self.pen_x = 1;
        self.pen_y = 1;
        self.shelf = 0;
        self.used = 0;
    }

    /// False when it is full.
    fn put(self: *Atlas, bitmap: font.raster.Bitmap) bool {
        const w = bitmap.width;
        const h = bitmap.height;
        if (w == 0 or h == 0) return true;
        if (self.pen_x + w + 1 > self.width) {
            self.pen_x = 1;
            self.pen_y += self.shelf + 1;
            self.shelf = 0;
        }
        if (self.pen_y + h + 1 > self.height or w + 2 > self.width) return false;
        for (0..h) |row| {
            const at = (self.pen_y + row) * self.width + self.pen_x;
            @memcpy(self.pixels[at..][0..w], bitmap.row(@intCast(row)));
        }
        self.pen_x += w + 1;
        self.shelf = @max(self.shelf, h);
        self.used += @as(u64, w) * h;
        return true;
    }
};

// -------------------------------------------------------------------------
// Inputs
// -------------------------------------------------------------------------

const FontFile = struct { name: []const u8, bytes: []const u8 };

/// The first of `names` in `dir` that can be read, or null.
fn readFirst(arena: Allocator, io: Io, dir: []const u8, names: []const []const u8) !?FontFile {
    for (names) |name| {
        const path = try std.fmt.allocPrint(arena, "{s}/{s}", .{ dir, name });
        const bytes = Io.Dir.cwd().readFileAlloc(io, path, arena, .limited(64 << 20)) catch continue;
        return .{ .name = name, .bytes = bytes };
    }
    return null;
}

fn glyphsOf(arena: Allocator, face: *const Font, codepoints: []const u21) ![]u16 {
    var glyphs: std.ArrayList(u16) = .empty;
    for (codepoints) |c| if (face.has(c)) try glyphs.append(arena, face.glyphFor(c));
    return glyphs.items;
}

/// The first `n` ideographs from U+4E00 that the face draws: distinct
/// glyphs, as a page of Chinese text brings.
fn cjkGlyphs(arena: Allocator, face: *const Font, n: usize) ![]u16 {
    var glyphs: std.ArrayList(u16) = .empty;
    var c: u21 = 0x4E00;
    while (glyphs.items.len < n and c <= 0x9FFF) : (c += 1) {
        if (face.has(c)) try glyphs.append(arena, face.glyphFor(c));
    }
    return glyphs.items;
}

const words = [_][]const u8{
    "File",     "Edit",   "View",    "Window", "Help",    "Save",      "Open",    "Recent",  "Settings", "Export",
    "Import",   "Scene",  "Project", "Assets", "Texture", "Material",  "Shader",  "Lighting", "Wavy",    "AVATAR",
    "Toggle",   "Yellow", "Tower",   "Volume", "Player",  "Inventory", "Quest",   "Options", "Apply",    "Cancel",
    "keyframe", "offset", "Vertex",  "LOD",    "Typeface", "Kerning",  "WAVE",    "Tracks",  "Layer",    "Visible",
};

/// Menu items, buttons and labels: two to four words each.
fn makeLabels(arena: Allocator, random: std.Random, n: usize) ![]const []const u8 {
    const labels = try arena.alloc([]const u8, n);
    for (labels) |*label| {
        var line: std.ArrayList(u8) = .empty;
        const count = 2 + random.uintLessThan(usize, 3);
        for (0..count) |k| {
            if (k > 0) try line.append(arena, ' ');
            try line.appendSlice(arena, words[random.uintLessThan(usize, words.len)]);
        }
        label.* = line.items;
    }
    return labels;
}

fn makeParagraph(arena: Allocator, random: std.Random, len: usize) ![]const u8 {
    var text: std.ArrayList(u8) = .empty;
    while (text.items.len < len) {
        try text.appendSlice(arena, words[random.uintLessThan(usize, words.len)]);
        try text.append(arena, if (random.uintLessThan(u8, 12) == 0) '.' else ' ');
    }
    return text.items[0..len];
}

// -------------------------------------------------------------------------
// Timing and the fluxion-bench-v1 file
// -------------------------------------------------------------------------

const Timing = struct { ns_median: u64, ns_p95: u64, iters: u64 };

const Result = struct {
    case: []const u8,
    timing: Timing,
    bytes: u64,
    /// More figures, as JSON members without the braces.
    extra: []const u8,
};

fn per(ns: u64, n: u64) f64 {
    return @as(f64, @floatFromInt(ns)) / @as(f64, @floatFromInt(@max(n, 1)));
}

fn spreadPct(t: Timing) f64 {
    if (t.ns_median == 0) return 0;
    return 100 * (@as(f64, @floatFromInt(t.ns_p95)) - @as(f64, @floatFromInt(t.ns_median))) / @as(f64, @floatFromInt(t.ns_median));
}

fn nanosSince(io: Io, start: Io.Timestamp) u64 {
    const elapsed = start.durationTo(Io.Timestamp.now(io, .awake));
    return @intCast(elapsed.nanoseconds);
}

const Bench = struct {
    arena: Allocator,
    io: Io,
    rounds: usize,
    only: ?[]const u8,
    out: *Io.Writer,
    results: std.ArrayList(Result) = .empty,

    fn header(self: *Bench) !void {
        try self.out.print("{s:<46}{s:>12}{s:>12}{s:>8}\n", .{ "case", "median", "p95", "spread" });
        try self.out.flush();
    }

    /// Times `op.run()`: once to warm up, once to see how many make a round
    /// of `min_round_ns`, then `rounds` rounds of that many. Null when
    /// `--only` leaves the case out.
    fn measure(self: *Bench, name: []const u8, op: anytype) !?Timing {
        if (self.only) |o| if (std.mem.indexOf(u8, name, o) == null) return null;
        try op.run();
        const start = Io.Timestamp.now(self.io, .awake);
        try op.run();
        const once = @max(nanosSince(self.io, start), 1);
        const reps: u64 = @max(1, (min_round_ns + once - 1) / once);

        var samples: [max_rounds]u64 = undefined;
        for (samples[0..self.rounds]) |*sample| {
            const t = Io.Timestamp.now(self.io, .awake);
            for (0..reps) |_| try op.run();
            sample.* = nanosSince(self.io, t) / reps;
        }
        const s = samples[0..self.rounds];
        std.mem.sort(u64, s, {}, std.sort.asc(u64));
        const p95_index = @min(s.len - 1, (s.len * 95 + 99) / 100 - 1);
        return .{ .ns_median = s[s.len / 2], .ns_p95 = s[p95_index], .iters = reps * self.rounds };
    }

    fn add(self: *Bench, name: []const u8, t: Timing, bytes: u64, comptime extra_fmt: []const u8, extra_args: anytype) !void {
        const extra = try std.fmt.allocPrint(self.arena, extra_fmt, extra_args);
        try self.results.append(self.arena, .{ .case = name, .timing = t, .bytes = bytes, .extra = extra });
        try self.out.print("{s:<46}{d:>9.3} ms{d:>9.3} ms{d:>7.1}%  {s}\n", .{
            name, @as(f64, @floatFromInt(t.ns_median)) / 1e6, @as(f64, @floatFromInt(t.ns_p95)) / 1e6, spreadPct(t), extra,
        });
        try self.out.flush();
    }

    fn addGlyphRate(self: *Bench, name: []const u8, t: Timing, glyphs: usize, covered: u64, font_name: []const u8) !void {
        try self.add(name, t, covered, "\"glyphs\": {d}, \"ns_per_glyph\": {d:.1}, \"glyphs_per_s\": {d:.0}, \"pixels\": {d}, \"font\": \"{s}\"", .{
            glyphs, per(t.ns_median, glyphs), 1e9 / per(t.ns_median, glyphs), covered, font_name,
        });
    }

    fn addAtlas(self: *Bench, name: []const u8, t: Timing, atlas: *const Atlas, placed: u32, font_name: []const u8) !void {
        const area = @as(u64, atlas.width) * atlas.height;
        try self.add(name, t, area, "\"glyphs\": {d}, \"ns_per_glyph\": {d:.1}, \"glyphs_per_s\": {d:.0}, \"atlas\": \"{d}x{d}\", \"fill_pct\": {d:.1}, \"font\": \"{s}\"", .{
            placed, per(t.ns_median, placed), 1e9 / per(t.ns_median, placed), atlas.width, atlas.height, 100 * per(atlas.used, area), font_name,
        });
    }

    fn skip(self: *Bench, name: []const u8, why: []const u8) !void {
        try self.out.print("{s:<46} skipped: {s}\n", .{ name, why });
    }

    fn writeJson(self: *Bench, gpa: Allocator, path: []const u8, lib: []const u8) !void {
        var j: Io.Writer.Allocating = .init(gpa);
        defer j.deinit();
        const w = &j.writer;
        try w.print("{{\"schema\": \"fluxion-bench-v1\", \"lib\": \"{s}\", \"machine\": {{\"cpu\": \"{s}\", \"arch\": \"{s}\", \"os\": \"{s}\"}}, \"optimize\": \"{s}\", \"rounds\": {d},\n \"results\": [\n", .{
            lib, builtin.cpu.model.name, @tagName(builtin.cpu.arch), @tagName(builtin.os.tag), @tagName(builtin.mode), self.rounds,
        });
        for (self.results.items, 0..) |r, k| {
            try w.print("  {{\"lib\": \"{s}\", \"case\": \"{s}\", \"better\": \"lower\", \"ns_median\": {d}, \"ns_p95\": {d}, \"bytes\": {d}, \"iters\": {d}, \"extra\": {{\"spread_pct\": {d:.2}{s}{s}}}}}{s}\n", .{
                lib,                     r.case, r.timing.ns_median, r.timing.ns_p95, r.bytes, r.timing.iters, spreadPct(r.timing),
                if (r.extra.len > 0) ", " else "", r.extra, if (k + 1 < self.results.items.len) "," else "",
            });
        }
        try w.writeAll(" ]}\n");
        try Io.Dir.cwd().writeFile(self.io, .{ .sub_path = path, .data = j.written() });
        try self.out.print("wrote {s}\n", .{path});
    }
};
