/* mkfont FONT.ttf PIXELS NAME: renders ASCII (32-126) of a TrueType font
 * into a C header Startup draws its text with: one bit per pixel, as the
 * font's own hinting gives it at that size (no smoothing, like a 1999 Mac).
 * Run at build time; Startup itself never reads a font file. */
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdio.h>
#include <stdlib.h>

int
main(int argc, char *argv[])
{
	FT_Library lib;
	FT_Face face;
	int px, c, x, y;

	if (argc != 4) {
		fprintf(stderr, "usage: mkfont FONT.ttf PIXELS NAME\n");
		return 2;
	}
	px = atoi(argv[2]);
	if (FT_Init_FreeType(&lib) || FT_New_Face(lib, argv[1], 0, &face) ||
	    FT_Set_Pixel_Sizes(face, 0, px)) {
		fprintf(stderr, "mkfont: can't load %s\n", argv[1]);
		return 1;
	}
	printf("/* %s at %dpx, made by mkfont from %s */\n", argv[3], px, argv[1]);
	printf("#define %s_ASCENT %ld\n", argv[3], face->size->metrics.ascender >> 6);
	printf("#define %s_HEIGHT %ld\n", argv[3], face->size->metrics.height >> 6);
	printf("static const struct glyph %s_glyphs[95] = {\n", argv[3]);
	for (c = 32; c < 127; c++) {
		FT_GlyphSlot g;
		int w, h, pitch;
		if (FT_Load_Char(face, c, FT_LOAD_RENDER | FT_LOAD_TARGET_MONO | FT_LOAD_MONOCHROME)) {
			printf("\t{0, 0, 0, 0, %d, {0}},\n", px / 3);
			continue;
		}
		g = face->glyph;
		w = g->bitmap.width;
		h = g->bitmap.rows;
		pitch = g->bitmap.pitch;
		if (w > 32 || h > 48) {
			fprintf(stderr, "mkfont: glyph %d too big (%dx%d)\n", c, w, h);
			return 1;
		}
		printf("\t{%d, %d, %d, %d, %ld, {", w, h, g->bitmap_left, g->bitmap_top,
		       g->advance.x >> 6);
		/* each row as one 32-bit word, leftmost pixel in the top bit */
		for (y = 0; y < h; y++) {
			unsigned long row = 0;
			for (x = 0; x < w; x++)
				if (g->bitmap.buffer[y * pitch + x / 8] & (0x80 >> (x % 8)))
					row |= 1UL << (31 - x);
			printf("0x%08lx%s", row, y + 1 < h ? "," : "");
		}
		printf("}}, /* '%c' */\n", c == '\\' ? '/' : c);
	}
	printf("};\n");
	return 0;
}
