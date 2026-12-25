/* What tests/wii/wii_mapfast_test.c links with from the translation. */
#pragma once

#include "guest.h"

#if defined(MAPFAST_MUTATE)
extern int mapfast_mut;
#endif

/* The game's functions, behind their wraps. */
void f_101802e0(struct Guest *g);
void f_1017afe0(struct Guest *g);
void f_101690c0(struct Guest *g);
void f_10168a00(struct Guest *g);
void f_10169900(struct Guest *g);
void f_10167ae0(struct Guest *g);
void f_10168270(struct Guest *g);

/* What they call, which the test stands in for. */
void f_1017b0f0(struct Guest *g);
void f_1017c550(struct Guest *g);
void f_10191fc0(struct Guest *g);
void f_101d4330(struct Guest *g);
void f_10085050(struct Guest *g);
void f_10085080(struct Guest *g);
void f_1002c700(struct Guest *g);
void f_100c4900(struct Guest *g);
void f_1016ad00(struct Guest *g);
