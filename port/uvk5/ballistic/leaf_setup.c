/* Ballistic, leaf: a new match, and the bot. */
#include "ballistic.h"
#include "bal_gen.c"

SHARED void setup_match(void)
{
    LEAF_CHECK(LEAF_SETUP);
    if (g.todo == DO_NEXT) {
        /* The same players again, one session further.  They swap sides, so
         * that the other one shoots first; with two players here, player 1
         * stays on the left. */
        g.session++;
        if (g.mode != MODE_LOCAL) g.me ^= 1u;
    }
    g.asked = g.desync = false;
    bal_new(g.gm, g.seed);
    g.angle[0] = 45; g.angle[1] = 135;
    g.power[0] = g.power[1] = 60;
    g.dots[0] = g.dots[1] = 0;
}

/* Fire a trial shell; how far from the target it lands, in columns. */
static uint16_t try_shot(uint8_t angle, uint8_t power)
{
    bal_shot_t s;
    uint8_t r;
    const uint8_t who = shooter();
    bal_fire(g.gm, &s, angle, power, BAL_SHELL, 0);
    while ((r = bal_step(g.gm, &s)) == BAL_FLYING) {}
    if (r == BAL_LOST) return 999;
    const int32_t x = s.x >> 8;
    int32_t miss = x - g.gm->tank_x[who ^ 1u], own = x - g.gm->tank_x[who];
    if (miss < 0) miss = -miss;
    if (own < 0) own = -own;
    return (uint16_t)(own < 14 ? 500 - own : miss);        /* not on itself */
}

/* The bot thinks one angle per call, to keep the keys alive: 26 angles, a
 * finer search of the power, then the mistakes of its level. */
SHARED bool setup_bot(void)
{
    LEAF_CHECK(LEAF_SETUP);
    const uint8_t who = shooter(), step = g.bot_step++;
    uint8_t a, lo = 20, hi = 100, by = 4;
    if (!step) g.bot_best = 0xFFFFu;
    if (step < 26u) {
        a = (uint8_t)(10u + 3u * step);
        if (g.gm->tank_x[who] > g.gm->tank_x[who ^ 1u]) a = (uint8_t)(180u - a);
    } else if (step == 26u) {
        a = g.bot_a;
        lo = (uint8_t)(g.bot_p - 3u);
        hi = g.bot_p < 97u ? (uint8_t)(g.bot_p + 3u) : 100u;
        by = 1;
    } else if (step < 100u) {
        return false;                                  /* about a second */
    } else {
        static const uint8_t spread[3] = { 15, 7, 3 }; /* odd: 7, 3, 1 */
        const uint32_t r = A->rand32();
        const uint8_t n = spread[g.level], w = 1u + ((r >> 24) & 3u);
        int32_t p = g.bot_p + (int32_t)((r & 255u) % n) - (n >> 1);
        int32_t t = g.bot_a + (int32_t)(((r >> 8) & 255u) % n) - (n >> 1);
        g.power[who] = (uint8_t)(p > 100 ? 100 : p);
        g.angle[who] = (uint8_t)t;
        /* A special weapon now and then, when the shot looks good. */
        if (g.level && g.bot_best < 3u && w < BAL_WEAPONS && g.gm->ammo[who][w - 1u])
            g.weapon = w;
        return true;
    }
    for (uint8_t p = lo; p <= hi; p = (uint8_t)(p + by)) {
        const uint16_t d = try_shot(a, p);
        if (d < g.bot_best) { g.bot_best = d; g.bot_a = a; g.bot_p = p; }
    }
    return false;
}
