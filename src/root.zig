// SPDX-License-Identifier: MIT OR Apache-2.0

//! Fluxion Font - a TrueType or OpenType file, and the pixels it describes.
//!
//! The work is done by a C core every language shares
//! (`Code/RendererCore/Fonts`: C, with C3 and C# beside it), so a glyph comes
//! out the same bytes whichever of them drew it. This is the Zig face of it:
//!
//!   `Font`     a font opened: the tables parsed, and what a renderer asks
//!   `outline`  the shape of a glyph: contours of lines and curves
//!   `raster`   the outline to coverage, with the edges smoothed
//!   `gsub`     the glyphs `Font.substitute` puts an emoji sequence together in
//!   `emoji`    where one emoji's characters end
//!   `fallback` which of several fonts draws each part of a run of text
//!
//! ```zig
//! const fonts = @import("fluxion_font");
//!
//! var font: fonts.Font = try .init(bytes);
//!
//! const text = font.at(16);              // sixteen pixels per em
//! const width = try text.measure("Hello");
//!
//! var glyph = try font.render(gpa, try font.glyphFor('H'), text.scale);
//! defer glyph.deinit(gpa);
//! ```
//!
//! **The bytes are borrowed.** A `Font` holds views into the file it was given
//! and copies none of it, so the file must outlive the font - which is what
//! makes opening one nearly free, and why `@embedFile` is the usual way to
//! carry one.
//!
//! **It reads a font; it does not choose one.** There is no system font
//! directory and no shaping. Which file to open is the program's business,
//! and turning a run of text into a sequence of glyphs with ligatures and
//! marks in the right places is a much larger library than this one. What
//! this does is the part underneath both: bytes in, coverage out. Given the
//! fonts to fall back on, `fallback` says which of them draws each emoji and
//! each character the text's own font lacks - choosing between them, never
//! looking for one.
//!
//! **Both kinds of outline.** A TrueType font keeps its shapes as rings of
//! points in `glyf`; a PostScript-flavoured OpenType font keeps them as
//! charstrings in `CFF `, small programs the core runs. Both come out as an
//! `Outline`. `CFF2`, the variable-font form, is not read.
//!
//! **Nothing here trusts the file.** Every offset is checked against the
//! length it points into before it is followed, because a font is a file that
//! arrives from somewhere, and a table directory is a list of offsets a
//! malformed one can point anywhere. A table that runs past the end of the
//! file is clipped to it; an offset that starts past the end is an error.
//!
//! Nothing here allocates except through the allocator it is handed.

/// A font opened, and everything a renderer asks of it.
pub const Font = @import("Font.zig").Font;

pub const outline = @import("outline.zig");
pub const raster = @import("raster.zig");
pub const gsub = @import("gsub.zig");
pub const emoji = @import("emoji.zig");
pub const fallback = @import("fallback.zig");

/// A font at one size: measuring, line height, and the scale to render at.
/// See `Font.at`.
pub const Scaled = Font.Scaled;

/// A glyph rasterised, with where it sits relative to the pen. See
/// `Font.render`.
pub const Rendered = Font.Rendered;

/// Where a font is in its file. See `Font.file`.
pub const File = Font.File;

/// The shape of one glyph. See `outline`.
pub const Outline = outline.Outline;

/// Coverage, eight bits a pixel. See `raster`.
pub const Bitmap = raster.Bitmap;

/// Where a glyph sits in its bitmap, and how big that bitmap is. See `raster`.
pub const Placement = raster.Placement;

/// The glyph a font draws for a character it has nothing for.
pub const notdef = Font.notdef;

/// A colour glyph drawn, and what `Font.renderColor` is told. See `Font`.
pub const Colored = Font.Colored;
pub const ColorOptions = Font.ColorOptions;
pub const Decoded = Font.Decoded;

test {
    _ = @import("Font.zig");
    _ = outline;
    _ = raster;
    _ = gsub;
    _ = emoji;
    _ = fallback;
}
