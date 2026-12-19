// SPDX-License-Identifier: MIT OR Apache-2.0
// The C3 module against the font the C, Zig and C# tests open, with the
// same pixels pinned. Run with `zig build test-c3 -Dc3c=<path to c3c>`.
module fluxion::renderercore::font::tests;
import fluxion::renderercore::font;
import std::core::test;

// Two glyphs over a 1000-unit em: A is a quadratic arch with a square hole,
// B is A again as a composite, halved and moved; B after A kerns by -70.
const char[*] FIXTURE = x"000100000008000000000000636d6170000000000000008c0000002c676c796600000000000000b8000000486865616400000000000001000000003668686561000000000000013800000024686d7478000000000000015c0000000c6b65726e0000000000000168000000186c6f63610000000000000180000000086d61787000000000000001880000000600000001000300010000000c00040020000000040004000100000042ffff00000041ffffffc00001000000000002006400000384038400020006000001000101010101006401900190fe0c000000c8000000000384fc7c006400c80000ff3800ffff0064ffec01f401ae000b00010032ffec20000001000000010000000000005f0f3cf5000003e8000000000000000000000000000000000000ffec03e80384000000080002000000000000000100000320ff38005a03e800000000000000010000000000000000000000000000000301f4000003e800640258003200000001000000140001000100060000000000010002ffba00000000001a00240000500000030000";

fn uint fnv(char[] bytes)
{
	uint h = 2166136261;
	foreach (b : bytes) h = (h ^ b) * 16777619;
	return h;
}

fn void opens_and_measures() @test
{
	font::Font face = font::open(&FIXTURE)!!;
	defer face.free();
	assert(face.glyph_count() == 3);
	assert(face.glyph_for('A') == 1 && face.glyph_for('B') == 2 && face.glyph_for('C') == font::NOTDEF);
	assert(face.advance(2)!! == 600);
	assert(face.kern(1, 2)!! == -70);
	assert(face.kern(2, 1)!! == 0);
	assert(face.scale_for(20) == 0.02f);
	assert(face.line_height(0.02f) == 1090 * 0.02f);
	assert(face.measure(1, "AB")!! == 1530);
}

fn void draws_the_pixels_every_binding_draws() @test
{
	font::Font face = font::open(&FIXTURE)!!;
	defer face.free();
	font::Rendered a = face.render(1, 0.05f)!!;
	defer a.free();
	assert(a.advance == 50 && a.width == 40 && a.height == 45 && a.left == 5 && a.top == 45);
	assert(fnv(a.coverage()) == 0x24db4a53);
	font::Rendered b = face.render(2, 0.05f)!!;
	defer b.free();
	assert(b.advance == 30 && b.width == 20 && b.height == 23 && b.left == 5 && b.top == 22);
	assert(fnv(b.coverage()) == 0x269bad41);

	font::Outline shape;
	defer shape.free();
	face.outline_of(2, &shape)!!;
	assert(shape.contours() == 2);
	font::Bounds box = shape.bounds();
	assert(box.min_x == 100 && box.min_y == -20 && box.max_x == 500 && box.max_y == 430);
}

fn void refuses_what_is_wrong() @test
{
	test::@error(font::open(FIXTURE[:100]), font::OUT_OF_BOUNDS);
	test::@error(font::open(FIXTURE[1..]), font::NOT_A_FONT);
	assert(font::collection_count(&FIXTURE)!! == 1);
	String family = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9x";
	assert(font::cluster_end(family, 0) == 11);
	assert(font::cluster_start(family, 11) == 0);
	assert(font::wants_emoji(family[:11]));
}
