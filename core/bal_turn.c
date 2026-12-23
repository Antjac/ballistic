/* Ballistic - ammunition, explosions, end of a turn, state fingerprint.
 * See doc/PROTOCOL.md. */
#include "bal_core.h"
#include <stddef.h>

_Static_assert(offsetof(bal_game_t, hp) == offsetof(bal_game_t, tank_x) + 2 &&
               offsetof(bal_game_t, turn) == offsetof(bal_game_t, tank_x) + 4 &&
               offsetof(bal_game_t, fuel) == offsetof(bal_game_t, tank_x) + 5 &&
               offsetof(bal_game_t, ammo) == offsetof(bal_game_t, tank_x) + 7,
               "bal_hash() hashes tank_x to ammo as one block");

uint8_t bal_load(bal_game_t *g, uint8_t weapon)
{
    if (!weapon || weapon >= BAL_WEAPONS)
        return BAL_SHELL;
    uint8_t *left = &g->ammo[g->turn & 1u][weapon - 1u];
    if (!*left)
        return BAL_SHELL;
    --*left;
    return weapon;
}

static void bal_hurt(bal_game_t *g, uint8_t i, int32_t dmg)
{
    g->hp[i] = g->hp[i] > dmg ? (uint8_t)(g->hp[i] - dmg) : 0u;
}

void bal_explode(bal_game_t *g, int32_t x, int32_t y, uint8_t weapon)
{
    const bal_weapon_t *w = &bal_weapons[weapon];
    const int32_t r = w->radius;
    uint8_t before[2];

    /* The blast first: the crater below moves the tanks. */
    for (uint8_t i = 0; i < 2u; i++) {
        before[i] = g->ground[g->tank_x[i]];
        int32_t dx = x - g->tank_x[i], dy = y - (before[i] - 2);
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        const int32_t d = dx > dy ? dx : dy;
        if (d < w->range)
            bal_hurt(g, i, (w->range - d) * w->unit);
    }
    for (int32_t dx = -r; dx <= r; dx++) {
        const int32_t cx = x + dx;
        if (cx < 0 || cx >= BAL_W)
            continue;
        int32_t c = r;                          /* half chord of the circle */
        while (c * c > r * r - dx * dx) c--;
        int32_t b = y + w->depth + c;
        if (b > BAL_H) b = BAL_H;
        if (b > g->ground[cx])
            g->ground[cx] = (uint8_t)b;
    }
    for (uint8_t i = 0; i < 2u; i++) {
        const int32_t fall = g->ground[g->tank_x[i]] - before[i] - BAL_FALL;
        if (fall > 0)
            bal_hurt(g, i, 2 * fall);
    }
}

void bal_end_turn(bal_game_t *g)
{
    g->turn++;
    g->wind = bal_wind(g->seed, g->turn);
}

/* State fingerprint sent with every shot: both sides must agree on it. */
uint16_t bal_hash(const bal_game_t *g)
{
    /* tank_x[2], hp[2], turn, fuel[2], ammo[2][3]: contiguous, in this order. */
    return bal_crc16(bal_crc16(0xFFFFu, g->ground, BAL_W), g->tank_x, 13u);
}
