/* What the mods draw with. See ui.hpp. */
#include <stdlib.h>
#include <string.h>

#include <unordered_map>

#include <SDL3/SDL.h>

#include "../svc/draw.h"
#include "../svc/game.h"
#include "host.h"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"

ImFont *mod_font(int bold)
{
	static ImFont *fonts[2];
	ImFont **f = &fonts[bold ? 1 : 0];

	if (!*f) {
		size_t n = 0;
		const char *ttf = xi_embedded(
			bold ? "font/Inter-Bold" : "font/Inter-Regular", &n);
		ImFontConfig cfg;

		cfg.FontDataOwnedByAtlas = false;
		*f = ttf ? ImGui::GetIO().Fonts->AddFontFromMemoryTTF(
				   (void *)ttf, (int)n, 16.0f, &cfg) :
			   ImGui::GetFont();
	}
	return *f;
}

/* The launchers' place, as actions.cpp lays them out, in points. */
static const float LAUNCH_MARGIN_X = 12, LAUNCH_MARGIN_Y = 14, LAUNCH_H = 44,
		   LAUNCH_GAP = 4, SIDE_KEY = 44, SIDE_GAP = 6;
enum { LAUNCH_ROWS = 3 };

ImVec2 mod_side_key(float w, float h, int slot)
{
	float pt = mod_points(w);
	float right = w - LAUNCH_MARGIN_X * pt;
	float top = h - LAUNCH_MARGIN_Y * pt - LAUNCH_ROWS * LAUNCH_H * pt -
		    (LAUNCH_ROWS - 1) * LAUNCH_GAP * pt;
	int below = MOD_SIDE_COUNT - slot;

	return ImVec2(right - SIDE_KEY * pt,
		      top - below * (SIDE_KEY + SIDE_GAP) * pt);
}

float mod_points(float w)
{
	return draw_points((uint32_t)w);
}

void mod_text(ImDrawList *dl, bool bold, float size, ImVec2 at, float w,
	      ImU32 col, const char *t, bool centre)
{
	ImFont *f = mod_font(bold);
	ImVec2 sz = f->CalcTextSizeA(size, FLT_MAX, 0, t);

	if (sz.x > w && sz.x > 0) {
		size = SDL_max(size * w / sz.x, size * 0.75f);
		sz = f->CalcTextSizeA(size, FLT_MAX, 0, t);
	}
	if (centre && sz.x < w)
		at.x += (w - sz.x) / 2;
	ImVec4 clip(at.x, at.y, at.x + w, at.y + sz.y + 2);
	dl->AddText(f, size, at, col, t, NULL, 0, &clip);
}

/* player_t and statusiconsentry_t (host/addons/game_fields.inc) */
enum : uint32_t {
	PL_STATUS_ICONS = 0x2cc, /* i16[32], with the timers below */
	PL_STATUS_TIMERS = 0x30c, /* u32[32], 1/60 s on the game clock */
	PL_BUFFS = 0x3f8, /* i16[32], what the game's buff window shows */
	PL_LOADED = 0x1ec, /* bit 0x10: the timers are valid */
	SI_SIZE = 0x30,
};

static int buffs_self(int16_t out[32], int secs[32])
{
	uint32_t pl = xi_game_player();
	double now;
	int n = 0;

	if (!pl)
		return 0;
	now = xi_game_rd8(pl + PL_LOADED) & 0x10 ? mods_game_seconds() : -1;
	for (int i = 0; i < 32; ++i) {
		int16_t id = (int16_t)xi_game_rd16(pl + PL_BUFFS + 2 * i);
		uint32_t t;

		if (id <= 0)
			continue;
		secs[n] = -1;
		if (now >= 0 &&
		    (int16_t)xi_game_rd16(pl + PL_STATUS_ICONS + 2 * i) == id) {
			t = xi_game_rd32(pl + PL_STATUS_TIMERS + 4 * i);
			if (t != 0x7fffffffu)
				secs[n] =
					(int)(((double)t - now * 60 + 59) / 60);
		}
		out[n++] = id;
	}
	return n;
}

int mod_buffs(int self, uint32_t server_id, int16_t out[32], int secs[32])
{
	uint32_t t = xi_game_party_icons();
	int16_t ids[32];
	int n = 0;

	if (self)
		return buffs_self(out, secs);
	if (!t || !server_id)
		return 0;
	/* matched by server id, as the game does, not by slot */
	for (uint32_t e = 0; e < 5; ++e) {
		if (xi_game_rd32(t + e * SI_SIZE) != server_id)
			continue;
		if (!xi_game_party_member_icons(e, ids))
			return 0;
		for (int i = 0; i < 32; ++i)
			if (ids[i] != 0xff) {
				secs[n] = -1;
				out[n++] = ids[i];
			}
		return n;
	}
	return 0;
}

/* An icon as a texture; 1 if it failed, so it is not tried again. */
static uint32_t icon_texture(int ok, ResIcon *ic)
{
	uint8_t *rgba = ok ? res_icon_rgba(ic) : NULL;
	int h = ic->height < 0 ? -ic->height : ic->height;
	uint32_t t = rgba ? xi_gui_texture_memory(rgba,
						  (size_t)ic->width * h * 4,
						  ic->width, h, 0, NULL, NULL) :
			    0;

	free(rgba);
	res_icon_free(ic);
	return t ? t : 1;
}

ImTextureID mod_status_icon(int id)
{
	/* textures by id; 1 marks one that failed to load */
	static uint32_t tex[1024];
	uint32_t *t;

	if (id <= 0 || id >= 1024)
		return 0;
	t = &tex[id];
	if (!*t) {
		ResIcon ic;

		memset(&ic, 0, sizeof(ic));
		*t = icon_texture(res_status_icon((uint32_t)id, &ic), &ic);
	}
	return *t > 1 ? (ImTextureID)(uintptr_t)*t : 0;
}

ImTextureID mod_item_icon(uint32_t id)
{
	/* item ids go up to 0xffff */
	static std::unordered_map<uint32_t, uint32_t> tex;

	if (!id || id >= 0xffff)
		return 0;
	uint32_t &t = tex[id];
	if (!t) {
		ResIcon ic;

		memset(&ic, 0, sizeof(ic));
		t = icon_texture(res_item_icon(id, &ic), &ic);
	}
	return t > 1 ? (ImTextureID)(uintptr_t)t : 0;
}
