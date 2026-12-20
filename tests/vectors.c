/* Host test: plays scripted matches with the C core and prints one line per
 * shot.  tests/bal_ref.py prints the same lines from the Python reference;
 * tests/run_tests.sh compares them (any port can do the same).
 *   gcc -std=c99 -Wall -Wextra -I../core vectors.c ../core/bal_core.c ../core/bal_proto.c
 */
#include <stdio.h>
#include "bal_core.h"
#include "bal_proto.h"

int main(void)
{
    static const uint32_t seeds[] = { 1u, 42u, 0xDEADBEEFu, 0x12345678u, 0u, 0xFFFFFFFFu, 7777u };
    for (unsigned k = 0; k < sizeof seeds / sizeof seeds[0]; k++) {
        bal_game_t g;
        bal_shot_t s;
        uint32_t r = seeds[k] ^ 0xA5A5A5A5u;
        if (!r) r = 1;
        bal_new(&g, seeds[k]);
        printf("seed %u tanks %u %u wind %d hash %04x\n", (unsigned)seeds[k],
               g.tank_x[0], g.tank_x[1], g.wind, bal_hash(&g));
        while (bal_winner(&g) == BAL_NONE && g.turn < 200u) {
            r = bal_xorshift(r);
            const uint8_t angle = (uint8_t)(g.turn & 1u ? 95u + r % 80u : 5u + r % 80u);
            const uint8_t power = (uint8_t)(20u + (r >> 8) % 81u);
            const uint16_t before = bal_hash(&g);
            uint8_t res;
            bal_fire(&g, &s, angle, power);
            while ((res = bal_step(&g, &s)) == BAL_FLYING) {}
            const int x = (int)(s.x >> 8), y = (int)(s.y >> 8);
            if (res == BAL_IMPACT) bal_explode(&g, x, y); else bal_skip(&g);
            printf("t%u a%u p%u %s %d %d steps %u hp %u %u wind %d hash %04x>%04x\n",
                   g.turn - 1u, angle, power, res == BAL_IMPACT ? "hit" : "lost", x, y,
                   s.steps, g.hp[0], g.hp[1], g.wind, before, bal_hash(&g));
        }
        printf("winner %u\n", bal_winner(&g));
    }
    /* one frame of each type */
    uint8_t f[BAL_FRAME_LEN] = { 0 };
    f[BAL_O_TYPE] = BAL_T_SHOT;
    f[BAL_O_SESSION] = 0x34; f[BAL_O_SESSION + 1] = 0x12;
    f[BAL_O_SEQ] = 7;
    for (unsigned i = 0; i < BAL_CALL_LEN; i++) f[BAL_O_CALL + i] = (uint8_t)"F4ABC\0"[i];
    for (unsigned i = 0; i < BAL_PAYLOAD; i++) f[BAL_O_P + i] = BAL_PAD;
    f[BAL_O_P] = 3; f[BAL_O_P + 1] = 45; f[BAL_O_P + 2] = 60;
    bal_frame_seal(f);
    printf("frame");
    for (unsigned i = 0; i < BAL_FRAME_LEN; i++) printf(" %02x", f[i]);
    printf("\nopen %u\n", bal_frame_open(f));
    f[12] ^= 1;
    printf("open corrupted %u\n", bal_frame_open(f));
    return 0;
}
