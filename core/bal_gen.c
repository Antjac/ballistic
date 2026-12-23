/* Ballistic - a new game: the playfield of a seed.  See doc/PROTOCOL.md. */
#include "bal_core.h"

static void bal_pad(bal_game_t *g, uint8_t tx)
{
    const uint8_t y = g->ground[tx];
    for (uint8_t x = (uint8_t)(tx - 4u); x <= tx + 4u; x++)
        g->ground[x] = y;
}

void bal_new(bal_game_t *g, uint32_t seed)
{
    uint8_t h[9];
    uint32_t s = seed ? seed : 1u;

    g->seed = seed;
    for (uint8_t k = 0; k < 9u; k++) {
        s = bal_xorshift(s);
        h[k] = (uint8_t)(22u + s % 26u);
    }
    s = bal_xorshift(s);
    const uint8_t kind = (uint8_t)(s % 4u);
    for (uint8_t x = 0; x < BAL_W; x++) {
        const uint8_t k = x >> 4;
        uint8_t f = x & 15u;
        if (kind == BAL_CLIFFS) f = 0;
        if (kind == BAL_MESAS) f = f < 8u ? 0u : (uint8_t)(2u * (f - 8u));
        g->ground[x] = (kind == BAL_ISLANDS && x >= 54u && x < 74u) ? BAL_H
                     : (uint8_t)((h[k] * (16u - f) + h[k + 1u] * f) >> 4);
    }
    s = bal_xorshift(s);
    g->tank_x[0] = (uint8_t)(8u + s % 24u);
    s = bal_xorshift(s);
    g->tank_x[1] = (uint8_t)(119u - s % 24u);
    bal_pad(g, g->tank_x[0]);                  /* a flat pad under each tank */
    bal_pad(g, g->tank_x[1]);
    for (uint8_t i = 0; i < 2u; i++) {
        g->hp[i] = BAL_HP;
        g->fuel[i] = BAL_FUEL;
        for (uint8_t w = 1; w < BAL_WEAPONS; w++)
            g->ammo[i][w - 1u] = bal_weapons[w].ammo;
    }
    g->turn = 0;
    g->wind = bal_wind(seed, 0);
}
