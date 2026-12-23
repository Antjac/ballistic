/* Ballistic, leaf: title, menu and link set-up screens. */
#include "ballistic.h"

_Static_assert(BAL_GAME_VERSION == 2u, "menu_init writes it as \"\\2\"");

/* Launch.  The loader hands over a zeroed .bss. */
SHARED void menu_init(void)
{
    LEAF_CHECK(LEAF_MENU);
    g.dirty = true;
    copy(&g.version, "\2" APP_TAG, 1u + BAL_TAG_LEN);  /* BAL_GAME_VERSION, tag */
    g.held = A->get_key();               /* the launch key may still be down */
    g.msg = MSG_NONE;
    g.rec_list[0] = &g.rec;
    g.queue.rec = g.rec_list;
    g.queue.count = &g.nrec;
    A->rec_log(APP_LOG_OPEN, sizeof(record_t), &g.queue);
#ifndef BAL_USB
    /* The FSK sequences set our own sync word: the app gives the firmware
     * back its value on exit (AirCopy relies on what the BK4819 holds). */
    for (uint32_t i = 0; i < 2u; i++) g.sync[i] = A->bk_read((uint8_t)(REG_5A + i));
#endif
    A->my_call(g.call, sizeof g.call);
    A->cfg_load(&g.mute, 1);
    if (g.mute != 1u) g.mute = 0;        /* never saved: sound on */
    A->backlight_on();
}

/* The title art: the whole splash screen, or only its logo (menu header). */
static void draw_art(uint16_t len)
{
    A->asset_read(ART_TITLE, A->status_line, BAL_W);
    A->asset_read(ART_TITLE + BAL_W, A->fb[0], (uint16_t)(len - BAL_W));
}

SHARED uint8_t menu_draw(void)
{
    LEAF_CHECK(LEAF_MENU);
    if (g.state == ST_TITLE) {
        draw_art(8u * BAL_W);
        return g.blink & 1u ? MSG_NONE : MSG_PRESS;
    }
    draw_art(ART_LOGO_LEN);
    if (g.state == ST_MENU) {           /* a message hides the last entry */
        for (uint8_t i = 0; i < (g.msg == MSG_NONE ? 5u : 4u); i++)
            print_msg((uint8_t)(MSG_LOCAL + i), (uint8_t)(2u + i));
    } else if (g.state == ST_LEVEL) {
        for (uint8_t i = 0; i < 3u; i++)
            print_msg((uint8_t)(MSG_EASY + i), (uint8_t)(3u + i));
    } else if (g.state == ST_SEARCH && g.invited) {
        A->print_bold(g.peer, 0, 127, 3);              /* the host's callsign */
        print_msg(MSG_JOIN_KEY, 4);
    } else {            /* the three texts are in the order of the states */
        print_msg((uint8_t)(MSG_WAITING + g.state - ST_HOSTING), 3);
    }
    return g.lost ? MSG_LOST : g.denied ? MSG_TX_DENIED : g.msg;
}

static void start(uint8_t mode)
{
    g.mode = mode;
    g.me = 0;
    g.todo = DO_BEGIN;
}

SHARED void menu_key(uint8_t key)
{
    LEAF_CHECK(LEAF_MENU);
    g.denied = false;
    if (g.state == ST_TITLE) {
        g.state = ST_MENU;
    } else if (g.state == ST_MENU) {
        g.seed = A->rand32();
        g.wins[0] = g.wins[1] = g.wins[2] = 0;
        if (key == APP_KEY_1) {
            start(MODE_LOCAL);
        } else if (key == APP_KEY_2 || key == APP_KEY_3) {
            if (!g.call[0]) { g.msg = MSG_NO_CALL; return; }
            rx_arm();
            g.invited = false;
            g.session = (uint16_t)A->rand32();
            g.invite_at = A->ticks_ms();
            g.invites = 0;
            g.state = key == APP_KEY_2 ? ST_HOSTING : ST_SEARCH;
        } else if (key == APP_KEY_4) {
            g.state = ST_LEVEL;
        } else if (key == APP_KEY_5) {
            g.state = ST_HISTORY;
        }
    } else if (g.state == ST_LEVEL && key >= APP_KEY_1 && key <= APP_KEY_3) {
        g.level = (uint8_t)(key - APP_KEY_1);
        copy(g.peer, "BOT\0\0\0", BAL_CALL_LEN);
        start(MODE_BOT);
    } else if (key == APP_KEY_MENU && g.state == ST_SEARCH && g.invited) {
        g.state = ST_JOINING;
        send(BAL_T_JOIN, &g.seed, BAL_PAYLOAD, true);  /* INVITE's seed, our tag */
    }
}
