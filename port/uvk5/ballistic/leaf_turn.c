/* Ballistic, leaf: a shot leaves, explodes, the turn or the match ends. */
#include "ballistic.h"
#include "bal_turn.c"

#define ROLL_MS 20u     /* per column of the other tank's drive, plus the drawing */

/* Notes in a row: Hz / 8, up to a 0. */
static void play(const uint8_t *n, uint8_t ms)
{
    while (*n) {
        tone((uint16_t)(*n++ * 8u));
        if (g.sound) A->delay_ms(ms);
    }
    tone(0);
}

/* The next turn, or the end of the match. */
SHARED void turn_begin(void)
{
    static const uint8_t start[] = { 65, 65, 98, 131, 0 }, ours[] = { 110, 147, 0 },
        win[] = { 65, 82, 98, 131, 98, 131, 131, 0 }, lose[] = { 98, 92, 87, 82, 65, 49, 49, 0 };
    LEAF_CHECK(LEAF_TURN);
    const uint8_t w = bal_winner(g.gm);
    g.weapon = 0;
    g.ping_at = later(PING_MS);
    if (w == BAL_NONE) {
        g.bot_step = 0;
        if (!g.gm->turn) play(start, 80);
        else if (g.mode != MODE_LOCAL && shooter() == g.me) play(ours, 60);
        g.state = (g.mode == MODE_LOCAL || shooter() == g.me) ? ST_AIM : ST_REMOTE;
        return;
    }
    g.state = ST_OVER;
    const bool won = w == g.me;          /* player 1, with two players here */
    g.wins[w == BAL_DRAW ? 2u : !won]++;
    if (g.mode != MODE_LOCAL) {
        copy(g.rec.call, g.peer, BAL_CALL_LEN);
        g.rec.result = w == BAL_DRAW ? 2u : won;
        g.rec.turns = g.gm->turn;
        g.nrec = 1;
        A->rec_log(APP_LOG_FLUSH, 0, NULL);
    }
    play(won || g.mode == MODE_LOCAL ? win : lose, 90);
}

/* Shell number g.shell of the shot leaves the barrel. */
static void launch(void)
{
    const uint8_t who = shooter();
    bal_fire(g.gm, &g.shot, g.angle[who], g.power[who], g.fired, g.shell);
    static const uint8_t bang[] = { 200, 60, 120, 30, 50, 15, 0 };
    play(bang, 12);
    g.state = ST_FLY;
}

/* The shooter's g.angle, g.power and g.weapon.  Its tank has moved already,
 * except in a replay: it first drives to g.goal, one column per call and per
 * screen drawn, without a sound (the modem must hear a repeated SHOT). */
SHARED void turn_fire(void)
{
    LEAF_CHECK(LEAF_TURN);
    const uint8_t who = shooter();
    const bool replay = g.todo == DO_REPLAY;
    if (replay) {
        uint8_t *x = &g.gm->tank_x[who];
        if (g.state != ST_REMOTE) {      /* either player left meanwhile */
            g.todo = DO_NOTHING;
            return;
        }
        if (*x != g.goal) {
            *x += *x < g.goal ? 1 : -1;
            A->delay_ms(ROLL_MS);
            g.dirty = true;
            return;
        }
    }
    g.todo = DO_NOTHING;
    const uint16_t h = bal_hash(g.gm);
    if (replay) {
        if (h != g.hash) g.desync = true;
    } else if (!offline()) {
        const uint8_t p[8] = { g.gm->turn, g.angle[who], g.power[who], (uint8_t)h,
                               (uint8_t)(h >> 8), g.weapon, g.gm->tank_x[who],
                               g.gm->fuel[who] };
        send(BAL_T_SHOT, p, sizeof p, true);
    }
    g.fired = bal_load(g.gm, g.weapon);
    g.shell = 0;
    g.dots[who] = 0;
    launch();
}

SHARED void turn_landed(void)
{
    LEAF_CHECK(LEAF_TURN);
    if (g.state == ST_BOOM) {
        static const uint8_t hit[] = { 220, 150, 220, 150, 0 };
        const uint8_t hp = g.gm->hp[0] + g.gm->hp[1];
        bal_explode(g.gm, g.shot.x >> 8, g.shot.y >> 8, g.fired);
        if ((uint8_t)(g.gm->hp[0] + g.gm->hp[1]) != hp) play(hit, 35);
    }
    if (++g.shell < bal_weapons[g.fired].shells) {
        launch();
        return;
    }
    bal_end_turn(g.gm);
    turn_begin();
}
