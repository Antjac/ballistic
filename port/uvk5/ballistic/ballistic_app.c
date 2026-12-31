/* Ballistic - two-player artillery game over the air.  UV-K5 v3 / UV-K1
 * overlay app for the F4HWN firmware v8.0.0 (overlay ABI 1, API level 5).
 *
 * This file is the resident root; ballistic.h describes how the app is paged.
 *
 * Menu: 1 local match (two players, this radio), 2 host (INVITE every ~5 s
 * on the current VFO, for 2 minutes at most), 3 join (MENU joins the host
 * shown), 4 against a bot, 5 history.
 * Match: 4 / 6 turn the barrel left / right, UP / DOWN power, 7 / 9 move the
 * tank, 5 next weapon, MENU fires, EXIT quit; * sound on or off.  After a match MENU plays
 * again, EXIT goes back to the menu.
 *
 * PHY: the BK4819 FSK modem at 1200 bauds, driven from register sequences in
 * the assets as the firmware's BEAM app drives it.  Link: 24-byte bal_proto
 * frames in the clear (FSK scrambler off), with the MyCall callsign; INVITE
 * and JOIN carry APP_TAG ("BAL" + version, set by build.sh); JOIN, SHOT, PING
 * and REMATCH repeated until acknowledged.  See doc/PROTOCOL.md.
 *
 * With BAL_USB defined ("Ballistic USB"), the same frames go through the USB-C
 * serial port instead of the modem, to a player 2 on a PC
 * (tools/bal_player2.py): nothing is transmitted on the air.
 */
#include "ballistic.h"
#include "bal_core.c"
#include "bal_proto.c"

#define TICK_MS       10u
#define ACK_WAIT_MS   1400u     /* + 0..511 ms of jitter                    */
#define TRIES         6u

#define REG_02 0x02u
#define REG_0B 0x0Bu
#define REG_0C 0x0Cu
#define REG_5F 0x5Fu
#define IRQ_FSK_FIFO_ALMOST_FULL (1u << 12)
#define IRQ_FSK_RX_FINISHED      (1u << 13)
#define FRAME_WORDS (BAL_FRAME_LEN / 2u)

#ifndef BAL_UNITY
struct globals g;
#endif

_Static_assert(offsetof(struct globals, version) == offsetof(struct globals, seed) + 4u &&
               offsetof(struct globals, tag) == offsetof(struct globals, seed) + 5u &&
               sizeof APP_TAG == BAL_TAG_LEN + 1u && 5u + BAL_TAG_LEN == BAL_PAYLOAD,
               "INVITE/JOIN payload: seed, version, tag");

/* ---- freestanding run-time: division through the resident helpers ---- */
#ifdef __arm__                  /* not in the host simulator (tests/sim/) */
uint64_t __aeabi_idivmod(int32_t n, int32_t d) { return A->idivmod(n, d); }
uint64_t __aeabi_idiv(int32_t n, int32_t d) __attribute__((alias("__aeabi_idivmod")));
uint64_t __aeabi_uidivmod(uint32_t n, uint32_t d) { return A->uidivmod(n, d); }
uint64_t __aeabi_uidiv(uint32_t n, uint32_t d) __attribute__((alias("__aeabi_uidivmod")));
#endif

SHARED void copy(void *dst, const void *src, uint8_t n)
{
    uint8_t *d = dst;
    const uint8_t *q = src;
    while (n--) *d++ = *q++;
}

SHARED uint32_t later(uint32_t ms) { return A->ticks_ms() + ms + (A->rand32() & 511u); }
static bool reached(uint32_t t) { return (int32_t)(A->ticks_ms() - t) >= 0; }

/* Bring a leaf in.  A leaf that fails its CRC ends the app. */
static bool leaf(uint8_t id)
{
    if (A->leaf_load(id)) return true;
    return g.running = false;
}

/* ======================= sound ======================= */

#define REG_TX_MUTE 0x50u       /* BK4829: 0xBB18 muted, 0x3B18 heard       */
#define REG_TONE1   0x71u       /* Hz * 10.32                               */

SHARED void tone(uint16_t hz)
{
    if (hz && !g.mute) {
        if (!g.sound) {
            A->prepare_tone();
            A->audio_path(true);
            g.sound = true;
        }
        A->bk_write(REG_TONE1, (uint16_t)((hz * 1321u) >> 7));
        A->bk_write(REG_TX_MUTE, 0x3B18u);
    } else if (g.sound) {
        A->bk_write(REG_TX_MUTE, 0xBB18u);
        A->audio_path(false);           /* before the rest, which clicks */
        A->tones_off_rx();
        g.sound = false;
#ifndef BAL_USB
        if (g.radio) rx_arm();          /* the tone reprogrammed the modem */
#endif
    }
}

SHARED void beep(uint16_t hz, uint16_t ms)
{
    tone(hz);
    if (g.sound) A->delay_ms(ms);
    tone(0);
}

#ifdef BAL_USB
/* ======================= radio: the USB serial port ======================= */

/* Start listening: forget what came in while in the menu. */
SHARED void rx_arm(void)
{
    while (A->serial_read(APP_SERIAL_USB, g.rx, BAL_FRAME_LEN)) {}
    g.radio = true;
}

SHARED void radio_off(void) { g.radio = g.pending = g.lost = false; }

/* Sets g.denied if no program has the port open on the PC. */
static void fsk_send(const uint8_t *bytes)
{
    g.denied = !A->serial_write(APP_SERIAL_USB, bytes, BAL_FRAME_LEN);
}
#else
/* ======================= radio: BK4819 FSK ======================= */

static void bk_seq(uint16_t offset, uint16_t len)
{
    uint16_t seq[SEQ_ARM_LEN / 2u];
    A->asset_read(offset, seq, len);
    for (const uint16_t *w = seq; w < seq + len / 2u; w += 2) {
        if (w[0] == SEQ_DELAY) A->delay_ms(w[1]);
        else A->bk_write((uint8_t)w[0], w[1]);
    }
}
#define SEQ(name) bk_seq(name, name##_LEN)
_Static_assert(SEQ_SETUP_LEN <= SEQ_ARM_LEN && SEQ_TX_END_LEN <= SEQ_ARM_LEN,
               "bk_seq buffer too small");

SHARED void rx_arm(void)
{
    g.rx_index = 0;
    g.radio = true;
    SEQ(SEQ_ARM);
}

SHARED void radio_off(void)
{
    if (g.radio) SEQ(SEQ_RESET);
    g.radio = g.pending = g.lost = false;
}

/* Key up, send one frame, back to RX.  Sets g.denied if TX is refused. */
static void fsk_send(const uint8_t *bytes)
{
    tone(0);
    g.denied = A->tx_state() != 0u;
    if (g.denied)
        return;
    A->led(true);
    SEQ(SEQ_SETUP);
    A->tx_set_params();
    SEQ(SEQ_TX_LOAD);
    const uint16_t *w = (const uint16_t *)(const void *)bytes;  /* aligned, LE */
    for (uint32_t i = 0; i < FRAME_WORDS; i++)
        A->bk_write(REG_5F, w[i]);
    SEQ(SEQ_TX_GO);
    for (uint16_t t = FRAME_WORDS * 3u + 100u; t && !(A->bk_read(REG_0C) & 1u); t--)
        A->delay_ms(5);
    SEQ(SEQ_TX_END);
    A->tx_end();
    A->led(false);
    rx_arm();
}
#endif

/* ======================= link: frames, ACK, retries ======================= */

SHARED void resend(void)
{
    g.tries++;
    g.lost = false;
    fsk_send(g.tx);
    g.deadline = later(ACK_WAIT_MS);
}

/* A reliable frame (JOIN, SHOT, PING, REMATCH) waits for its ACK in g.tx; the
 * others are sent once from the stack. */
SHARED void send(uint8_t type, const void *p, uint8_t n, bool reliable)
{
    uint8_t once[BAL_FRAME_LEN] __attribute__((aligned(2)));
    uint8_t *f = reliable ? g.tx : once;
    f[BAL_O_TYPE] = type;
    copy(f + BAL_O_SESSION, &g.session, 2u);       /* little endian MCU */
    f[BAL_O_SEQ] = ++g.seq;
    copy(f + BAL_O_CALL, g.call, BAL_CALL_LEN);
    for (uint8_t i = 0; i < BAL_PAYLOAD; i++) f[BAL_O_P + i] = BAL_PAD;
    copy(f + BAL_O_P, p, n);
    bal_frame_seal(f);
    if (!reliable) {
        fsk_send(once);
        return;
    }
    g.pending = true;
    g.pend_seq = g.seq;
    g.tries = 0;
    resend();
}

/* Drain the FSK FIFO.  The type of a complete valid frame now in g.rx that
 * is an INVITE or belongs to our session, else 0. */
static uint8_t receive(void)
{
#ifdef BAL_USB
    /* g.rx is a window sliding over the byte stream: a frame is found
     * wherever it starts.  Stops after each one, the rest waits. */
    uint8_t type = 0;
    while (!type) {
        uint8_t b;
        if (!A->serial_read(APP_SERIAL_USB, &b, 1u))
            return 0;
        copy(g.rx, g.rx + 1, BAL_FRAME_LEN - 1u);
        g.rx[BAL_FRAME_LEN - 1u] = b;
        type = bal_frame_open(g.rx);
    }
#else
    while (A->bk_read(REG_0C) & 1u) {
        A->bk_write(REG_02, 0);
        const uint16_t irq = A->bk_read(REG_02);
        if (irq & (IRQ_FSK_FIFO_ALMOST_FULL | IRQ_FSK_RX_FINISHED)) {
            uint8_t n = (irq & IRQ_FSK_RX_FINISHED)
                      ? (uint8_t)(FRAME_WORDS - g.rx_index) : 4u;
            while (n--) {
                const uint16_t w = A->bk_read(REG_5F);
                if (g.rx_index < FRAME_WORDS)              /* LE MCU */
                    ((uint16_t *)(void *)g.rx)[g.rx_index++] = w;
            }
        }
    }
    if (g.rx_index < FRAME_WORDS)
        return 0;
    const bool crc_ok = !(A->bk_read(REG_0B) & 0x0010u);
    rx_arm();
    const uint8_t type = crc_ok ? bal_frame_open(g.rx) : 0u;
#endif
    const uint16_t behind = (uint16_t)(g.session -
        ((const uint16_t *)(const void *)g.rx)[BAL_O_SESSION / 2u]);
    return (type == BAL_T_INVITE || !behind || (type == BAL_T_REMATCH && behind == 1u))
         ? type : 0u;
}

/* ======================= game ======================= */

SHARED uint8_t shooter(void) { return g.gm->turn & 1u; }

/* Do what a leaf asked for. */
static void act(void)
{
    const uint8_t todo = g.todo;
    if (!todo) return;
    if (todo <= DO_NEXT) {
        if (!leaf(LEAF_SETUP)) return;
        setup_match();
        g.todo = DO_NOTHING;
        if (leaf(LEAF_TURN)) turn_begin();
    } else if (leaf(LEAF_TURN)) {
        turn_fire();                             /* clears g.todo when done */
    }
}

/* One physics step, or one frame of the explosion. */
static void animate(void)
{
    if (g.state == ST_FLY) {
        const uint8_t r = bal_step(g.gm, &g.shot), who = shooter();
        const int32_t y = g.shot.y >> 8;
        if (r == BAL_FLYING) {
            /* The trail: the only shell, or the middle one of a triple. */
            if (g.shell == bal_weapons[g.fired].shells >> 1 && !(g.shot.steps & 3u) &&
                y >= 0 && g.dots[who] < TRAIL) {
                uint8_t *t = g.match->trail[who][g.dots[who]++];
                t[0] = (uint8_t)(g.shot.x >> 8);
                t[1] = (uint8_t)y;
            }
            /* The whistle follows the height.  With the modem on, only once
             * our shot is acknowledged, and on the way down. */
            if (!g.pending && (!g.radio || g.shot.vy > 0))
                tone(y < -60 ? 2600u : (uint16_t)(500 + (60 - y) * 17));
            return;
        }
        if (r == BAL_IMPACT) {
            g.boom = 0;
            g.state = ST_BOOM;
            beep(90, 30);
            return;
        }
    } else if (++g.boom <= bal_weapons[g.fired].radius + 4u) {
        if (!g.pending)                 /* a rumble, dying away */
            tone((uint16_t)(60u + A->rand32() % (620u - 40u * g.boom)));
        return;
    }
    tone(0);
    if (leaf(LEAF_TURN)) turn_landed();
}

/* ======================= display ======================= */

/* A text starting with a space gets the other player's callsign before it. */
SHARED void print_msg(uint8_t msg, uint8_t line)
{
    char s[BAL_CALL_LEN + T_MSG_STRIDE], *p = s + BAL_CALL_LEN;
    A->asset_read((uint16_t)(T_MSG + msg * T_MSG_STRIDE), p, T_MSG_STRIDE);
    if (*p == ' ')
        for (uint32_t i = BAL_CALL_LEN; i--; )
            if (g.peer[i]) *--p = g.peer[i];           /* skip the padding */
    A->print_normal(p, 0, 127, line);
}

static void draw(void)
{
    A->display_clear();
    A->status_clear();
    if (g.state == ST_HISTORY) {
        if (leaf(LEAF_HIST)) hist_draw();
    } else if (leaf(g.state <= ST_JOINING ? LEAF_MENU : LEAF_GAME)) {
        const uint8_t msg = g.state <= ST_JOINING ? menu_draw() : game_draw();
        if (msg != MSG_NONE) print_msg(msg, g.state <= ST_JOINING ? 6u : 0u);
    }
    A->blit_status();
    A->blit_full();
}

/* ======================= keys ======================= */

static void key(uint8_t k, bool repeat)
{
    if (!repeat) {
        g.msg = MSG_NONE;
        if (k == APP_KEY_STAR) {
            tone(0);
            g.mute ^= 1u;
            A->cfg_save(&g.mute, 1);
        }
        if (!g.radio) beep(1000, 12);
        if (k == APP_KEY_EXIT) {
            if (leaf(LEAF_LINK)) link_quit();
            return;
        }
        /* LINK LOST: MENU resends, on the result screen too (our winning
         * shot may not have reached the other radio yet); EXIT leaves. */
        if (k == APP_KEY_MENU && g.lost) { resend(); return; }
        if (k == APP_KEY_MENU && g.state == ST_OVER) {
            if (leaf(LEAF_LINK)) link_rematch();
            return;
        }
        if (g.state <= ST_JOINING) {
            if (leaf(LEAF_MENU)) menu_key(k);
            return;
        }
    }
    if (g.state == ST_AIM && leaf(LEAF_AIM) && aim_key(k, repeat))
        g.todo = DO_SHOOT;
}

static void poll_key(void)
{
    const uint8_t k = A->get_key();
    /* None, saver or wake.  PTT is no key here: it shares its contact with
     * the K-plug's serial RX, so a cable to a PC (K5Viewer) pulses it. */
    if (k >= APP_KEY_INVALID || k == APP_KEY_PTT) {
        g.held = APP_KEY_INVALID;
        g.dirty |= k == APP_KEY_WAKE;
        return;
    }
    A->backlight_on();
    g.dirty = true;
    if (k != g.held) {
        g.held = k;
        g.repeat = 30u;                         /* ticks before repeating */
        key(k, false);
    } else if (g.repeat) {
        g.repeat--;
    } else {
        g.repeat = 4u;
        key(k, true);
    }
}

/* ======================= main ======================= */

static void link_tick(void)
{
    const uint8_t type = receive();
    if (type && leaf(LEAF_LINK)) {
        link_frame(type);
        g.dirty = true;
    }
    if (g.pending && !g.lost && reached(g.deadline)) {
        if (g.tries < TRIES) resend();
        else { g.lost = true; beep(200, 200); }
        g.dirty = true;
    }
    /* Nothing heard for a while during their turn: still there? */
    if (g.state == ST_REMOTE && !g.todo && !g.pending && reached(g.ping_at))
        send(BAL_T_PING, NULL, 0, true);
    if (g.state == ST_HOSTING && reached(g.invite_at) && leaf(LEAF_LINK)) {
        link_invite();
        g.dirty = true;
    }
}

__attribute__((section(".text.entry"), used))
void app_main(const app_api_t *api)
{
    match_t match;                       /* outside the overlay */
    A = api;
    g.match = &match;
    g.gm = &match.game;
    g.running = true;
    if (leaf(LEAF_MENU)) menu_init();

    uint8_t frame = 0;
    while (g.running) {
        poll_key();
        if (g.todo != DO_REPLAY) act();     /* a replay: one step per screen */
        if (g.radio && !g.sound) link_tick();            /* deaf meanwhile */
        if (g.state == ST_REMOTE && g.mode == MODE_BOT && leaf(LEAF_SETUP) && setup_bot())
            g.todo = DO_SHOOT;
        act();
        if (g.state < ST_FLY) tone(0);                   /* quit in flight */
        if (g.state == ST_TITLE && !(++frame & 63u)) {   /* blink, ~0.6 s */
            g.blink++;
            g.dirty = true;
        }
        if (g.state >= ST_FLY && ++frame >= 2u) {      /* 1 step / 20 ms */
            frame = 0;
            animate();
            g.dirty = true;
        }
        if (g.dirty) { g.dirty = false; draw(); }
        A->backlight_update();
        A->delay_ms(TICK_MS);
    }
    radio_off();
#ifndef BAL_USB
    for (uint32_t i = 0; i < 2u; i++) A->bk_write(REG_5A + i, g.sync[i]);
#endif
}
