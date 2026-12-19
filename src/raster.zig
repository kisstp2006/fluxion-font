// SPDX-License-Identifier: MIT OR Apache-2.0

//! An outline to coverage: eight bits a pixel, the edges antialiased by the
//! exact area each pixel has inside the shape (signed-area accumulation, as
//! font-rs does it), non-zero winding. The arithmetic is the C core's, so
//! every language that draws a glyph draws the same bytes.

const std = @import("std");
const testing = std.testing;
const Allocator = std.mem.Allocator;
const c = @import("c.zig");
const outline = @import("outline.zig");
const Outline = outline.Outline;

/// Coverage, row by row from the top, `width` bytes a row.
pub const Bitmap = struct {
    pixels: []u8,
    width: u32,
    height: u32,

    pub const empty: Bitmap = .{ .pixels = &.{}, .width = 0, .height = 0 };

    pub fn deinit(self: *Bitmap, gpa: Allocator) void {
        gpa.free(self.pixels);
        self.* = undefined;
    }

    pub inline fn isEmpty(self: Bitmap) bool {
        return self.width == 0 or self.height == 0;
    }

    pub inline fn at(self: Bitmap, x: u32, y: u32) u8 {
        if (x >= self.width or y >= self.height) return 0;
        return self.pixels[y * self.width + x];
    }

    pub inline fn row(self: Bitmap, y: u32) []const u8 {
        if (y >= self.height) return &.{};
        return self.pixels[y * self.width ..][0..self.width];
    }

    /// The core's pixels, owned by the caller's allocator, as a bitmap.
    pub fn adopt(pixels: [*c]u8, width: u32, height: u32) Bitmap {
        const p = pixels orelse return .empty;
        return .{ .pixels = p[0 .. @as(usize, width) * height], .width = width, .height = height };
    }
};

/// `shape`, already in pixels with y down, drawn into a `width` by `height`
/// bitmap. What falls outside is clipped.
pub fn rasterize(gpa: Allocator, shape: Outline, width: u32, height: u32) Allocator.Error!Bitmap {
    const a = c.allocator(&gpa);
    var pixels: [*c]u8 = null;
    if (c.api.fx_font_rasterize(&a, @ptrCast(&shape), width, height, &pixels) != c.api.FX_FONT_OK) return error.OutOfMemory;
    return .adopt(pixels, width, height);
}

/// Where a glyph sits in its bitmap, and how big that bitmap is: the scale,
/// the size in whole pixels, the offset that puts the shape's top left at
/// the origin, and where that origin is relative to the pen (`top` up from
/// the baseline).
pub const Placement = extern struct {
    scale: f32,
    width: u32,
    height: u32,
    offset_x: f32,
    offset_y: f32,
    left: i32,
    top: i32,

    pub fn init(bounds: outline.Bounds, scale: f32) Placement {
        const placed = c.api.fx_font_place(@as(*const c.api.fx_font_bounds, @ptrCast(&bounds)).*, scale);
        return @as(*const Placement, @ptrCast(&placed)).*;
    }

    /// Scale, flip y, and move the shape into its bitmap.
    pub fn apply(self: Placement, shape: *Outline) void {
        shape.transform(self.scale, -self.scale, self.offset_x, self.offset_y);
    }
};

// -------------------------------------------------------------------------
// Tests
// -------------------------------------------------------------------------

fn coverage(bitmap: Bitmap) f32 {
    var total: f64 = 0;
    for (bitmap.pixels) |p| total += @as(f64, @floatFromInt(p)) / 255.0;
    return @floatCast(total);
}

fn cmd(kind: outline.Command.Kind, points: []const [2]f32) outline.Command {
    var out: outline.Command = .{ .kind = kind };
    for (points, 0..) |p, k| out.p[k] = .init(p[0], p[1]);
    return out;
}

fn rectangle(x0: f32, y0: f32, x1: f32, y1: f32) [5]outline.Command {
    return .{ cmd(.move, &.{.{ x0, y0 }}), cmd(.line, &.{.{ x1, y0 }}), cmd(.line, &.{.{ x1, y1 }}), cmd(.line, &.{.{ x0, y1 }}), cmd(.close, &.{}) };
}

fn draw(commands: []outline.Command, width: u32, height: u32) !Bitmap {
    return rasterize(testing.allocator, .{ .commands = commands.ptr, .len = commands.len }, width, height);
}

test "a whole-pixel rectangle is filled solid, with nothing outside it" {
    var shape = rectangle(2, 2, 8, 6);
    var bitmap = try draw(&shape, 10, 10);
    defer bitmap.deinit(testing.allocator);
    try testing.expectEqual(255, bitmap.at(3, 3));
    try testing.expectEqual(255, bitmap.at(7, 5));
    try testing.expectEqual(0, bitmap.at(0, 0));
    try testing.expectEqual(0, bitmap.at(9, 9));
    try testing.expectEqual(0, bitmap.at(1, 3));
    try testing.expectEqual(0, bitmap.at(8, 3));
    try testing.expectApproxEqAbs(24, coverage(bitmap), 0.05);
}

test "a half-pixel edge comes out half covered" {
    var shape = rectangle(0, 0, 2.5, 4);
    var bitmap = try draw(&shape, 4, 4);
    defer bitmap.deinit(testing.allocator);
    try testing.expectEqual(255, bitmap.at(0, 0));
    try testing.expectEqual(255, bitmap.at(1, 0));
    try testing.expectApproxEqAbs(128, @as(f32, @floatFromInt(bitmap.at(2, 0))), 3);
    try testing.expectEqual(0, bitmap.at(3, 0));
    try testing.expectApproxEqAbs(10, coverage(bitmap), 0.1);
}

test "a contour inside another one is a hole, and one wound backwards still fills" {
    var shape = rectangle(0, 0, 10, 10) ++ rectangle(3, 7, 7, 3);
    var bitmap = try draw(&shape, 10, 10);
    defer bitmap.deinit(testing.allocator);
    try testing.expectEqual(255, bitmap.at(1, 1));
    try testing.expectEqual(0, bitmap.at(5, 5));
    try testing.expectApproxEqAbs(84, coverage(bitmap), 0.2);

    var backwards = rectangle(2, 8, 8, 2);
    var other = try draw(&backwards, 10, 10);
    defer other.deinit(testing.allocator);
    try testing.expectEqual(255, other.at(5, 5));
    try testing.expectApproxEqAbs(36, coverage(other), 0.2);
}

test "an unclosed contour is closed rather than bleeding" {
    var shape = [_]outline.Command{ cmd(.move, &.{.{ 2, 2 }}), cmd(.line, &.{.{ 8, 2 }}), cmd(.line, &.{.{ 8, 8 }}) };
    var bitmap = try draw(&shape, 10, 10);
    defer bitmap.deinit(testing.allocator);
    try testing.expectEqual(0, bitmap.at(0, 9));
    try testing.expectEqual(0, bitmap.at(9, 9));
    try testing.expect(coverage(bitmap) < 25);
}

test "a cubic is smooth, and covers what a circle would" {
    const k: f32 = 0.5523 * 16;
    var shape = [_]outline.Command{
        cmd(.move, &.{.{ 16, 16 }}),
        cmd(.line, &.{.{ 0, 16 }}),
        cmd(.cubic, &.{ .{ 0, 16 - k }, .{ 16 - k, 0 }, .{ 16, 0 } }),
        cmd(.close, &.{}),
    };
    var bitmap = try draw(&shape, 16, 16);
    defer bitmap.deinit(testing.allocator);
    try testing.expectEqual(0, bitmap.at(0, 0));
    try testing.expectEqual(255, bitmap.at(15, 15));
    try testing.expectApproxEqAbs(64 * std.math.pi, coverage(bitmap), 2.5);
    var partial: usize = 0;
    for (bitmap.pixels) |p| {
        if (p > 10 and p < 245) partial += 1;
    }
    try testing.expect(partial > 8);
}

test "a shape larger than the bitmap is clipped; nothing, or no room, is nothing" {
    var shape = rectangle(-50, -50, 50, 50);
    var bitmap = try draw(&shape, 4, 4);
    defer bitmap.deinit(testing.allocator);
    for (bitmap.pixels) |p| try testing.expectEqual(255, p);

    var blank = try rasterize(testing.allocator, .empty, 4, 4);
    defer blank.deinit(testing.allocator);
    try testing.expectEqual(0, coverage(blank));
    var none = try rasterize(testing.allocator, .empty, 0, 10);
    defer none.deinit(testing.allocator);
    try testing.expect(none.isEmpty());
}

test "placement scales, flips y, and puts the shape's top left at the origin" {
    const placement: Placement = .init(.{ .min_x = 0, .min_y = 50, .max_x = 500, .max_y = 700 }, 0.1);
    try testing.expectEqual(50, placement.width);
    try testing.expectEqual(65, placement.height);
    try testing.expectEqual(0, placement.left);
    try testing.expectEqual(70, placement.top);

    var commands = rectangle(100, 200, 300, 600);
    var shape: Outline = .{ .commands = &commands, .len = commands.len };
    Placement.init(shape.bounds(), 0.05).apply(&shape);
    const box = shape.bounds();
    try testing.expectApproxEqAbs(0, box.min_x, 0.001);
    try testing.expectApproxEqAbs(0, box.min_y, 0.001);
    try testing.expectApproxEqAbs(10, box.max_x, 0.001);
    try testing.expectApproxEqAbs(20, box.max_y, 0.001);

    const nothing: Placement = .init(.empty, 0.1);
    try testing.expectEqual(0, nothing.width);
    try testing.expectEqual(0, nothing.height);
}
