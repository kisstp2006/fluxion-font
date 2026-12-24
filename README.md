# Fluxion Font

A TrueType or OpenType file, and the pixels it describes - in C, with Zig,
C3 and C# on top. No dependencies.

The work is done by a C core (`Code/RendererCore/Fonts`) that every
language calls, so a glyph comes out the same bytes whether Zig, C, C3 or C#
drew it: the parsing, the outlines, the rasteriser, the colour glyphs, the
kerning and the emoji clusters are all there, written so their floating
point is bit-for-bit reproducible (no fused multiply-add, IEEE minimum and
maximum, its own sine, cosine and arc tangent).

| Where | What it is |
| --- | --- |
| `Code/RendererCore/Fonts/fluxion_font.h` | The C API: `fx_font_*`. |
| `Code/RendererCore/Fonts/Implementation/` | The C core: `tables.c` (the file, `cmap`, metrics, opening), `outlines.c` (`glyf` and `CFF `), `raster.c`, `color.c` (`COLR`/`CPAL`, `CBLC`/`CBDT`), `layout.c` (`GPOS`/`kern`, `GSUB`, emoji clusters, fallback). |
| `Code/RendererCore/Fonts/C3/` | The C3 module, `fluxion::renderercore::font`. |
| `Code/RendererCore/Fonts/Managed/` | The C# binding, `Fluxion.RendererCore.Fonts`. |
| `src/` | The Zig API, `fluxion_font`. |
| `UnitTests/RendererCoreTest/Fonts/` | The C, C3 and C# tests, over one font built byte by byte and the same pixels pinned in each. |
| `Tools/Bench/` | The benchmark (`zig build bench`). |
| `Data/Samples/` | The examples. |

The Zig modules:

| Module | What it is |
| --- | --- |
| `Font` | A font opened: the tables parsed, and what a renderer asks. The front door. |
| `outline` | The shape itself: closed contours of lines and curves, quadratic or cubic. |
| `raster` | The outline to coverage, with the edges smoothed. |
| `gsub` | The glyphs `Font.substitute` puts an emoji sequence together in. |
| `emoji` | Where one emoji's characters end: selectors, skin tones, joiners, flags, keycaps. |
| `fallback` | Which of several fonts draws each part of a run of text. |

```zig
const font = @import("fluxion_font");

var face: font.Font = try .init(@embedFile("Inter.ttf"));

const text = face.at(16);                       // sixteen pixels per em
const width = try text.measure("Hello");
const line = text.lineHeight();

var glyph = try face.render(gpa, face.glyphFor('H'), text.scale);
defer glyph.deinit(gpa);
// glyph.bitmap is one byte of coverage per pixel; glyph.left and glyph.top
// say where it goes relative to the pen.
```

## What it is for

The piece the fluxion ecosystem did not have.
[Fluxion Text](https://github.com/kisstp2006/fluxion-text) can wrap a
paragraph if you tell it how wide each character is; nothing could tell it.
[Fluxion UI](https://github.com/kisstp2006/fluxion-ui) can lay out a
paragraph if you tell it how big the text is; nothing could tell it that
either. This is what answers both, and it draws the glyphs afterwards.

**Bytes in, coverage out.** It reads a font; it does not choose one. There is
no system font directory - which file to open is the program's business.
Given the fonts to fall back on, `fallback` says which of them draws each
emoji and each character the text's own font lacks.

## Emoji

An emoji font is read like any other and drawn in colour:

```zig
var text_face: font.Font = try .init(text_bytes);
var emoji_face: font.Font = try .init(emoji_bytes);  // seguiemj.ttf, NotoColorEmoji.ttf
const faces = [_]*const font.Font{ &text_face, &emoji_face };

var glyphs: font.fallback.Glyphs = .init(&faces, "Hi 👋🏽 👨‍👩‍👧");
while (glyphs.next()) |placed| {
    const face = faces[placed.face];
    if (face.hasColor(placed.glyph)) {
        var picture = (try face.renderColor(gpa, placed.glyph, 32, .{ .decode_png = decode })).?;
        defer picture.deinit(gpa);
        // picture.pixels: straight RGBA, picture.left/top/advance as `render`
    }
}
```

- **Which font:** a cluster that wants to be an emoji - one that is emoji
  unless asked otherwise, or has a selector, a skin tone, a joiner or a
  keycap after it, or is a flag - goes to the first fallback that has it;
  anything else stays in its own font until that font lacks it.
- **Sequences:** the font's `ccmp` substitutions run over the cluster, which
  is how a family, a flag or a skin tone becomes the glyph the font drew for
  it. A joiner or a selector the font draws nothing for is dropped.
- **Colour:** `COLR` version 0 (layers, each one colour) and version 1 (a
  tree of paints: solid, linear, radial and sweep gradients, transforms,
  blend modes), drawn in premultiplied floating point; `CBDT` pictures,
  scaled with an area filter. The PNG decoding is the caller's, through
  `ColorOptions.decode_png`, so this stays free of dependencies.
- **Edges:** a transparent pixel of a colour glyph carries the colour beside
  it, so a filtered sample at the edge does not darken.

## Install

```bash
zig fetch --save git+https://github.com/kisstp2006/fluxion-font
```

```zig
const fluxion = b.dependency("fluxion_font", .{ .target = target, .optimize = optimize });
exe_mod.addImport("fluxion_font", fluxion.module("fluxion_font"));
```

**Nothing comes with it.** A font file is bytes, and turning bytes into
coverage needs arithmetic and an allocator. Nothing here opens a window,
decodes an image or talks to a GPU, so nothing here depends on the packages
that do - which also means it builds for `wasm32-freestanding` unchanged.

## The path a glyph takes

```
bytes ──▶ directory ──▶ cmap ──▶ glyf | CFF ──▶ outline ──▶ raster ──▶ coverage
          of tables     'H' is   glyph 43       contours    pixels
                        glyph 43 is these       of curves
```

The fork in the middle is the one thing about OpenType worth knowing before
opening a file. A TrueType font stores each glyph as rings of points in
`glyf`, with quadratic curves between them. A PostScript-flavoured one - the
`.otf` a foundry sells, and most of what is served as a webfont - stores each
glyph as a **charstring** in `CFF `: a small program in a stack language,
with cubic curves, subroutines and hints, that a reader runs to find out what
the glyph looks like. Either way it comes out as an `Outline`.

## Nothing here trusts the file

A font is a file that arrives from somewhere - downloaded, embedded in a
document, picked up off the system - and a table directory is a list of
offsets that a malformed one can point anywhere. So there is no pointer
arithmetic that is not checked first: every read is bounds-checked against
the table it is in, and an offset past the end is `error.OutOfBounds`
(`FX_FONT_OUT_OF_BOUNDS`) rather than a surprise - the same error, at the same
read, in every language.

That costs a comparison per field and it is worth it. A glyph is read once
into an atlas that is then used for the life of the program: the parse happens
hundreds of times and the drawing happens millions. The place to be fast is
`raster`.

Two things the checking catches that are worth naming, because both are in
real files rather than hypothetical ones:

- **A table whose length runs past the end of the file** is clipped to it
  rather than refused. Fonts in the wild do this to their last table.
- **A composite glyph that refers to itself** stops eight deep with an
  error, rather than recursing until the stack runs out. A charstring
  subroutine that calls itself stops the same way, ten deep.

## The rasteriser

Signed-area accumulation, and it is worth knowing that it is not a scanline
fill. For every line segment it records **how much the coverage changes** at
each pixel the segment crosses - a signed number - and nothing is sorted and
nothing is filled. One running sum over the buffer afterwards turns those
changes into coverage: inside a shape the upward and downward edges have
cancelled to one, outside to zero, and along an edge to something between,
which *is* the antialiasing. It falls out of the arithmetic rather than being
added on top.

Two things come free with it:

- **Winding.** The hole in an `o` is a contour going the other way, so its
  contributions are negative and the sum returns to zero inside it. Nothing
  has to know which contour is which.
- **A contour drawn backwards still fills**, because the coverage is the
  absolute value of the sum.

The idea is Raph Levien's, from font-rs.

## What is here, and what is not

Read and tested:

- TrueType outlines (`glyf`), simple and composite, under any two-by-two transform
- PostScript outlines (`CFF `): the whole Type 2 charstring set - lines,
  curves, flex, hints counted and skipped, local and global subroutines with
  their bias, `seac` accent composition - and CID-keyed fonts with a Private
  DICT per font dict, which is what every CJK OpenType font is
- Character maps in formats 0, 4, 6 and 12, including the Windows Symbol shift
- `head`, `hhea`, `hmtx`, `maxp`, `OS/2`, and `kern` in format 0
- Kerning from `GPOS`: the pair adjustments (lookup type 2, pair lists and
  class grids, inside extensions or not) that the `kern` feature names,
  resolved when the font opens so `Font.kern` is a few coverage searches.
  A font that kerns there - Inter has no `kern` table at all - is kerned
  from it, and one that does not falls back to `kern`; never both
- TrueType collections (`.ttc`), one font at a time: `Font.initMember(bytes,
  index)`, which takes the file and the place in it that a system's font
  lookup hands back, and index nought of a file that is one font
- Antialiased rasterising, metrics, and string measurement with kerning
- Colour glyphs: `COLR` versions 0 and 1 with `CPAL`, and `CBLC`/`CBDT`
  pictures; a font of pictures and nothing else opens too
- `GSUB` single, multiple and ligature substitution, contextual and chained
  contextual in all three formats, and extensions - for an emoji cluster
- Emoji clusters, and choosing between a text's own font and its fallbacks

Not here, and each for a reason:

| | Why |
| --- | --- |
| **`CFF2` and variable fonts** | The variable form of both outline formats blends several sets of coordinates by an axis position, and `CFF2` has a different header and DICT-less layout to go with it. A static instance of any variable font reads fine; the variation itself is a second library. |
| **Hinting** | A bytecode stack machine with about eighty instructions, whose result is only visible below fourteen pixels on a display that is not high-density. A good antialiased rasteriser instead is the trade every modern text stack has made. |
| **Shaping** | Ligatures, marks and reordering need the whole of `GSUB` and `GPOS` run over whole runs, which is its own library. One glyph per codepoint plus pair kerning is correct for Latin, Greek, Cyrillic and CJK. Of `GPOS`, only pair kerning is read, and of a pair only the first glyph's horizontal advance: marks are not placed on their bases, and cursive attachment and contextual kerning are not applied. The `kern` lookups of every script are taken together, since a pair comes without its script. `GSUB` is run only over an emoji cluster, and a lookup's flags are not read by either. |
| **`sbix`, `SVG ` and variable colour** | Apple's picture table and SVG glyphs are other formats again; a `Var` paint is drawn at its default values. |
| **A glyph atlas** | Packing rasterised glyphs into one texture belongs with whatever owns the texture. This hands you the coverage. |

## Examples

```bash
zig build example
zig build example -- C:/Windows/Fonts/segoeui.ttf "Áévgj W." 26
```

Opens a font, says what is in it, and draws the text as characters:

```
C:/Windows/Fonts/consola.ttf
  3031 glyphs, em square 2048 units
  ascender 1521, descender -527, line 2398 units
  character map format 4
  TrueType outlines
  tables: GDEF GPOS GSUB MERG OS/2 cmap cvt  fpgm gasp glyf head hhea hmtx loca maxp meta name post prep

  #@      @%
  #@      @%    :+#%*-     :+#%%#=      :*%%####.
  #@      @%   =%%**%@*    *%#+*%@+    =@#==%@#*.
  #@.     @%  .%#.   #@-   .     %@.   %%   .%#
  #@@@@@@@@%  +@-    .@#         +@:  :@+    #@
  #@+=====@%  #%      %%     .:--*@:  :@*    %%
  #@      @%  %%      #@   :#@@@@@@:   #%-  +@+
  #@      @%  %%      %%  .%%-.  +@:   *%@%%@*
  #@      @%  *@.    .%#  -@=    +@:  :@-:--.
  #@      @%  -@*    *@-  =@=   :%@:  =@=
  #@      @%   #@#==#@*   :%%==*@#@:  :%@%###+-
  #@      @%    +%@@%=     -%@@#:-@:   #%**##%@+
                  .          .        +@-    .%%
                                      %@      %%
                                      #@+.  .+@*
                                      .#@@%@@%+
```

A terminal is a grid of characters and a rasterised glyph is a grid of
coverage, so printing one against the other is a complete renderer in nine
lines - and it proves the whole path without a GPU, a window, or a way to look
at a PNG.

## Build

```bash
zig build test         # the Zig suite, and the C one
zig build test-native  # the C API from C
zig build test-c3      # the C3 module (-Dc3c=<path to c3c>)
zig build test-managed # the C# binding (.NET 10; -Ddotnet=<path>)
zig build native       # the C core as a static and a shared library, with its header
zig build example      # a font, described and drawn
zig build docs         # API docs into zig-out/docs
zig build bench        # rasterising, atlas filling, measuring timed; -- --out font.json
```

On an x86-64 computer it is built for processors with AVX2 and FMA (x86-64-v3),
whichever computer that is. `-Dcpu=` names another, `-Dcpu=native` its own; with
`-Dtarget=` alone it is the plainest of that kind.

The C core is a library of its own, always optimised, so a Debug build of a
program pays no -O0 for its pixels. Built static it needs no C library - the
program it is linked into, or its compiler's runtime, has the few functions it calls - which is
what lets it build for Android with nothing more.

The **integration tests open a font off this machine** and check the
pixels: that a capital `H` is two runs of ink near the top and one at the
crossbar, that an `o` has a hole in the middle, that a space has an advance
and no pixels, and that every glyph in the font - three thousand of them,
composites included - reads without a bounds error. On a machine with no
fonts they skip rather than fail. The **binding tests share one font built
byte by byte** and pin its pixels, so each language is held to the same
bytes.

## Requirements

Zig 0.17.0. For the bindings: c3c 0.8 and the .NET 10 SDK.

## License

`SPDX-License-Identifier: MIT OR Apache-2.0`

MIT OR Apache-2.0, at your option: [LICENSE-MIT](LICENSE-MIT) and
[LICENSE-APACHE](LICENSE-APACHE). Every Fluxion library is under the same two.
