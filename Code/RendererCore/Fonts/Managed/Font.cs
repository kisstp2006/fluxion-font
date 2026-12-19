// SPDX-License-Identifier: MIT OR Apache-2.0
using System.Runtime.InteropServices;
using System.Text;

namespace Fluxion.RendererCore.Fonts;

/// <summary>What the C core said, as fx_font_status names it.</summary>
public enum FontStatus
{
    Ok = 0,
    OutOfBounds = 1,
    NotAFont = 2,
    IsACollection = 3,
    MissingTable = 4,
    Malformed = 5,
    OutOfMemory = 6,
    TooLarge = 7,
    BadPicture = 8,
}

public sealed class FontException(FontStatus status) : Exception(Font.StatusName(status))
{
    public FontStatus Status { get; } = status;
}

[StructLayout(LayoutKind.Sequential)]
public struct Point { public float X, Y; }

[StructLayout(LayoutKind.Sequential)]
public struct Bounds { public float MinX, MinY, MaxX, MaxY; }

public enum CommandKind : uint { Move, Line, Quadratic, Cubic, Close }

/// <summary>One step of a contour: a move or line uses P0, a quadratic P0
/// and P1, a cubic all three.</summary>
[StructLayout(LayoutKind.Sequential)]
public struct Command
{
    public CommandKind Kind;
    public Point P0, P1, P2;
}

/// <summary>A glyph drawn: coverage (a byte a pixel) or, from RenderColor,
/// straight RGBA; where it sits relative to the pen; how far the pen moves.</summary>
public sealed class Glyph
{
    public required byte[] Pixels { get; init; }
    public uint Width { get; init; }
    public uint Height { get; init; }
    public int Left { get; init; }
    public int Top { get; init; }
    public float Advance { get; init; }
}

/// <summary>A CBDT picture's PNG to straight RGBA, for RenderColor: the
/// pixels, the width and the height. This library reads no PNG itself.</summary>
public delegate (byte[] Pixels, uint Width, uint Height) PngDecoder(ReadOnlySpan<byte> png);

/// <summary>A TrueType or OpenType font, opened over bytes it keeps pinned.
/// What it draws is byte for byte what the Zig, C and C3 APIs draw.</summary>
public sealed unsafe class Font : IDisposable
{
    private readonly GCHandle pin;
    private void* font;

    /// <summary>Open the index'th font of a file: 0 for a file that is one
    /// font, or any of a collection's.</summary>
    public Font(byte[] bytes, uint index = 0)
    {
        pin = GCHandle.Alloc(bytes, GCHandleType.Pinned);
        font = NativeMemory.Alloc(Native.fx_font_size());
        int status = Native.fx_font_init_member(font, (byte*)pin.AddrOfPinnedObject(), (nuint)bytes.Length, index);
        if (status != 0)
        {
            Dispose();
            throw new FontException((FontStatus)status);
        }
    }

    public void Dispose()
    {
        if (font != null) NativeMemory.Free(font);
        font = null;
        if (pin.IsAllocated) pin.Free();
    }


    internal void* Pointer => font != null ? font : throw new ObjectDisposedException(nameof(Font));

    /// <summary>The fx_font the C core reads, for another library's C API that
    /// takes one (fluxion-ui's renderers); valid while this is not disposed.</summary>
    public nint Handle => (nint)Pointer;

    private static void Check(int status)
    {
        if (status != 0) throw new FontException((FontStatus)status);
    }

    public static uint AbiVersion => Native.fx_font_abi_version();
    public static string StatusName(FontStatus status) => Marshal.PtrToStringUTF8((nint)Native.fx_font_status_name((int)status))!;

    public static uint CollectionCount(ReadOnlySpan<byte> bytes)
    {
        uint count;
        fixed (byte* p = bytes) Check(Native.fx_font_collection_count(p, (nuint)bytes.Length, &count));
        return count;
    }

    public bool IsPostScript => Native.fx_font_is_postscript(Pointer) != 0;
    public ushort GlyphCount => Native.fx_font_glyph_count(Pointer);
    public ushort GlyphFor(int codepoint) => Native.fx_font_glyph_for(Pointer, (uint)codepoint);
    public bool Has(int codepoint) => GlyphFor(codepoint) != 0;
    public float ScaleFor(float pixelsPerEm) => Native.fx_font_scale_for(Pointer, pixelsPerEm);
    public float Ascent(float scale) => Native.fx_font_ascent(Pointer, scale);
    public float Descent(float scale) => Native.fx_font_descent(Pointer, scale);
    public float LineHeight(float scale) => Native.fx_font_line_height(Pointer, scale);
    public bool HasColor(ushort glyph) => Native.fx_font_has_color(Pointer, glyph) != 0;

    public ushort Advance(ushort glyph)
    {
        ushort value;
        Check(Native.fx_font_advance(Pointer, glyph, &value));
        return value;
    }

    public short Kern(ushort left, ushort right)
    {
        short value;
        Check(Native.fx_font_kern(Pointer, left, right, &value));
        return value;
    }

    /// <summary>How wide text is at scale, kerned.</summary>
    public float Measure(float scale, string text)
    {
        byte[] utf8 = Encoding.UTF8.GetBytes(text);
        float width;
        fixed (byte* p = utf8) Check(Native.fx_font_measure(Pointer, scale, p, (nuint)utf8.Length, &width));
        return width;
    }

    /// <summary>How wide UTF-8 text is at scale, kerned: nothing copied or made.</summary>
    public float Measure(float scale, ReadOnlySpan<byte> utf8)
    {
        float width;
        fixed (byte* p = utf8) Check(Native.fx_font_measure(Pointer, scale, p, (nuint)utf8.Length, &width));
        return width;
    }

    /// <summary>A glyph's shape in font units, y up.</summary>
    public Command[] OutlineOf(ushort glyph, out Bounds bounds, out int contours)
    {
        var a = Native.Allocator;
        Native.fx_font_outline shape = default;
        try
        {
            Check(Native.fx_font_outline_of(Pointer, &a, glyph, &shape));
            bounds = Native.fx_font_outline_bounds(&shape);
            contours = (int)Native.fx_font_outline_contours(&shape);
            return new ReadOnlySpan<Command>(shape.commands, (int)shape.len).ToArray();
        }
        finally
        {
            Native.fx_font_outline_free(&shape, &a);
        }
    }

    private static Glyph Take(in Native.fx_font_rendered r, int channels)
    {
        var pixels = new ReadOnlySpan<byte>(r.pixels, (int)(r.width * r.height) * channels).ToArray();
        NativeMemory.Free(r.pixels);
        return new Glyph { Pixels = pixels, Width = r.width, Height = r.height, Left = r.left, Top = r.top, Advance = r.advance };
    }

    /// <summary>A glyph's coverage at scale (see ScaleFor).</summary>
    public Glyph Render(ushort glyph, float scale)
    {
        var a = Native.Allocator;
        Native.fx_font_rendered r;
        Check(Native.fx_font_render(Pointer, &a, glyph, scale, &r));
        return Take(r, 1);
    }

    [ThreadStatic] private static PngDecoder? decoding;

    [UnmanagedCallersOnly(CallConvs = [typeof(System.Runtime.CompilerServices.CallConvCdecl)])]
    private static int Decode(void* context, Native.fx_font_allocator* allocator, byte* png, nuint len, Native.fx_font_decoded* output)
    {
        try
        {
            var (pixels, width, height) = decoding!(new ReadOnlySpan<byte>(png, (int)len));
            byte* copy = (byte*)allocator->realloc(allocator->context, null, 0, (nuint)pixels.Length, 1);
            if (copy == null) return 1;
            pixels.CopyTo(new Span<byte>(copy, pixels.Length));
            *output = new Native.fx_font_decoded { pixels = copy, len = (nuint)pixels.Length, width = width, height = height };
            return 0;
        }
        catch
        {
            return 1;
        }
    }

    /// <summary>A glyph in colour (straight RGBA): COLR layers or paints, or
    /// a CBDT picture through decode. Null when it has no colour form.</summary>
    public Glyph? RenderColor(ushort glyph, float pixelsPerEm, uint foregroundRgba = 0x000000FF, PngDecoder? decode = null)
    {
        var a = Native.Allocator;
        byte* fg = stackalloc byte[4] { (byte)(foregroundRgba >> 24), (byte)(foregroundRgba >> 16), (byte)(foregroundRgba >> 8), (byte)foregroundRgba };
        Native.fx_font_rendered r;
        int found;
        var before = decoding;
        decoding = decode;
        try
        {
            Check(Native.fx_font_render_color(Pointer, &a, glyph, pixelsPerEm, fg, decode != null ? &Decode : null, null, &r, &found));
        }
        finally
        {
            decoding = before;
        }
        return found != 0 ? Take(r, 4) : null;
    }

    /// <summary>How wide text is at pixelsPerEm, each cluster in the first of
    /// faces that draws it (faces[0] the text's own), kerned within a font.</summary>
    public static float FallbackMeasure(Font[] faces, float pixelsPerEm, string text)
    {
        byte[] utf8 = Encoding.UTF8.GetBytes(text);
        void** handles = stackalloc void*[faces.Length];
        for (int k = 0; k < faces.Length; k++) handles[k] = faces[k].Pointer;
        float width;
        fixed (byte* p = utf8) Check(Native.fx_font_fallback_measure(handles, (nuint)faces.Length, pixelsPerEm, p, (nuint)utf8.Length, &width));
        return width;
    }

    /// <summary>Where the emoji cluster starting at byte start of UTF-8 ends.</summary>
    public static int ClusterEnd(ReadOnlySpan<byte> utf8, int start)
    {
        fixed (byte* p = utf8) return (int)Native.fx_font_cluster_end(p, (nuint)utf8.Length, (nuint)start);
    }

    public static int ClusterStart(ReadOnlySpan<byte> utf8, int end)
    {
        fixed (byte* p = utf8) return (int)Native.fx_font_cluster_start(p, (nuint)utf8.Length, (nuint)end);
    }

    public static bool WantsEmoji(ReadOnlySpan<byte> cluster)
    {
        fixed (byte* p = cluster) return Native.fx_font_wants_emoji(p, (nuint)cluster.Length) != 0;
    }
}
