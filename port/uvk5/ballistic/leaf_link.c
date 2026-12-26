/* Ballistic, leaf: what a received frame does, hosting, playing again,
 * quitting.  The modem and the repeats are in the root. */
#include "ballistic.h"

#define INVITE_MS     5000u     /* + 0..511 ms of jitter                    */
#define INVITES       24u       /* then give up hosting: ~2 min on the air  */
#define BYE_GAP_MS    700u
#define ACK_DELAY_MS  150u      /* let the sender get back to RX first      */

/* Acknowledge the frame in g.rx, in its own session: a repeated REMATCH
 * belongs to the previous one. */
static void ack(void)
{
    const uint8_t p[2] = { g.rx[BAL_O_SEQ], g.rx[BAL_O_TYPE] & 15u };
    const uint16_t ours = g.session;
    A->delay_ms(ACK_DELAY_MS);
    copy(&g.session, g.rx + BAL_O_SESSION, 2u);
    send(BAL_T_ACK, p, 2u, false);
    g.session = ours;
}

SHARED void link_frame(uint8_t type)
{
    LEAF_CHECK(LEAF_LINK);
    const uint8_t *p = g.rx + BAL_O_P;
    const uint8_t st = g.state;
    const bool playing = st > ST_JOINING;

    g.ping_at = later(PING_MS);
    if (type == BAL_T_ACK) {
        if (g.pending && p[0] == g.pend_seq) {
            g.pending = g.lost = false;
            if (st == ST_JOINING) {
                g.mode = MODE_GUEST;
                g.me = 1;
                g.todo = DO_BEGIN;
            } else if (g.asked) {
                g.todo = DO_NEXT;
            }
        }
    } else if (type == BAL_T_INVITE) {
        if (st == ST_SEARCH && p[4] == BAL_GAME_VERSION) {
            copy(&g.seed, p, 4u);
            copy(&g.session, g.rx + BAL_O_SESSION, 2u);
            copy(g.peer, g.rx + BAL_O_CALL, BAL_CALL_LEN);
            if (!g.invited) {
                beep(880, 60);
                beep(1175, 90);
            }
            g.invited = true;
        }
    } else if (type == BAL_T_JOIN) {
        if (st == ST_HOSTING || playing) {       /* again if our ACK got lost */
            ack();
            if (st == ST_HOSTING) {
                copy(g.peer, g.rx + BAL_O_CALL, BAL_CALL_LEN);
                g.mode = MODE_HOST;
                g.me = 0;
                g.todo = DO_BEGIN;
            }
        }
    } else if (!playing) {
        return;
    } else if (type == BAL_T_SHOT) {
        /* A shot for a later turn, or for this one while ours is still in
         * flight, is not acknowledged: its sender repeats it. */
        const int8_t ahead = (int8_t)(p[0] - g.gm->turn);
        if (ahead > 0 || (ahead == 0 && st != ST_REMOTE))
            return;
        ack();                           /* played now, or a duplicate */
        if (ahead == 0) {
            const uint8_t who = shooter(), x = p[6];
            g.pending = g.lost = false;  /* its shot implies ours arrived */
            g.goal = x < 6u ? 6u : x > 121u ? 121u : x;   /* turn_fire drives */
            g.gm->fuel[who] = p[7];
            g.angle[who] = p[1];
            g.power[who] = p[2];
            g.weapon = p[5];
            g.hash = (uint16_t)(p[3] | (p[4] << 8));
            g.todo = DO_REPLAY;
        }
    } else if (type == BAL_T_PING) {
        ack();
    } else if (type == BAL_T_REMATCH) {
        if (((const uint16_t *)(const void *)g.rx)[BAL_O_SESSION / 2u] != g.session) {
            ack();                       /* again: our ACK got lost */
        } else if (st == ST_OVER && !(g.asked && g.mode == MODE_HOST)) {
            /* If both ask at the same time, the host's request wins. */
            ack();
            g.pending = g.lost = false;
            copy(&g.seed, p, 4u);
            g.todo = DO_NEXT;
        }
    } else if (type == BAL_T_BYE) {
        g.state = ST_OVER;
        g.asked = false;
        radio_off();
    }
}

SHARED void link_invite(void)
{
    LEAF_CHECK(LEAF_LINK);
    if (++g.invites > INVITES) {                 /* nobody came: stop sending */
        radio_off();
        g.state = ST_MENU;
        g.msg = MSG_NO_PLAYER;
        return;
    }
    send(BAL_T_INVITE, &g.seed, BAL_PAYLOAD, false);
    g.invite_at = later(INVITE_MS);
}

SHARED void link_rematch(void)
{
    LEAF_CHECK(LEAF_LINK);
    if (offline()) {
        g.seed = A->rand32();
        g.todo = DO_NEXT;
    } else if (!g.radio) {
        g.state = ST_MENU;                       /* the other player left */
    } else if (!g.pending) {                     /* else: our last shot first */
        g.seed = A->rand32();
        g.asked = true;
        send(BAL_T_REMATCH, &g.seed, 4u, true);
    }
}

SHARED void link_quit(void)
{
    LEAF_CHECK(LEAF_LINK);
    if (g.state <= ST_MENU) g.running = false;
    /* Not over a last shot still on its way: the result matters more. */
    if (g.radio && g.state > ST_JOINING && !(g.state == ST_OVER && g.pending && !g.asked)) {
        /* Twice: nobody acknowledges it, and a radio playing a sound is deaf. */
        send(BAL_T_BYE, NULL, 0, false);
        A->delay_ms(BYE_GAP_MS);
        send(BAL_T_BYE, NULL, 0, false);
    }
    radio_off();
    g.asked = false;
    g.state = ST_MENU;
}
