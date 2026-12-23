/* One instance of the real app for the host simulator: included by app_a.c
 * and app_b.c with SIM_ID set to a or b.  Everything in ballistic_app.c is
 * static except app_main (renamed here) and the core functions, which are
 * pure and identical in both copies (linked with --allow-multiple-definition).
 */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* app_api.h checks its layout for a 32-bit target: skip those checks on a
 * 64-bit host (the mock fills the table by field name, so layout is moot). */
#define _Static_assert(...) struct sim_no_static_assert
#include "app_api.h"
#undef _Static_assert

#define SIM_CAT_(a, b) a##b
#define SIM_CAT(a, b) SIM_CAT_(a, b)
#define app_main SIM_CAT(app_main_, SIM_ID)
#define APP_TAG "BALsim"          /* build.sh passes "BAL" + version */
#define BAL_UNITY                 /* root and leaves in one unit, all static */
#include <stdio.h>
#include <stdlib.h>
/* On the radio, calling a leaf that is not in the window runs other code. */
static uint8_t sim_leaf = 0xFFu;
static bool sim_leaf_load(uint8_t id) { sim_leaf = id; return id < 7u; }
static void sim_leaf_check(uint8_t id)
{
    if (sim_leaf != id) { fprintf(stderr, "leaf %u called, %u loaded\n", id, sim_leaf); exit(2); }
}
#include "ballistic_app.c"
#include "leaf_menu.c"
#undef INVITE_MS
#include "leaf_game.c"
#include "leaf_setup.c"
#include "leaf_hist.c"
#include "leaf_turn.c"
#include "leaf_link.c"
#include "leaf_aim.c"
#undef app_main

#include "sim.h"

_Static_assert((int)ST_AIM == (int)SIM_ST_AIM && (int)ST_OVER == (int)SIM_ST_OVER &&
               (int)ST_BOOM == (int)SIM_ST_BOOM && (int)ST_SEARCH == (int)SIM_ST_SEARCH &&
               (int)ST_HISTORY == (int)SIM_ST_HISTORY,
               "sim.h state mirror out of date");

/* A fresh launch: the loader hands the app a zeroed .bss. */
void SIM_CAT(sim_reset_, SIM_ID)(void) { memset(&g, 0, sizeof g); sim_leaf = 0xFFu; }
bool SIM_CAT(sim_load_, SIM_ID)(uint8_t id) { return sim_leaf_load(id); }

void SIM_CAT(sim_view_, SIM_ID)(sim_view_t *v)
{
    v->state = g.state;
    v->mode = g.mode;
    v->me = g.me;
    v->msg = g.msg;
    v->tries = g.tries;
    v->invited = g.invited;
    v->lost = g.lost;
    v->desync = g.desync;
    v->pending = g.pending;
    v->radio = g.radio;
    v->asked = g.asked;
    v->bye = false;
    v->no_player = g.msg == MSG_NO_PLAYER;
    v->game_valid = g.state > ST_JOINING && g.gm;
    if (v->game_valid) {
        v->game = *g.gm;
        v->shooter = shooter();
        v->angle = g.angle[v->shooter];
        v->power = g.power[v->shooter];
        v->weapon = g.weapon;
        v->bye = g.state == ST_OVER && bal_winner(g.gm) == BAL_NONE;
    }
}
