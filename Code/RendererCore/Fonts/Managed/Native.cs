// SPDX-License-Identifier: MIT OR Apache-2.0
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace Fluxion.RendererCore.Fonts;

/// <summary>../fluxion_font.h, the parts the binding uses. A font itself is
/// opaque here: fx_font_size() bytes of native memory.</summary>
internal static unsafe partial class Native
{
    private const string Lib = "fluxion_font";

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_font_allocator
    {
        internal delegate* unmanaged[Cdecl]<void*, void*, nuint, nuint, nuint, void*> realloc;
        internal void* context;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_font_outline
    {
        internal Command* commands;
        internal nuint len;
        internal nuint capacity;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_font_rendered
    {
        internal byte* pixels;
        internal uint width, height;
        internal int left, top;
        internal float advance;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct fx_font_decoded
    {
        internal byte* pixels;
        internal nuint len;
        internal uint width, height;
    }

    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial uint fx_font_abi_version();
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial byte* fx_font_status_name(int status);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial nuint fx_font_size();
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_init_member(void* font, byte* bytes, nuint len, uint index);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_collection_count(byte* bytes, nuint len, uint* count);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_is_postscript(void* font);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial ushort fx_font_glyph_count(void* font);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial ushort fx_font_glyph_for(void* font, uint codepoint);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial float fx_font_scale_for(void* font, float pixelsPerEm);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_advance(void* font, ushort glyph, ushort* advance);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_kern(void* font, ushort left, ushort right, short* value);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial float fx_font_ascent(void* font, float scale);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial float fx_font_descent(void* font, float scale);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial float fx_font_line_height(void* font, float scale);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_measure(void* font, float scale, byte* text, nuint len, float* width);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_outline_of(void* font, fx_font_allocator* allocator, ushort glyph, fx_font_outline* outline);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial void fx_font_outline_free(fx_font_outline* outline, fx_font_allocator* allocator);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial Bounds fx_font_outline_bounds(fx_font_outline* outline);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial nuint fx_font_outline_contours(fx_font_outline* outline);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_render(void* font, fx_font_allocator* allocator, ushort glyph, float scale, fx_font_rendered* rendered);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_has_color(void* font, ushort glyph);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_render_color(void* font, fx_font_allocator* allocator, ushort glyph, float pixelsPerEm, byte* foreground, delegate* unmanaged[Cdecl]<void*, fx_font_allocator*, byte*, nuint, fx_font_decoded*, int> decode, void* context, fx_font_rendered* colored, int* found);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_fallback_measure(void** faces, nuint count, float pixelsPerEm, byte* text, nuint len, float* width);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial nuint fx_font_cluster_end(byte* text, nuint len, nuint start);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial nuint fx_font_cluster_start(byte* text, nuint len, nuint end);
    [LibraryImport(Lib)][UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])] internal static partial int fx_font_wants_emoji(byte* cluster, nuint len);

    /// <summary>The native heap, as the core asks for memory.</summary>
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static void* Heap(void* context, void* memory, nuint oldSize, nuint newSize, nuint align)
    {
        if (newSize == 0)
        {
            NativeMemory.Free(memory);
            return null;
        }
        return NativeMemory.Realloc(memory, newSize);
    }

    internal static fx_font_allocator Allocator => new() { realloc = &Heap, context = null };
}
