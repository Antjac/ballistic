/* Two-radio simulator: what the simulator sees of one app instance.
 *
 * The real ballistic_app.c is compiled twice for the host (app_a.c, app_b.c),
 * each copy with its own static state, and run against a mock app_api_t whose
 * BK4819 is wired to a simulated radio channel (sim.c).
 */
#ifndef SIM_H
#define SIM_H
#include <stdint.h>
#include <stdbool.h>
#include "bal_core.h"

/* Mirrors of the app's private enums, checked in app_inst.inc. */
enum { SIM_ST_TITLE, SIM_ST_MENU, SIM_ST_LEVEL, SIM_ST_HISTORY, SIM_ST_HOSTING, SIM_ST_SEARCH, SIM_ST_JOINING,
       SIM_ST_AIM, SIM_ST_REMOTE, SIM_ST_OVER, SIM_ST_FLY, SIM_ST_BOOM };

typedef struct {
    uint8_t state, mode, me, msg, tries, shooter, angle, power, weapon;
    bool invited, lost, desync, pending, radio, asked, bye, no_player;
    bal_game_t game;            /* valid when game_valid */
    bool game_valid;
} sim_view_t;

void app_main_a(const struct app_api *api);
void app_main_b(const struct app_api *api);
void sim_view_a(sim_view_t *v);
void sim_view_b(sim_view_t *v);
void sim_reset_a(void);
void sim_reset_b(void);
bool sim_load_a(uint8_t id);
bool sim_load_b(uint8_t id);

#endif
