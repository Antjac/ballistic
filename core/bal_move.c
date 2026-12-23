/* Ballistic - moving a tank.  See doc/PROTOCOL.md. */
#include "bal_core.h"

uint8_t bal_move(bal_game_t *g, int8_t dir)
{
    const uint8_t who = g->turn & 1u, x = g->tank_x[who], n = (uint8_t)(x + dir);
    const uint8_t lo = who ? 68u : 6u;
    if (!g->fuel[who] || n < lo || n > lo + 53u || g->ground[n] >= BAL_H ||
        g->ground[n] + BAL_CLIMB < g->ground[x])
        return 0;
    g->tank_x[who] = n;
    g->fuel[who]--;
    return 1;
}
