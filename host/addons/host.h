/*
 * The addon host's internals, shared by its C files. The rest of host64
 * uses addons.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "../svc/chat.h"
#include "../svc/cmd.h"
#include "../svc/events.h"
#include "../svc/keys.h"
#include "../svc/packets.h"
#include "../svc/xi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct lua_State lua_State;

/*
 * An addon's time in one kind of call (prof.c). Self time only, without
 * the addons it called into.
 */
typedef struct XiProfSlot {
	uint64_t calls, wall_ns, cpu_ns, max_ns;
} XiProfSlot;
/*
 * frame, present, postrender, packet_in, packet_out, text_in, text_out,
 * command, key, mouse, load, other (prof.c's names).
 */
#define XI_PROF_SLOTS 12

typedef struct Addon {
	char name[64];
	int kind;
	char dir[1024]; /* its folder, host path, trailing '/' */
	char file[1024]; /* its main .lua */
	lua_State *L;
	int hooks; /* registry ref to the table xi.lua returns */
	/* Faulted in native code. Its state is abandoned and never entered. */
	int dead;
	int unloading; /* asked to unload while an addon was running */
	/* An addon that keeps failing for 5 s is unloaded. */
	uint64_t err_since, err_last;
	char err_text[256];
	unsigned err_repeats;
	/*
	 * The events it has handlers for, set by xi.lua's events.on and off
	 * through native.listen. Other events are not raised to it.
	 * listen_all is set when there are more names than fit.
	 */
	char listen[24][24];
	unsigned nlisten, listen_all;
	/* Time in Lua per kind of call, since the last /addon prof reset. */
	XiProfSlot prof[XI_PROF_SLOTS];
	uint64_t prof_frame_ns; /* in the current frame */
	int heap_kb; /* its Lua heap after its last call */
} Addon;

/*
 * --addon-harness: no game is running. Chat lines go to stdout, commands
 * are routed directly, and there is no GPU.
 */
/* Opens a web page in the player's browser. Never from the harness. */
int xi_open_url(const char *url);

/* --- addresses Lua sees (core.c) ----------------------------------------- */

/*
 * A number Lua passed as an address. Below 2^32 it is a guest address.
 * Inside the guest window it is a host address. Returns 0 and sets *ok to
 * 0 for anything else.
 */
uint32_t xi_guest_addr(double v, int *ok);
/* The host address Lua sees for a guest address (0 stays 0). */
double xi_host_addr(uint32_t guest);

/* --- registry (core.c) ---------------------------------------------------- */

unsigned xi_addon_count(void);
Addon *xi_addon_at(unsigned i);
Addon *xi_addon_find(const char *name);
/*
 * kind -1 loads from the first folder (xi, ashita, windower) that has it.
 * Returns 1 on success. Errors go to chat.
 */
int xi_addon_load(const char *name, int kind);
/* Unload now, or as soon as no Lua is running. */
void xi_addon_unload(Addon *a);
void xi_addon_reload(Addon *a);
/*
 * Loads a built-in xi addon whose source is embedded from
 * host/addons/lua/<name>.lua.
 */
int xi_addon_load_builtin(const char *name);
/* The addon whose Lua is running on this thread (NULL outside Lua). */
Addon *xi_current(void);
/*
 * Records an addon's first handler for an event (on) or its last one
 * gone (off). xi_raise skips addons with no handler.
 */
void xi_listen(Addon *a, const char *name, int on);
/*
 * Reports an addon's Lua error. The first line goes to chat once, all of
 * it to the log.
 */
void xi_addon_error(Addon *a, const char *where, const char *msg);

/* --- events (core.c) ------------------------------------------------------ */

/* Raises a drawing event with no data (present, postrender). */
void xi_frame_draw(const char *name);
/* The Lua host's side of the event bus (svc/events.h): one kind, or -1. */
void xi_lua_raise(struct xi_event *e, int kind);
int xi_lua_listens(const char *name);

/* --- profile (prof.c) ----------------------------------------------------- */

/*
 * Times one call into an addon's Lua: begin before it, end after. where
 * is the event's name, "frame", "load" and so on. Calls nest, as with a
 * command from an addon. Each addon is charged its own time only.
 */
typedef struct XiProfMark {
	uint64_t wall, cpu;
	int heap_kb;
	int active;
} XiProfMark;
int xi_prof_active(void);
void xi_prof_begin(XiProfMark *m, Addon *a);
void xi_prof_end(const XiProfMark *m, Addon *a, const char *where);
/*
 * Sets the event being raised, for the slow-call log. Returns the one
 * before, for a raise inside a raise.
 */
const struct xi_event *xi_prof_event(const struct xi_event *e);
/*
 * Call at the start of every frame. Logs a frame that came late and the
 * addons' share of the wait.
 */
void xi_prof_frame(void);
/* Call at the end of the addon host's frame (addons_frame). */
void xi_prof_frame_end(void);
/* /addon prof [on | off | reset | slow <ms> | <name>] */
void xi_prof_command(char w[][256], int n);
int xi_any_imgui_listener(void);

/* --- frame rate (core.c) ------------------------------------------------- */

/*
 * An addon is about to write n bytes at addr through xi.memory. If they
 * cover the game's frame-rate divisor, host64 takes the new value as the
 * addon's frame rate (AddonsSetup.fps_request). Otherwise host64 would put
 * its own back the next frame.
 */
void xi_fps_write(uint32_t addr, const uint8_t *bytes, uint32_t n);
/*
 * Windower's "//config" FrameRateDivisor: the divisor asked for, or -1 for
 * the player's own.
 */
void xi_fps_request(int divisor);

/*
 * Config > Addons' list (manage.c). Loads the switched-on addons on the
 * first frame, then follows the page's switches.
 */
void xi_manage_frame(void);
/* The addon host's own commands (addon_cmd.c), added to svc/cmd.h. */
void xi_addon_commands_init(void);

/* --- the overlay (gui.cpp) ------------------------------------------------ */

void xi_gui_init(void);
/* Call between the addons' frame events and the frame going out. */
void xi_gui_begin(uint32_t w, uint32_t h);
void xi_gui_end(void);
/* The Gamepad window (F12, host/modern.c), inside the overlay's frame. */
void xi_gui_gamepad(void);
void xi_gui_mods(void);
int xi_gui_in_frame(void);
/*
 * Call around one addon's drawing event. Whatever it leaves open in ImGui
 * is closed and logged.
 */
void xi_gui_addon_begin(void);
void xi_gui_addon_end(Addon *a);
/* Input. Returns 1 when the overlay takes it, so the game must not see it. */
int xi_gui_mouse(int msg, int x, int y, int delta);
int xi_gui_key(uint32_t vk, int down, uint32_t scancode);
int xi_gui_text(const char *utf8);
/* A texture from w x h pixels of RGBA (or BGRA), for ImGui; 0 on failure. */
uint32_t xi_gui_texture_memory(const uint8_t *data, size_t n, int w, int h,
			       int bgra, int *ow, int *oh);
/* The game's window gaining (1) or losing (0) focus, or the mouse leaving. */
void xi_gui_focus(int on);
void xi_gui_mouse_leave(void);
int xi_gui_wants_keyboard(void);
int xi_gui_wants_mouse(void);
/*
 * Frees the objects an addon owns (text objects, primitives, textures)
 * when it unloads.
 */
void xi_gui_free_owned(Addon *a);
/*
 * The addons are gone (addons_shutdown), so the overlay draws nothing
 * more. What it drew last frame (text objects, Direct3D draws, ImGui)
 * points at freed textures, which would draw white.
 */
void xi_gui_stop(void);

/* --- Lua (lua_xi.c) ------------------------------------------------------- */

/* Pushes the native xi table for an addon's state. */
void xi_lua_open(lua_State *L, Addon *a);
/*
 * An embedded Lua source, from generated/addons_lua.c (built from
 * host/addons/lua/).
 */
const char *xi_embedded(const char *name, size_t *size);

#ifdef __cplusplus
}
#endif
