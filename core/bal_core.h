/* Ballistic - portable game core (C99, freestanding, no libc).
 *
 * Everything here is integer-only and fully deterministic: two terminals that
 * start from the same seed and apply the same shots hold bit-identical states.
 * This is what lets the network carry only (angle, power) per turn.  Any port
 * (UV-K5 overlay app, PC, ESP32, phone...) must reproduce these functions
 * exactly; doc/PROTOCOL.md is the normative description and
 * tests/bal_ref.py the reference implementation used to check them.
 *
 * Right shifts of negative values are arithmetic (floor), as GCC/Clang do on
 * every target we care about and as Python's >> does.
 */
#ifndef BAL_CORE_H
#define BAL_CORE_H

#include <stdint.h>

#define BAL_GAME_VERSION 2u

#define BAL_W        128      /* playfield width, px                      */
#define BAL_H        56       /* playfield height, px (y = 0 at the top)  */
#define BAL_HP       100u     /* starting hit points                      */
#define BAL_GRAVITY  16       /* Q8 px/step^2                             */
#define BAL_VSCALE   8        /* Q8 px/step per power unit                */
#define BAL_POWER_MAX 100u
#define BAL_WIND_MAX 5        /* wind in -5..+5, Q8 px/step^2             */
#define BAL_FUEL     30u      /* columns a tank may move in a match       */
#define BAL_CLIMB    3        /* highest step a tank climbs, px           */
#define BAL_FALL     8        /* a fall costs 2 hp per px beyond this     */
#define BAL_SPREAD   6        /* degrees between the shells of a triple   */
#define BAL_MAX_STEPS 1000u

/* Weapons.  Shells are unlimited; the others come in BAL_AMMO per match. */
enum { BAL_SHELL, BAL_BIG, BAL_TRIPLE, BAL_DRILL, BAL_WEAPONS };

typedef struct {
    uint8_t radius;           /* crater radius, px                          */
    uint8_t range, unit;      /* damage = (range - d) * unit if d < range   */
    uint8_t depth;            /* the crater's centre is this far below      */
    uint8_t shells;           /* fired one after the other                  */
    uint8_t ammo;             /* at the start; 0 for the shell: unlimited   */
} bal_weapon_t;
/* Playfields, picked by the seed. */
enum { BAL_HILLS, BAL_CLIFFS, BAL_MESAS, BAL_ISLANDS };

extern const bal_weapon_t bal_weapons[BAL_WEAPONS];

enum {                        /* bal_step() results */
    BAL_FLYING = 0,
    BAL_IMPACT,               /* hit the ground or a tank: call bal_explode */
    BAL_LOST,                 /* left the playfield sideways / too long     */
};

enum { BAL_NONE = 0xFF, BAL_DRAW = 2 };   /* bal_winner(): 0, 1, DRAW, NONE */

/* Small fields first: Thumb-1 byte loads reach offsets 0..31 only.
 * tank_x to ammo must stay contiguous and in this order (bal_hash). */
typedef struct {
    uint8_t  tank_x[2];
    uint8_t  hp[2];
    uint8_t  turn;            /* shots played so far; shooter = turn & 1    */
    uint8_t  fuel[2];
    uint8_t  ammo[2][BAL_WEAPONS - 1];        /* of weapons 1 to 3          */
    int8_t   wind;            /* wind of the current turn                   */
    uint32_t seed;
    uint8_t  ground[BAL_W];   /* y of the topmost ground pixel; BAL_H = none */
} bal_game_t;

typedef struct {              /* a projectile in flight, Q8 fixed point     */
    int32_t  x, y, vx, vy;
    uint16_t steps;
} bal_shot_t;

uint32_t bal_xorshift(uint32_t s);                 /* one xorshift32 step   */
int32_t  bal_sin_q14(int32_t deg);                 /* deg 0..360, Q14       */
int8_t   bal_wind(uint32_t seed, uint8_t turn);
void     bal_new(bal_game_t *g, uint32_t seed);     /* bal_gen.c */
/* The shooter moves one column, dir = -1 or +1.  False if it cannot. */
uint8_t  bal_move(bal_game_t *g, int8_t dir);
/* Take one round from the shooter's ammunition.  Returns the weapon fired:
 * the shell if there is no round left. */
uint8_t  bal_load(bal_game_t *g, uint8_t weapon);
/* Shell number n (0 .. shells - 1) of the shot leaves the barrel. */
void     bal_fire(const bal_game_t *g, bal_shot_t *s, uint8_t angle, uint8_t power,
                  uint8_t weapon, uint8_t n);
uint8_t  bal_step(const bal_game_t *g, bal_shot_t *s);
void     bal_explode(bal_game_t *g, int32_t x, int32_t y, uint8_t weapon);
void     bal_end_turn(bal_game_t *g);              /* after the last shell  */
uint8_t  bal_winner(const bal_game_t *g);
uint16_t bal_hash(const bal_game_t *g);
uint16_t bal_crc16(uint16_t crc, const uint8_t *p, uint16_t n);

static inline int32_t bal_tank_y(const bal_game_t *g, uint8_t i)
{
    return g->ground[g->tank_x[i]];           /* the tank sits on this row  */
}

#endif
