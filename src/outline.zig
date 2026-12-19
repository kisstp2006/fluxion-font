// SPDX-License-Identifier: MIT OR Apache-2.0

//! The shape of a glyph: closed contours of straight lines, quadratic
//! curves (TrueType) and cubic ones (PostScript), in font units with y up.
//! Built by the C core; kept, moved and measured here.

const std = @import("std");
const Allocator = std.mem.Allocator;
const c = @import("c.zig");

pub const Point = extern struct {
    x: f32 = 0,
    y: f32 = 0,

    pub const zero: Point = .{};

    pub inline fn init(x: f32, y: f32) Point {
        return .{ .x = x, .y = y };
    }

    pub inline fn midpoint(a: Point, b: Point) Point {
        return .{ .x = (a.x + b.x) / 2, .y = (a.y + b.y) / 2 };
    }

    pub fn format(self: Point, w: *std.Io.Writer) std.Io.Writer.Error!void {
        try w.print("({d:.1}, {d:.1})", .{ self.x, self.y });
    }
};

/// The box a shape fits in. `empty` contains nothing, so that including a
/// point in it gives a box of that point.
pub const Bounds = extern struct {
    min_x: f32,
    min_y: f32,
    max_x: f32,
    max_y: f32,

    pub const empty: Bounds = .{
        .min_x = std.math.floatMax(f32),
        .min_y = std.math.floatMax(f32),
        .max_x = -std.math.floatMax(f32),
        .max_y = -std.math.floatMax(f32),
    };

    pub inline fn width(self: Bounds) f32 {
        return @max(0, self.max_x - self.min_x);
    }

    pub inline fn height(self: Bounds) f32 {
        return @max(0, self.max_y - self.min_y);
    }

    pub inline fn isEmpty(self: Bounds) bool {
        return self.max_x < self.min_x or self.max_y < self.min_y;
    }

    pub fn include(self: *Bounds, point: Point) void {
        self.min_x = @min(self.min_x, point.x);
        self.min_y = @min(self.min_y, point.y);
        self.max_x = @max(self.max_x, point.x);
        self.max_y = @max(self.max_y, point.y);
    }
};

/// One step of a contour. A move or a line uses `p[0]`; a quadratic its
/// control and end, `p[0..2]`; a cubic its two controls and end; a close
/// none.
pub const Command = extern struct {
    kind: Kind,
    p: [3]Point = .{ Point.zero, Point.zero, Point.zero },

    pub const Kind = enum(u32) { move, line, quadratic, cubic, close };

    /// Where the pen is after it, or null for a close.
    pub fn endpoint(self: Command) ?Point {
        return switch (self.kind) {
            .move, .line => self.p[0],
            .quadratic => self.p[1],
            .cubic => self.p[2],
            .close => null,
        };
    }
};

/// A glyph's commands, in memory from the allocator handed to whatever
/// filled it. Reusable: `Font.outlineOf` overwrites what was there and keeps
/// the capacity.
pub const Outline = extern struct {
    commands: ?[*]Command = null,
    len: usize = 0,
    capacity: usize = 0,

    pub const empty: Outline = .{};

    pub fn deinit(self: *Outline, gpa: Allocator) void {
        const a = c.allocator(&gpa);
        c.api.fx_font_outline_free(self.raw(), &a);
        self.* = undefined;
    }

    /// Nothing in it, the memory kept for the next glyph.
    pub fn clear(self: *Outline) void {
        self.len = 0;
    }

    pub inline fn isEmpty(self: Outline) bool {
        return self.len == 0;
    }

    pub fn items(self: Outline) []Command {
        return if (self.commands) |commands| commands[0..self.len] else &.{};
    }

    /// The box around every point, control points included.
    pub fn bounds(self: Outline) Bounds {
        const box = c.api.fx_font_outline_bounds(@ptrCast(&self));
        return @as(*const Bounds, @ptrCast(&box)).*;
    }

    /// Every point to (x * scale_x + offset_x, y * scale_y + offset_y).
    pub fn transform(self: *Outline, scale_x: f32, scale_y: f32, offset_x: f32, offset_y: f32) void {
        c.api.fx_font_outline_transform(self.raw(), scale_x, scale_y, offset_x, offset_y);
    }

    /// Every point to (a x + c y + dx, b x + d y + dy).
    pub fn affine(self: *Outline, a: f32, b: f32, c_: f32, d: f32, dx: f32, dy: f32) void {
        c.api.fx_font_outline_affine(self.raw(), a, b, c_, d, dx, dy);
    }

    /// `other`'s commands after this one's.
    pub fn append(self: *Outline, gpa: Allocator, other: Outline) Allocator.Error!void {
        const a = c.allocator(&gpa);
        if (c.api.fx_font_outline_append(self.raw(), &a, @ptrCast(&other)) != c.api.FX_FONT_OK) return error.OutOfMemory;
    }

    pub fn contourCount(self: Outline) usize {
        return c.api.fx_font_outline_contours(@ptrCast(&self));
    }

    pub inline fn raw(self: *Outline) *c.api.fx_font_outline {
        return @ptrCast(self);
    }
};

test "an empty outline has empty bounds and nothing to draw" {
    const shape: Outline = .empty;
    try std.testing.expect(shape.isEmpty());
    try std.testing.expect(shape.bounds().isEmpty());
    try std.testing.expectEqual(0, shape.contourCount());
}

test "bounds cover every point, control points included, through a transform" {
    var commands = [_]Command{
        .{ .kind = .move, .p = .{ .init(0, 0), .zero, .zero } },
        .{ .kind = .cubic, .p = .{ .init(-5, 20), .init(30, -10), .init(10, 0) } },
        .{ .kind = .close },
    };
    var shape: Outline = .{ .commands = &commands, .len = commands.len };
    try std.testing.expectEqual(Bounds{ .min_x = -5, .min_y = -10, .max_x = 30, .max_y = 20 }, shape.bounds());
    try std.testing.expectEqual(1, shape.contourCount());
    shape.transform(2, -1, 1, 0);
    try std.testing.expectEqual(Bounds{ .min_x = -9, .min_y = -20, .max_x = 61, .max_y = 10 }, shape.bounds());
    try std.testing.expectEqual(Point.init(21, 0), commands[1].endpoint().?);
}

test "appending copies the other outline's commands after this one's" {
    const gpa = std.testing.allocator;
    var one = [_]Command{.{ .kind = .move, .p = .{ .init(1, 2), .zero, .zero } }};
    var shape: Outline = .empty;
    defer shape.deinit(gpa);
    try shape.append(gpa, .{ .commands = &one, .len = 1 });
    try shape.append(gpa, .{ .commands = &one, .len = 1 });
    try std.testing.expectEqual(2, shape.contourCount());
    shape.clear();
    try std.testing.expect(shape.isEmpty());
}
