/* Ballistic - portable game core.  See bal_core.h and doc/PROTOCOL.md. */
#include "bal_core.h"
#include <stddef.h>

_Static_assert(offsetof(bal_game_t, hp) == offsetof(bal_game_t, tank_x) + 2 &&
               offsetof(bal_game_t, turn) == offsetof(bal_game_t, tank_x) + 4,
               "bal_hash() hashes tank_x, hp, turn as one block");

/* Half chord of the crater circle: floor(sqrt(36 - dx*dx)), dx = 0..6. */
static const uint8_t bal_chord[BAL_RADIUS + 1] = { 6, 5, 5, 5, 4, 3, 0 };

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

__attribute__((noinline)) static void bal_pad(bal_game_t *g, uint8_t tx)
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
    for (uint8_t x = 0; x < BAL_W; x++) {
        const uint8_t k = x >> 4, f = x & 15u;
        g->ground[x] = (uint8_t)((h[k] * (16u - f) + h[k + 1u] * f) >> 4);
    }
    s = bal_xorshift(s);
    g->tank_x[0] = (uint8_t)(8u + s % 24u);
    s = bal_xorshift(s);
    g->tank_x[1] = (uint8_t)(119u - s % 24u);
    bal_pad(g, g->tank_x[0]);                  /* a flat pad under each tank */
    bal_pad(g, g->tank_x[1]);
    g->hp[0] = g->hp[1] = BAL_HP;
    g->turn = 0;
    g->wind = bal_wind(seed, 0);
}

void bal_fire(const bal_game_t *g, bal_shot_t *s, uint8_t angle, uint8_t power)
{
    const uint8_t who = g->turn & 1u;
    const int32_t v = (int32_t)power * BAL_VSCALE;

    s->x = ((int32_t)g->tank_x[who] << 8) + 128;
    s->y = ((bal_tank_y(g, who) - 5) << 8) + 128;
    s->vx = (v * bal_sin_q14((int32_t)angle + 90)) >> 14;     /* cos(angle) */
    s->vy = -((v * bal_sin_q14(angle)) >> 14);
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

static void bal_next_turn(bal_game_t *g)
{
    g->turn++;
    g->wind = bal_wind(g->seed, g->turn);
}

void bal_skip(bal_game_t *g)
{
    bal_next_turn(g);
}

void bal_explode(bal_game_t *g, int32_t x, int32_t y)
{
    /* Damage first: the craters below move the tanks. */
    for (uint8_t i = 0; i < 2u; i++) {
        int32_t dx = x - g->tank_x[i], dy = y - (bal_tank_y(g, i) - 2);
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        const int32_t d = dx > dy ? dx : dy;
        if (d < BAL_DMG_RANGE) {
            const uint8_t dmg = (uint8_t)((BAL_DMG_RANGE - d) * BAL_DMG_UNIT);
            g->hp[i] = g->hp[i] > dmg ? (uint8_t)(g->hp[i] - dmg) : 0u;
        }
    }
    for (int32_t dx = -BAL_RADIUS; dx <= BAL_RADIUS; dx++) {
        const int32_t cx = x + dx;
        if (cx < 0 || cx >= BAL_W)
            continue;
        int32_t b = y + bal_chord[dx < 0 ? -dx : dx];
        if (b > BAL_H) b = BAL_H;
        if (b > g->ground[cx])
            g->ground[cx] = (uint8_t)b;
    }
    bal_next_turn(g);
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

/* State fingerprint sent with every shot: both sides must agree on it. */
uint16_t bal_hash(const bal_game_t *g)
{
    /* tank_x[2], hp[2], turn are contiguous, in the specified order. */
    return bal_crc16(bal_crc16(0xFFFFu, g->ground, BAL_W), g->tank_x, 5u);
}
