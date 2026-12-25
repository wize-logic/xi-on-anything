/*
 * Chinese, Japanese and Korean glyphs for the addons' text (cjk.cpp).
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Whether c is a character the CJK fonts stand in for. */
int xi_cjk_char(uint32_t c);
/*
 * The i-th CJK font, best first for the player's language. Read from disk on
 * its first use and kept. index is the font's place in a .ttc file.
 * Returns 0 past the last. data is NULL when the file can't be read.
 */
int xi_cjk_font(int i, const uint8_t **data, int *index);

#ifdef __cplusplus
}

struct ImFontAtlas;

/* Gives every font in the atlas the CJK glyphs it lacks. */
void xi_cjk_attach(ImFontAtlas *atlas);
/* A font file's ascent to descent, over its em (gui.cpp). */
float xi_font_em_factor(const char *path);
#endif
