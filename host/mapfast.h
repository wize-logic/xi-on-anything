/*
 * The map's box tests and line tests as native code:
 *  - map_box, map_tree: is a box outside the view, and the walk of the map's
 *    tree of boxes that draws what is not (PS2 VisibleCheck and
 *    VisibleCheck_Block).
 *  - map_ray and its four forms map_ray_face, map_ray_state, map_ray_near and
 *    map_ray_ground: a line against the triangles of the collision grid (PS2
 *    KO_LineCollision and the walk in _KO_CharaCollision).
 *
 * FFXI_MAPFAST=1 runs them. 2 also refuses what a line misses by its bounds,
 * as the PS2 does, and keeps the last answers (host/mapcol.inc).
 * FFXI_MAPFAST_DRY=1 runs both and compares, and the game keeps its own
 * result. Off by default.
 */
#pragma once

#include "guest.h"

/* At the start: reads the variables and sets the wraps when asked. */
void mapfast_setup(void);
/*
 * 0 the game's, 1 native, 2 with bounds and the last answers. Returns -1 when
 * this build has no wraps, -2 when the check holds it on. mapfast_get gives the
 * level it runs at, which is 1 when 2 cannot be had.
 */
int mapfast_set(int on);
int mapfast_get(void);
/* The dry check's calls so far, and those that differed. */
unsigned int mapfast_dry_calls(void);
unsigned int mapfast_dry_bad(void);
/* At each present: a [mapfast] line every 5 s while it is on. */
void mapfast_frame(void);

/* The translation's wrap slots this module uses. */
extern GuestFn rt_wrap_map_box;
extern const GuestFn rt_orig_map_box;
extern GuestFn rt_wrap_map_tree;
extern const GuestFn rt_orig_map_tree;
extern GuestFn rt_wrap_map_ray_face;
extern const GuestFn rt_orig_map_ray_face;
extern GuestFn rt_wrap_map_ray_state;
extern const GuestFn rt_orig_map_ray_state;
extern GuestFn rt_wrap_map_ray;
extern const GuestFn rt_orig_map_ray;
extern GuestFn rt_wrap_map_ray_near;
extern const GuestFn rt_orig_map_ray_near;
extern GuestFn rt_wrap_map_ray_ground;
extern const GuestFn rt_orig_map_ray_ground;
/* Runs as the game frees a heap block (host/ps2limits.inc uses it too). */
extern GuestFn rt_hook_heap_free;
