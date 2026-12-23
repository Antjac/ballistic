/* Ballistic, leaf: drawing the match. */
#include "ballistic.h"

static void line(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    A->draw_line(A->fb, (int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1, true);
}

static void dot(int32_t x, int32_t y)
{
    if (x >= 0 && x < BAL_W && y >= 0 && y < BAL_H)
        A->fb[y >> 3][x] |= (uint8_t)(1u << (y & 7));
}

static void draw_tank(uint8_t i)
{
    const int32_t tx = g.gm->tank_x[i], ty = bal_tank_y(g.gm, i), a = g.angle[i];
    line(tx - 1, ty - 4, tx + 1, ty - 4);              /* cupola */
    for (int32_t y = ty - 3; y < ty; y++)              /* hull   */
        line(tx - 3, y, tx + 3, y);
    if (g.gm->hp[i])                                   /* barrel */
        line(tx, ty - 4, tx + ((5 * bal_sin_q14(a + 90)) >> 14),
             ty - 4 - ((5 * bal_sin_q14(a)) >> 14));
    if (i == shooter() && g.state != ST_OVER)          /* shooter: a  */
        for (int32_t k = 0; k < 3; k++)                /* small arrow */
            line(tx - 2 + k, ty - 13 + k, tx + 2 - k, ty - 13 + k);
}

/* tag (if any), the number, a space. */
static char *field(char *o, char tag, uint32_t v)
{
    if (tag) *o++ = tag;
    o = A->append_u32(o, v);
    *o++ = ' ';
    return o;
}

/* Hit-point gauge in the status line: 27 columns from s, in direction step,
 * an outline filled over hp / 4 columns. */
static void bar(uint8_t *s, int32_t step, uint8_t hp)
{
    const uint8_t fill = hp >> 2;
    for (uint8_t i = 0; i < 27u; i++, s += step)
        *s |= (i <= fill || i == 26u) ? 0x7Eu : 0x42u;
}

/* Status line: the two hit-point gauges at the edges, the shooter's angle
 * and power, and a wind arrow (4 px per unit, head downwind; a dot if calm). */
static void draw_status(void)
{
    char s[16], *o;
    const uint8_t who = shooter();
    const int32_t w = g.gm->wind, step = w < 0 ? -1 : 1;
    const uint32_t n = w ? 4u * (uint32_t)(w * step) + 2u : 0u;
    uint8_t *p = A->status_line;

    bar(p, 1, g.gm->hp[0]);
    bar(p + 127, -1, g.gm->hp[1]);
    p += 80 - step * (int32_t)(n >> 1);
    for (uint32_t i = 0; i <= n; i++, p += step) {
        const uint32_t d = n - i;                       /* distance to the tip */
        /* the head: rows 3-4 at the tip, then 2-5, then 1-6 */
        *p |= d < 3u ? (uint8_t)(((4u << (2u * d)) - 1u) << (3u - d)) & 0x7Eu : 0x18u;
    }
    o = field(s, 'A', g.angle[who]);
    o = field(o, 'P', g.power[who]);
    o[-1] = 0;
    A->print_tiny(s, 30, 1, true, true);
}

/* Top line while aiming: the weapon, its rounds left, the fuel. */
static void draw_weapon(void)
{
    char s[T_MSG_STRIDE + 16u], *o = s;
    const uint8_t who = shooter();
    A->asset_read((uint16_t)(T_MSG + (MSG_SHELL + g.weapon) * T_MSG_STRIDE), s, T_MSG_STRIDE);
    while (*o) o++;
    *o++ = ' ';
    if (g.weapon) o = field(o, 'X', g.gm->ammo[who][g.weapon - 1u]);
    o[-1] = 0;
    A->print_tiny(s, 0, 1, false, true);
    copy(s, "7< FUEL ", 8u);                           /* with its keys */
    o = field(s + 8, 0, g.gm->fuel[who]);
    copy(o, ">9", 3u);
    A->print_tiny(s, (uint8_t)(126 - 4 * (o + 2 - s)), 1, false, true);
}

/* The explosion: a flickering ball growing to the crater's size, then a ring
 * of smoke going away. */
static void draw_boom(int32_t px, int32_t py)
{
    const int32_t r = g.boom, max = bal_weapons[g.fired].radius;
    for (int32_t dy = -r; dy <= r; dy++)
        for (int32_t dx = -r; dx <= r; dx++) {
            const int32_t d = dx * dx + dy * dy;
            if (d <= r * r && (d >= (r - 1) * (r - 1) || (r <= max && ((dx ^ dy ^ r) & 1))))
                dot(px + dx, py + dy);
        }
}

SHARED uint8_t game_draw(void)
{
    LEAF_CHECK(LEAF_GAME);
    for (uint32_t x = 0; x < BAL_W; x++) {             /* the ground: solid */
        const uint32_t top = g.gm->ground[x];           /* crest, dithered   */
        for (uint32_t y = top; y < BAL_H; y++)          /* body              */
            if (y == top || !((x ^ y) & 1u))
                A->fb[y >> 3][x] |= (uint8_t)(1u << (y & 7u));
    }
    draw_tank(0);
    draw_tank(1);
    const int32_t px = g.shot.x >> 8, py = g.shot.y >> 8;
    if (g.state == ST_FLY) {                           /* 2x2 projectile */
        for (int32_t i = 0; i < 4; i++) dot(px + (i & 1), py + (i >> 1));
    } else if (g.state == ST_BOOM) {
        draw_boom(px, py);
    }
    draw_status();
    if (g.desync) print_msg(MSG_DESYNC, 1);

    if (g.lost) return MSG_LOST;                       /* MENU resends */
    if (g.denied) return MSG_TX_DENIED;
    if (g.msg != MSG_NONE) return g.msg;
    if (g.state == ST_AIM) {                           /* our last shot, to */
        const uint8_t who = shooter();                 /* correct the aim   */
        for (uint8_t i = 0; i < g.dots[who]; i++)
            dot(g.match->trail[who][i][0], g.match->trail[who][i][1]);
        draw_weapon();
    }
    if (g.state == ST_REMOTE) return MSG_REMOTE;
    if (g.state != ST_OVER) return MSG_NONE;

    const uint8_t w = bal_winner(g.gm);
    if (w == BAL_NONE) return MSG_BYE;                 /* they left */
    print_msg(!offline() && !g.radio ? MSG_BYE : g.asked ? MSG_ASKING : MSG_AGAIN, 1);
    char s[12], *o = field(s, 0, g.wins[0]);           /* the score */
    *o++ = '-';
    *o++ = ' ';
    field(o, 0, g.wins[1])[-1] = 0;
    A->print_tiny(s, 54, 17, false, true);
    if (w == BAL_DRAW) return MSG_DRAW;
    if (g.mode == MODE_LOCAL) return (uint8_t)(MSG_P1 + w);
    return w == g.me ? MSG_WIN : MSG_LOSE;
}
