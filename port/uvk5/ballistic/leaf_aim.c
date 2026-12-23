/* Ballistic, leaf: the keys of the player who aims. */
#include "ballistic.h"
#include "bal_move.c"

SHARED bool aim_key(uint8_t k, bool repeat)
{
    LEAF_CHECK(LEAF_AIM);
    const uint8_t who = shooter();
    uint8_t *a = &g.angle[who], *pw = &g.power[who];
    if (!repeat && (k == APP_KEY_MENU || k == APP_KEY_PTT))
        return true;
    if (!repeat && k == APP_KEY_5) {                   /* next one loaded */
        do g.weapon = (g.weapon + 1u) % BAL_WEAPONS;
        while (g.weapon && !g.gm->ammo[who][g.weapon - 1u]);
        return false;
    }
    if (k == APP_KEY_7 || k == APP_KEY_9) {
        if (bal_move(g.gm, k == APP_KEY_7 ? -1 : 1)) {
            g.stuck = false;
            if (!repeat || !g.radio) beep(110, 12);    /* the engine */
        } else if (!g.stuck || !repeat) {   /* blocked, or no fuel: once */
            g.stuck = true;
            beep(1800, 25);
            beep(900, 40);
        }
        return false;
    }
    const int8_t d = A->nav_dir(k);
    if (k == APP_KEY_4 && *a < 180u) ++*a;
    else if (k == APP_KEY_6 && *a) --*a;
    else if (d > 0 && *pw < BAL_POWER_MAX) ++*pw;
    else if (d < 0 && *pw > 1u) --*pw;
    if (!repeat || !g.radio)                           /* the aim's pitch */
        beep((uint16_t)(300u + 8u * *pw + 2u * *a), 12);
    return false;
}
