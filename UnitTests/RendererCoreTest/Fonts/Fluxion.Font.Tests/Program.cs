// SPDX-License-Identifier: MIT OR Apache-2.0
// The C# binding against the font the C, Zig and C3 tests open, with the
// same pixels pinned. Run with `zig build test-managed`.
using System.Text;
using Fluxion.RendererCore.Fonts;

static class Program
{
    static int checks;

    static void Check(bool condition, string what)
    {
        checks++;
        if (!condition) throw new Exception("check failed: " + what);
    }

    static void Expect(FontStatus status, Action action, string what)
    {
        try { action(); }
        catch (FontException e)
        {
            Check(e.Status == status, $"{what}: {e.Status} != {status}");
            return;
        }
        throw new Exception($"expected {status}: {what}");
    }

    static uint Fnv(byte[] bytes)
    {
        uint h = 2166136261;
        foreach (byte b in bytes) h = (h ^ b) * 16777619;
        return h;
    }

    // Two glyphs over a 1000-unit em: A is a quadratic arch with a square
    // hole, B is A again as a composite, halved and moved; B after A kerns
    // by -70.
    static readonly byte[] Fixture = Convert.FromHexString("000100000008000000000000636d6170000000000000008c0000002c676c796600000000000000b8000000486865616400000000000001000000003668686561000000000000013800000024686d7478000000000000015c0000000c6b65726e0000000000000168000000186c6f63610000000000000180000000086d61787000000000000001880000000600000001000300010000000c00040020000000040004000100000042ffff00000041ffffffc00001000000000002006400000384038400020006000001000101010101006401900190fe0c000000c8000000000384fc7c006400c80000ff3800ffff0064ffec01f401ae000b00010032ffec20000001000000010000000000005f0f3cf5000003e8000000000000000000000000000000000000ffec03e80384000000080002000000000000000100000320ff38005a03e800000000000000010000000000000000000000000000000301f4000003e800640258003200000001000000140001000100060000000000010002ffba00000000001a00240000500000030000");

    static int Main()
    {
        Check(Font.AbiVersion == 1, "abi");
        Check(Font.StatusName(FontStatus.MissingTable) == "missing table", "status name");

        using (var font = new Font(Fixture))
        {
            Check(font.GlyphCount == 3, "glyph count");
            Check(font.Handle != 0, "handle for another library's C API");
            Check(font.GlyphFor('A') == 1 && font.GlyphFor('B') == 2 && font.GlyphFor('C') == 0, "cmap");
            Check(!font.IsPostScript, "TrueType");
            Check(font.Advance(2) == 600, "advance");
            Check(font.Kern(1, 2) == -70 && font.Kern(2, 1) == 0, "kern");
            Check(font.ScaleFor(20) == 0.02f, "scale");
            Check(font.LineHeight(0.02f) == 1090 * 0.02f, "line height");
            Check(font.Measure(1, "AB") == 1530, "measure");

            var a = font.Render(1, 0.05f);
            Check(a.Advance == 50 && a.Width == 40 && a.Height == 45 && a.Left == 5 && a.Top == 45, "A placed");
            Check(Fnv(a.Pixels) == 0x24db4a53, "A's pixels");
            var b = font.Render(2, 0.05f);
            Check(b.Advance == 30 && b.Width == 20 && b.Height == 23 && b.Left == 5 && b.Top == 22, "B placed");
            Check(Fnv(b.Pixels) == 0x269bad41, "B's pixels");

            var shape = font.OutlineOf(2, out var box, out int contours);
            Check(contours == 2 && shape[0].Kind == CommandKind.Move, "contours");
            Check(box.MinX == 100 && box.MinY == -20 && box.MaxX == 500 && box.MaxY == 430, "bounds");
            Check(font.RenderColor(1, 32) == null, "no colour form");
            Check(Font.FallbackMeasure([font], 1000, "AB") == 1530, "fallback measure");
        }

        Expect(FontStatus.OutOfBounds, () => new Font(Fixture[..100]), "cut short");
        Expect(FontStatus.NotAFont, () => new Font(Fixture[1..]), "not a font");
        Check(Font.CollectionCount(Fixture) == 1, "one member");

        byte[] family = Encoding.UTF8.GetBytes("\U0001F468‍\U0001F469x");
        Check(Font.ClusterEnd(family, 0) == 11 && Font.ClusterStart(family, 11) == 0, "a family is one cluster");
        Check(Font.WantsEmoji(family.AsSpan(0, 11)), "and wants emoji");

        Console.WriteLine($"fluxion font C# tests passed ({checks} checks)");
        return 0;
    }
}
