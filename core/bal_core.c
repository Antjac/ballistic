/* Ballistic - portable game core: what every part of a match needs.  See
 * bal_core.h and doc/PROTOCOL.md.  The rest is in bal_gen.c (new playfield),
 * bal_move.c and bal_turn.c, so that a port short of memory can load them only
 * when needed. */
#include "bal_core.h"

uint32_t bal_xorshift(uint32_t s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

/* Bhaskara I approximation, integer only: |error| < 0.002.
 * sin(d) = 4 d (180 - d) / (40500 - d (180 - d)) for d in 0..180. */
int32_t bal_sin_q14(int32_t deg)
{
    int32_t sign = 1;
    if (deg >= 180) { deg -= 180; sign = -1; }
    const int32_t p = deg * (180 - deg);
    return sign * ((4 * p * 16384) / (40500 - p));
}

int8_t bal_wind(uint32_t seed, uint8_t turn)
{
    uint32_t s = seed ^ ((uint32_t)turn * 0x9E3779B9u);
    if (!s) s = 1;
    s = bal_xorshift(bal_xorshift(s));
    return (int8_t)((int32_t)(s % (2u * BAL_WIND_MAX + 1u)) - BAL_WIND_MAX);
}

/* radius, range, unit, depth, shells, ammo */
const bal_weapon_t bal_weapons[BAL_WEAPONS] = {
    {  6,  9, 6,  0, 1, 0 },    /* shell : 54 for a direct hit  */
    { 10, 14, 5,  0, 1, 1 },    /* big   : 70                   */
    {  4,  6, 5,  0, 3, 2 },    /* triple: 30 each              */
    {  3,  5, 6, 14, 1, 2 },    /* drill : 30, and a deep shaft */
};

void bal_fire(const bal_game_t *g, bal_shot_t *s, uint8_t angle, uint8_t power,
              uint8_t weapon, uint8_t n)
{
    const uint8_t who = g->turn & 1u;
    int32_t a = angle;
    if (weapon == BAL_TRIPLE) {
        a += ((int32_t)n - 1) * BAL_SPREAD;
        if (a < 0) a = 0;
        if (a > 180) a = 180;
    }
    const int32_t v = (int32_t)power * BAL_VSCALE;

    s->x = ((int32_t)g->tank_x[who] << 8) + 128;
    s->y = ((bal_tank_y(g, who) - 5) << 8) + 128;
    s->vx = (v * bal_sin_q14(a + 90)) >> 14;     /* cos(angle) */
    s->vy = -((v * bal_sin_q14(a)) >> 14);
    s->steps = 0;
}

uint8_t bal_step(const bal_game_t *g, bal_shot_t *s)
{
    s->vx += g->wind;
    s->vy += BAL_GRAVITY;
    s->x += s->vx;
    s->y += s->vy;
    s->steps++;

    const int32_t px = s->x >> 8, py = s->y >> 8;
    if (px < 0 || px >= BAL_W || s->steps > BAL_MAX_STEPS)
        return BAL_LOST;
    if (py < 0)
        return BAL_FLYING;                      /* above the screen: fine   */
    for (uint8_t i = 0; i < 2u; i++) {
        const int32_t dx = px - g->tank_x[i], ty = bal_tank_y(g, i);
        if (dx >= -3 && dx <= 3 && py >= ty - 4 && py < ty)
            return BAL_IMPACT;
    }
    return py >= g->ground[px] ? BAL_IMPACT : BAL_FLYING;
}

uint8_t bal_winner(const bal_game_t *g)
{
    if (!g->hp[0] && !g->hp[1]) return BAL_DRAW;
    if (!g->hp[0]) return 1u;
    if (!g->hp[1]) return 0u;
    return BAL_NONE;
}

/* CRC-16/CCITT-FALSE (poly 0x1021, MSB first); start with crc = 0xFFFF. */
uint16_t bal_crc16(uint16_t crc, const uint8_t *p, uint16_t n)
{
    while (n--) {
        crc ^= (uint16_t)(*p++ << 8);
        for (uint8_t b = 0; b < 8u; b++)
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
    }
    return crc;
}
