// SPDX-License-Identifier: MIT OR Apache-2.0

//! The C core as Zig sees it: `Code/RendererCore/Fonts/fluxion_font.h`,
//! translated, with its statuses as this library's errors and a Zig
//! allocator behind the core's one function for memory.

const std = @import("std");
const Allocator = std.mem.Allocator;

pub const api = @import("c_api");

/// What can go wrong reading a font, or drawing from one.
pub const Error = error{
    /// A read ran past the end of the data it was given. Either the file is
    /// truncated or an offset in it is wrong; from here the two look the same.
    OutOfBounds,
    /// The file does not begin with a version this can read.
    NotAFont,
    /// A TrueType collection - several fonts in one file. `Font.initMember`
    /// opens one of them by index.
    IsACollection,
    /// A table the format requires is not in the directory.
    MissingTable,
    /// A table is present but its contents make no sense - a version this
    /// does not know, a count that cannot be right, a format not supported.
    Malformed,
} || Allocator.Error;

/// A status from the core, as an error. The colour statuses only come from
/// `fx_font_render_color`, which says so in its own error set.
pub fn check(status: c_int) (Error || error{ TooLarge, BadPicture })!void {
    return switch (status) {
        api.FX_FONT_OK => {},
        api.FX_FONT_OUT_OF_BOUNDS => error.OutOfBounds,
        api.FX_FONT_NOT_A_FONT => error.NotAFont,
        api.FX_FONT_IS_A_COLLECTION => error.IsACollection,
        api.FX_FONT_MISSING_TABLE => error.MissingTable,
        api.FX_FONT_MALFORMED => error.Malformed,
        api.FX_FONT_OUT_OF_MEMORY => error.OutOfMemory,
        api.FX_FONT_TOO_LARGE => error.TooLarge,
        api.FX_FONT_BAD_PICTURE => error.BadPicture,
        else => unreachable,
    };
}

/// `check`, for a call that cannot fail with a colour status.
pub fn ok(status: c_int) Error!void {
    return check(status) catch |err| switch (err) {
        error.TooLarge, error.BadPicture => unreachable,
        else => |e| e,
    };
}

/// The core's allocator, over `gpa`, which must outlive the call.
pub fn allocator(gpa: *const Allocator) api.fx_font_allocator {
    return .{ .realloc = realloc, .context = @constCast(gpa) };
}

fn realloc(context: ?*anyopaque, memory: ?*anyopaque, old: usize, new: usize, byte_align: usize) callconv(.c) ?*anyopaque {
    const gpa: *const Allocator = @ptrCast(@alignCast(context));
    const alignment: std.mem.Alignment = .fromByteUnits(byte_align);
    const ret = @returnAddress();
    const bytes = @as([*]u8, @ptrCast(memory orelse return gpa.rawAlloc(new, alignment, ret)))[0..old];
    if (new == 0) {
        gpa.rawFree(bytes, alignment, ret);
        return null;
    }
    if (gpa.rawRemap(bytes, alignment, new, ret)) |moved| return moved;
    const fresh = gpa.rawAlloc(new, alignment, ret) orelse return null;
    @memcpy(fresh[0..@min(old, new)], bytes[0..@min(old, new)]);
    gpa.rawFree(bytes, alignment, ret);
    return fresh;
}
