/* Two-radio simulator for Ballistic.
 *
 * Runs two copies of the real ballistic_app.c (app_a.c = radio A, app_b.c =
 * radio B) against a mock app_api_t, in virtual time:
 *   - each app runs in its own ucontext; delay_ms() and play_tone() are the
 *     only points where it yields, and the scheduler always resumes the radio
 *     with the earliest clock, so a run is deterministic for a given seed;
 *   - the mock BK4819 emulates the FSK path the app drives (REG_59 arm/TX,
 *     REG_5F FIFO, REG_0C/REG_02 interrupts, REG_0B CRC status);
 *   - the channel is half duplex: a frame (37 bytes at 1200 bauds) reaches the
 *     other radio only if it was listening for the whole frame (not sending,
 *     not playing a tone, not re-arming), then is dropped or corrupted at
 *     random according to the scenario;
 *   - a bot plays each radio through get_key(): menus, aiming (by searching
 *     the shot with the portable core), moving, changing weapon, firing, MENU
 *     after "LINK LOST", rematches.
 * It also fails if a leaf is called while another one is loaded, or if the
 * app draws outside the screen.
 *
 * Usage: sim [-v]      runs every scenario, exit status 1 if one fails.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <signal.h>
#include <execinfo.h>
#include <unistd.h>

#define _Static_assert(...) struct sim_no_static_assert
#include "app_api.h"
#undef _Static_assert
#include "bal_proto.h"
#include "sim.h"

#define NRADIO      2
#define STACK_SIZE  (256 * 1024)
#define AIR_MS      ((37u * 8u * 1000u) / 1200u)  /* preamble+sync+24+CRC */
#define MAX_AIR     4096
#define MAX_MATCH   3
#define TICK        10u                           /* the app's main tick  */
#define SYNC0       0x5555u     /* the firmware's sync word before launch */
#define SYNC1       0x55AAu

/* ======================= scenario and results ======================= */

typedef struct {
    const char *name;
    uint32_t seed;
    double loss, corrupt;       /* per received frame                     */
    uint32_t guest_start_ms;    /* B presses "3 JOIN" this late           */
    int guest_bye_turn;         /* B presses EXIT at this turn (-1 never) */
    int guest_die_turn;         /* B goes silent at this turn (-1 never)  */
    bool guest_absent;          /* B never starts                         */
    uint32_t limit_ms;          /* virtual time limit                     */
    int matches;                /* played in a row, by rematch (0: one)   */
    bool solo;                  /* A plays the bot, B never starts        */
} scenario_t;

typedef struct {
    bool finished[NRADIO], over[NRADIO], bye_seen, lost_seen, no_player;
    bool desync, lost_at_over, timeout, sync_restored;
    int ended[NRADIO];                      /* matches played to their end */
    bal_game_t final[MAX_MATCH][NRADIO];
    char history[32];                       /* its first line             */
    uint32_t pings;
    uint32_t end_ms, turns, resends, tx_frames[NRADIO], tx_ms[NRADIO];
    uint32_t delivered, dropped_deaf, dropped_loss, corrupted, invites;
    uint32_t lost_after_ms;     /* dead-peer scenarios: time to LINK LOST */
} result_t;

/* ======================= one radio ======================= */

typedef struct {
    int id;
    const char *call;
    ucontext_t ctx;
    char *stack;
    uint32_t now;
    bool done, frozen, started;
    uint32_t rng;
    app_api_t api;
    void (*main)(const app_api_t *);
    void (*view)(sim_view_t *);
    uint8_t fb[8][128], status[128];
    /* BK4819 */
    uint16_t regs[256];
    uint16_t txfifo[BAL_FRAME_LEN / 2];
    unsigned ntx;
    bool amp;
    uint32_t notes;
    bool tx_on, armed, crc_bad, rx_pending;
    uint32_t tx_end, armed_since;
    uint8_t rx_frame[BAL_FRAME_LEN];
    unsigned rx_avail, rx_pos;
    /* bot */
    uint8_t key;
    int hold, gap, think, wait;
    int plan_turn;
    uint8_t aim_a, aim_p;
    bool left_menu, leaving, seen_over, seen_history;
    int moves, want;
    int8_t dir;
    uint8_t log[64][8];
    int nlog;
    app_log_queue_t *queue;
    uint32_t lost_since;
    uint8_t last_state;
    uint8_t seen_state, seen_turn, seen_x;      /* watch() */
    bool rolling;
    uint32_t idle;
} radio_t;

typedef struct { int from; uint32_t start, end; uint8_t f[BAL_FRAME_LEN]; bool done; } air_t;

static radio_t R[NRADIO];
static radio_t *cur;
static ucontext_t sched_ctx;
static air_t air[MAX_AIR];
static int nair;
static const scenario_t *S;
static result_t *res;
static uint8_t assets[4096];
static size_t assets_len;
static bool verbose;
/* Someone leaves while a tank drives before a replayed shot: B, which has just
 * fired after a long drive (1), or A, which watches it (2). */
static int quit_roll;
static unsigned rolled, cut[3];             /* columns seen; drives cut short, by quit_roll */
static uint64_t chan_rng;

static double chan_rand(void)               /* splitmix64 -> [0,1) */
{
    uint64_t z = (chan_rng += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return (double)((z ^ (z >> 31)) >> 11) / 9007199254740992.0;
}

static void yield(void) { swapcontext(&cur->ctx, &sched_ctx); }

/* ======================= mock API ======================= */

static void m_delay(uint32_t ms) { cur->now += ms; yield(); }
static uint32_t m_ticks(void) { return cur->now; }
static uint32_t m_rand(void)
{
    uint32_t s = cur->rng;
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return cur->rng = s;
}
static uint16_t m_asset_read(uint16_t off, void *buf, uint16_t len)
{
    if ((size_t)off + len > assets_len) { fprintf(stderr, "asset_read out of range\n"); exit(2); }
    memcpy(buf, assets + off, len);
    return len;
}
static void m_noop(void) {}

/* sim -s FILE [seed]: every screen of a run against the bot, for
 * tools/render_preview.py.  Each is u32 length, then the app's state, the
 * status line, the frame, and the texts drawn: kind, x, end, line, text, NUL. */
static FILE *shots;
static uint8_t texts[1024];
static size_t ntexts;
static void text(char kind, const char *s, uint8_t a, uint8_t b, uint8_t c)
{
    const size_t n = strlen(s) + 1;
    if (!shots || ntexts + 4 + n > sizeof texts) return;
    texts[ntexts++] = (uint8_t)kind; texts[ntexts++] = a; texts[ntexts++] = b; texts[ntexts++] = c;
    memcpy(texts + ntexts, s, n);
    ntexts += n;
}
static void m_blit_full(void)
{
    if (!shots) return;
    sim_view_t v;
    cur->view(&v);
    const uint32_t len = (uint32_t)(1 + 128 + 7 * 128 + ntexts);
    fwrite(&len, 4, 1, shots); fwrite(&v.state, 1, 1, shots);
    fwrite(cur->status, 1, 128, shots); fwrite(cur->fb, 1, 7 * 128, shots);
    fwrite(texts, 1, ntexts, shots);
}
/* As the firmware's UI_DrawLineBuffer. */
static void plot_line(int x1, int y1, int x2, int y2)
{
    if (x1 == x2) {
        for (int y = y1 < y2 ? y1 : y2; y <= (y1 < y2 ? y2 : y1); y++)
            cur->fb[y / 8][x1] |= (uint8_t)(1u << (y % 8));
        return;
    }
    const int a = (y2 - y1) * 1000 / (x2 - x1), b = y1 - a * x1 / 1000;
    for (int x = x1 < x2 ? x1 : x2; x <= (x1 < x2 ? x2 : x1); x++) {
        const int y = x * a / 1000 + b;
        if (y < 0 || y > 55) { fprintf(stderr, "line outside the screen\n"); exit(2); }
        cur->fb[y / 8][x] |= (uint8_t)(1u << (y % 8));
    }
}
static void m_draw(app_fb_t fb, int16_t x1, int16_t y1, int16_t x2, int16_t y2, bool black)
{
    (void)fb; (void)black;
    if (x1 < 0 || x1 > 127 || x2 < 0 || x2 > 127 || y1 < 0 || y1 > 55 || y2 < 0 || y2 > 55) {
        fprintf(stderr, "drawing outside the screen: %d,%d %d,%d\n", x1, y1, x2, y2);
        exit(2);
    }
    plot_line(x1, y1, x2, y2);
}
/* The record log: 8-byte records, newest first after the app's queue. */
static int32_t m_rec_log(uint8_t op, uint32_t arg, void *rec)
{
    radio_t *r = cur;
    const int q = r->queue ? *r->queue->count : 0;
    switch (op) {
    case APP_LOG_OPEN:
        if (arg != 8u) { fprintf(stderr, "rec_log: %u-byte records\n", arg); exit(2); }
        r->queue = rec;
        break;
    case APP_LOG_FLUSH:
        while (*r->queue->count) {
            if (r->nlog == 64) { fprintf(stderr, "rec_log full\n"); exit(2); }
            memcpy(r->log[r->nlog++], r->queue->rec[--*r->queue->count], 8);
        }
        break;
    case APP_LOG_READ:
        if ((int)arg >= r->nlog + q) return APP_LOG_BAD_ARG;
        memcpy(rec, (int)arg < q ? r->queue->rec[arg] : r->log[r->nlog - 1 - ((int)arg - q)], 8);
        return 8;
    default: break;
    }
    return r->nlog + (r->queue ? *r->queue->count : 0);
}
static void m_led(bool on) { (void)on; }
static void m_display_clear(void) { ntexts = 0; memset(cur->fb, 0, sizeof cur->fb); }
static void m_status_clear(void) { memset(cur->status, 0, sizeof cur->status); }
static void m_print(const char *s, uint8_t a, uint8_t b, uint8_t c)
{
    if (strlen(s) > 18 || c > 6) { fprintf(stderr, "text too long: \"%s\"\n", s); exit(2); }
    text('n', s, a, b, c);
    if (!a && !b && c == 1) snprintf(res->history, sizeof res->history, "%s", s);
}
static void m_print_tiny(const char *s, uint8_t x, uint8_t y, bool sb, bool fill)
{ (void)fill; text(sb ? 's' : 't', s, x, 0, y); }
static void m_play_tone(uint16_t hz, uint16_t ms)
{
    (void)hz;
    cur->armed = false;            /* the tone reprograms the BK4819: deaf */
    m_delay(ms);
}
static void m_prepare_tone(void) { cur->armed = false; }        /* deaf too */
static void m_audio_path(bool on) { cur->amp = on; if (on) cur->notes++; }
static void m_cfg_load(uint8_t *b, uint8_t n) { memset(b, 0xFF, n); }
static void m_cfg_save(const uint8_t *b, uint8_t n) { (void)b; (void)n; }
static uint8_t m_tx_state(void)
{
    if (cur->amp) { fprintf(stderr, "transmitting during a sound\n"); exit(2); }
    return 0;
}
static void m_boot_callsign(char *buf, uint8_t len)
{
    memset(buf, 0, len);
    strncpy(buf, cur->call, len - 1u);
}
static int8_t m_nav_dir(uint8_t k) { return k == APP_KEY_UP ? 1 : k == APP_KEY_DOWN ? -1 : 0; }
static char *m_append_u32(char *d, uint32_t u)
{
    char t[11]; int n = 0;
    do { t[n++] = (char)('0' + u % 10u); u /= 10u; } while (u);
    while (n) *d++ = t[--n];
    *d = 0;
    return d;
}

static uint16_t m_bk_read(uint8_t reg)
{
    radio_t *r = cur;
    switch (reg) {
    case 0x0C:                                  /* interrupt pending */
        if (r->tx_on) return r->now >= r->tx_end;
        return r->rx_pending;
    case 0x02:                                  /* interrupt flags   */
        if (!r->rx_pending) return 0;
        if (BAL_FRAME_LEN / 2 - r->rx_avail > 4) {
            r->rx_avail += 4;
            return 1u << 12;                    /* FIFO almost full  */
        }
        r->rx_avail = BAL_FRAME_LEN / 2;
        r->rx_pending = false;
        return 1u << 13;                        /* RX finished       */
    case 0x5F: {                                /* RX FIFO           */
        if (r->rx_pos >= BAL_FRAME_LEN / 2) return 0;
        const unsigned i = 2u * r->rx_pos++;
        return (uint16_t)(r->rx_frame[i] | r->rx_frame[i + 1] << 8);
    }
    case 0x0B:
        return r->crc_bad ? 0x0010u : 0u;
    default:
        return r->regs[reg];
    }
}

static void m_bk_write(uint8_t reg, uint16_t v)
{
    radio_t *r = cur;
    r->regs[reg] = v;
    if (reg == 0x5F) {
        if (r->ntx < BAL_FRAME_LEN / 2) r->txfifo[r->ntx++] = v;
        return;
    }
    if (reg != 0x59) return;
    if (v & 0x2000u) {                          /* frames go unscrambled */
        fprintf(stderr, "FSK scrambler turned on (REG_59 = %04x)\n", v);
        exit(2);
    }
    if (v & 0x8000u) r->ntx = 0;                /* clear TX FIFO */
    if (v & 0x0800u) {                          /* FSK TX enable */
        if (nair >= MAX_AIR) { fprintf(stderr, "too many frames\n"); exit(2); }
        air_t *a = &air[nair++];
        a->from = r->id;
        a->start = r->now;
        a->end = r->now + AIR_MS;
        a->done = false;
        for (unsigned i = 0; i < BAL_FRAME_LEN / 2; i++) {
            a->f[2 * i] = (uint8_t)r->txfifo[i];
            a->f[2 * i + 1] = (uint8_t)(r->txfifo[i] >> 8);
        }
        r->tx_on = true;
        r->tx_end = a->end;
        r->armed = false;
        res->tx_frames[r->id]++;
        res->tx_ms[r->id] += AIR_MS;
        if ((a->f[BAL_O_TYPE] & 15u) == BAL_T_INVITE) res->invites++;
        if ((a->f[BAL_O_TYPE] & 15u) == BAL_T_PING) res->pings++;
    } else if (v & 0x1000u) {                   /* FSK RX enable */
        r->armed = true;
        r->armed_since = r->now;
        r->rx_avail = r->rx_pos = 0;
        r->rx_pending = false;
    } else {                                    /* reset, clear FIFOs */
        r->armed = false;
        r->tx_on = false;
    }
}

/* Frames that ended by now reach r if it listened from their start. */
static void deliver(radio_t *r)
{
    for (int i = 0; i < nair; i++) {
        air_t *a = &air[i];
        if (a->done || a->from == r->id || a->end > r->now) continue;
        a->done = true;
        if (r->done || r->frozen || !r->armed || r->armed_since > a->start || r->rx_pending) {
            res->dropped_deaf++;
            continue;
        }
        if (chan_rand() < S->loss) { res->dropped_loss++; continue; }
        memcpy(r->rx_frame, a->f, BAL_FRAME_LEN);
        r->crc_bad = chan_rand() < S->corrupt;
        if (r->crc_bad) { r->rx_frame[7] ^= 0x10; res->corrupted++; }
        else res->delivered++;
        r->rx_pending = true;
        r->rx_avail = r->rx_pos = 0;
        if (verbose)
            printf("  %7u ms  %c -> %c  type %u seq %u%s\n", a->end, 'A' + a->from,
                   'A' + r->id, a->f[BAL_O_TYPE] & 15u, a->f[BAL_O_SEQ],
                   r->crc_bad ? " (CRC error)" : "");
    }
}

/* ======================= the bots ======================= */

/* Best shot for the shooter by brute force with the portable core, then
 * spoiled a little so that a match lasts a few turns. */
static void plan(radio_t *r, const bal_game_t *gm)
{
    const uint8_t me = gm->turn & 1u, them = me ^ 1u;
    int best = -1000;
    r->aim_a = 45; r->aim_p = 60;
    for (int a = 5; a <= 175; a += 2) {
        for (int p = 20; p <= 100; p += 2) {
            bal_game_t t = *gm;
            bal_shot_t s;
            uint8_t st;
            bal_fire(&t, &s, (uint8_t)a, (uint8_t)p, BAL_SHELL, 0);
            while ((st = bal_step(&t, &s)) == BAL_FLYING) {}
            if (st != BAL_IMPACT) continue;
            bal_explode(&t, s.x >> 8, s.y >> 8, BAL_SHELL);
            const int score = (gm->hp[them] - t.hp[them]) - 2 * (gm->hp[me] - t.hp[me]);
            if (score > best) { best = score; r->aim_a = (uint8_t)a; r->aim_p = (uint8_t)p; }
        }
    }
    r->aim_a = (uint8_t)(r->aim_a + (int)(m_rand() % 9u) - 4);
    r->aim_p = (uint8_t)(r->aim_p + (int)(m_rand() % 7u) - 3);
    if (r->aim_p < 1) r->aim_p = 1;
    if (r->aim_p > BAL_POWER_MAX) r->aim_p = BAL_POWER_MAX;
    if (r->aim_a > 180) r->aim_a = 180;
    /* A weapon with rounds left, and a little drive, at random. */
    r->want = (int)(m_rand() % 4u);
    if (r->want && !gm->ammo[me][r->want - 1]) r->want = 0;
    r->moves = (int)(m_rand() % 6u);
    r->dir = m_rand() & 1u ? 1 : -1;
    if (quit_roll && r->id) { r->moves = 25; r->dir = gm->tank_x[1] > 94 ? -1 : 1; }
}

static uint8_t decide(radio_t *r, const sim_view_t *v)
{
    const bool guest = r->id == 1;
    if (v->bye) res->bye_seen = true;
    if (v->state != SIM_ST_OVER) r->seen_over = false;
    if (v->no_player) res->no_player = true;
    if (v->desync) res->desync = true;

    if (r->think > 0) { r->think--; return APP_KEY_INVALID; }

    if (v->lost) {                       /* LINK LOST: MENU resends */
        if (!r->lost_since) {
            r->lost_since = r->now ? r->now : 1;
            res->lost_seen = true;
            if (!res->lost_after_ms) res->lost_after_ms = r->now;
            if (v->state == SIM_ST_OVER) res->lost_at_over = true;
        }
        if (S->guest_die_turn >= 0) {    /* nobody to talk to: give up */
            r->leaving = true;
            return APP_KEY_EXIT;
        }
        if (r->now - r->lost_since < 2000) return APP_KEY_INVALID;
        r->lost_since = 0;
        res->resends++;
        return APP_KEY_MENU;
    }

    switch (v->state) {
    case SIM_ST_TITLE:
        return APP_KEY_MENU;
    case SIM_ST_LEVEL:
        return (uint8_t)(APP_KEY_1 + S->seed % 3u);
    case SIM_ST_HISTORY:
        r->seen_history = true;
        return APP_KEY_EXIT;
    case SIM_ST_MENU:
        if (S->solo && !guest) {
            if (!r->left_menu) { r->left_menu = true; return APP_KEY_4; }
            return r->seen_history ? APP_KEY_EXIT : APP_KEY_5;
        }
        if (r->left_menu || r->leaving || (guest && S->guest_absent)) {
            if (guest && S->guest_absent && !r->left_menu && R[0].started && !R[0].done)
                return APP_KEY_INVALID;  /* stay idle while A hosts */
            r->leaving = true;
            return APP_KEY_EXIT;
        }
        if (guest && r->now < S->guest_start_ms) return APP_KEY_INVALID;
        r->left_menu = true;
        r->started = true;
        return guest ? APP_KEY_3 : APP_KEY_2;
    case SIM_ST_SEARCH:
        return v->invited ? APP_KEY_MENU : APP_KEY_INVALID;
    case SIM_ST_AIM: {
        const int turn = v->game.turn;
        if (guest && S->guest_bye_turn >= 0 && turn >= S->guest_bye_turn) {
            r->leaving = true;
            return APP_KEY_EXIT;
        }
        if (r->plan_turn != turn) {
            r->plan_turn = turn;
            plan(r, &v->game);
            r->think = 50 + (int)(m_rand() % 250u);   /* 0.5 to 3 s */
            return APP_KEY_INVALID;
        }
        if (r->moves > 0) { r->moves--; return r->dir > 0 ? APP_KEY_9 : APP_KEY_7; }
        if (v->weapon != r->want) return APP_KEY_5;
        if (v->angle < r->aim_a) return APP_KEY_4;
        if (v->angle > r->aim_a) return APP_KEY_6;
        if (v->power < r->aim_p) return APP_KEY_UP;
        if (v->power > r->aim_p) return APP_KEY_DOWN;
        res->turns++;
        return APP_KEY_MENU;
    }
    case SIM_ST_FLY:
        if (quit_roll != 1 || !guest || v->shooter != v->me ||
            r->wait++ < 45) return APP_KEY_INVALID;    /* ~0.5 s: after the ACK */
        r->leaving = true;
        return APP_KEY_EXIT;
    case SIM_ST_OVER:
        if (!r->seen_over) {
            r->seen_over = true;
            r->plan_turn = -1;
            if (!v->bye) {
                res->over[r->id] = true;
                res->final[res->ended[r->id]++][r->id] = v->game;
            }
            /* 15 s on the last result screen, 3 on the others */
            r->wait = res->ended[r->id] < S->matches && !v->bye ? 300 : 1500;
        }
        if (r->wait > 0) { r->wait--; return APP_KEY_INVALID; }
        if (res->ended[r->id] >= S->matches || v->bye) return APP_KEY_EXIT;
        /* A rematch: A asks, or B, or both at the same time. */
        if (v->asked || (!S->solo && S->seed % 3u == (guest ? 0u : 1u))) return APP_KEY_INVALID;
        return APP_KEY_MENU;
    default:
        return APP_KEY_INVALID;
    }
}

/* The other player's tank drives one column at a time to where it fires, no
 * shot leaves once the match is over or left, and only MENU fires. */
static void watch(radio_t *r)
{
    sim_view_t v;
    r->view(&v);
    const uint8_t was = r->seen_state, x = v.game_valid ? v.game.tank_x[v.shooter] : 0;
    if (v.state == SIM_ST_AIM && was != SIM_ST_AIM) r->key = APP_KEY_INVALID;
    if (v.state == SIM_ST_FLY && was == SIM_ST_AIM && r->key != APP_KEY_MENU) {
        fprintf(stderr, "a shot left without MENU\n");
        exit(2);
    }
    if (v.state == SIM_ST_FLY && (was == SIM_ST_OVER || was <= SIM_ST_JOINING)) {
        fprintf(stderr, "a shot left after the match\n");
        exit(2);
    }
    if (r->rolling && (v.state == SIM_ST_OVER || v.state == SIM_ST_MENU)) cut[quit_roll]++;
    r->rolling = false;
    if (was == SIM_ST_REMOTE && (v.state == SIM_ST_REMOTE || v.state == SIM_ST_FLY) &&
        v.game.turn == r->seen_turn && x != r->seen_x) {
        if (abs(x - r->seen_x) != 1 || v.state == SIM_ST_FLY) {
            fprintf(stderr, "the other tank jumped from %u to %u\n", r->seen_x, x);
            exit(2);
        }
        rolled++;
        r->rolling = true;
        if (quit_roll == 2 && !r->id) {         /* EXIT, now */
            r->key = APP_KEY_EXIT;
            r->hold = 2;
            r->gap = 2;
        }
    }
    r->seen_state = v.state;
    r->seen_x = x;
    if (v.game_valid) r->seen_turn = v.game.turn;
}

static uint8_t m_get_key(void)
{
    radio_t *r = cur;
    watch(r);
    if (r->hold > 0) { r->hold--; return r->key; }
    if (r->gap > 0) { r->gap--; return APP_KEY_INVALID; }
    sim_view_t v;
    r->view(&v);
    if (verbose && v.state != r->last_state) {
        printf("  %7u ms  %c state %u -> %u\n", r->now, 'A' + r->id, r->last_state, v.state);
        r->last_state = v.state;
    }
    if (r->id == 1 && S->guest_die_turn >= 0 && v.game_valid &&
        v.game.turn >= S->guest_die_turn) {
        r->frozen = true;                     /* battery pulled */
        return APP_KEY_INVALID;
    }
    const uint8_t k = decide(r, &v);
    /* No key: now and then the pulse that a K-plug cable puts on PTT. */
    if (k == APP_KEY_INVALID) return ++r->idle % 37u ? k : APP_KEY_PTT;
    r->key = k;
    r->hold = 1;                              /* down for 2 ticks */
    r->gap = 2;
    return k;
}

/* ======================= scheduler ======================= */

static void entry(int i)
{
    R[i].main(&R[i].api);
    R[i].done = true;
    if (R[i].amp || !R[i].notes) { fprintf(stderr, "sound left on, or never on\n"); exit(2); }
}

static void setup_radio(int i)
{
    radio_t *r = &R[i];
    char *stack = r->stack;
    memset(r, 0, sizeof *r);
    r->stack = stack ? stack : malloc(STACK_SIZE);
    r->id = i;
    r->call = i ? "F4BBB" : "F4AAA";
    r->main = i ? app_main_b : app_main_a;
    r->view = i ? sim_view_b : sim_view_a;
    r->rng = S->seed * 2654435761u + (uint32_t)i * 40503u + 1u;
    r->plan_turn = -1;
    r->regs[0x5A] = SYNC0;
    r->regs[0x5B] = SYNC1;
    r->now = (uint32_t)i * 7u;                /* not quite in step */
    app_api_t *a = &r->api;
    a->abi_major = APP_ABI_MAJOR;
    a->api_level = APP_API_LEVEL;
    a->api_size = sizeof *a;
    a->fb = r->fb;
    a->status_line = r->status;
    a->display_clear = m_display_clear;
    a->status_clear = m_status_clear;
    a->draw_line = m_draw;
    a->draw_rect = m_draw;
    a->print_bold = m_print;
    a->print_normal = m_print;
    a->print_tiny = m_print_tiny;
    a->blit_full = m_blit_full;
    a->blit_status = m_noop;
    a->get_key = m_get_key;
    a->delay_ms = m_delay;
    a->play_tone = m_play_tone;
    a->prepare_tone = m_prepare_tone;
    a->audio_path = m_audio_path;
    a->tones_off_rx = m_noop;
    a->cfg_load = m_cfg_load;
    a->cfg_save = m_cfg_save;
    a->led = m_led;
    a->bk_read = m_bk_read;
    a->bk_write = m_bk_write;
    a->backlight_on = m_noop;
    a->backlight_update = m_noop;
    a->tx_state = m_tx_state;
    a->tx_set_params = m_noop;
    a->tx_end = m_noop;
    a->my_call = m_boot_callsign;
    a->leaf_load = i ? sim_load_b : sim_load_a;
    a->rec_log = m_rec_log;
    a->nav_dir = m_nav_dir;
    a->ticks_ms = m_ticks;
    a->rand32 = m_rand;
    a->asset_read = m_asset_read;
    a->append_u32 = m_append_u32;
    (i ? sim_reset_b : sim_reset_a)();
    getcontext(&r->ctx);
    r->ctx.uc_stack.ss_sp = r->stack;
    r->ctx.uc_stack.ss_size = STACK_SIZE;
    r->ctx.uc_link = &sched_ctx;
    makecontext(&r->ctx, (void (*)(void))entry, 1, i);
}

static void run(const scenario_t *sc, result_t *out)
{
    S = sc;
    res = out;
    memset(res, 0, sizeof *res);
    nair = 0;
    chan_rng = sc->seed * 0x2545F4914F6CDD1Dull + 7u;
    for (int i = 0; i < NRADIO; i++) setup_radio(i);
    for (;;) {
        radio_t *next = NULL;
        for (int i = 0; i < NRADIO; i++)
            if (!R[i].done && !R[i].frozen && (!next || R[i].now < next->now)) next = &R[i];
        if (!next) break;
        if (next->now > sc->limit_ms) { res->timeout = true; break; }
        deliver(next);
        cur = next;
        swapcontext(&sched_ctx, &next->ctx);
        cur = NULL;
    }
    res->end_ms = 0;
    res->sync_restored = true;
    for (int i = 0; i < NRADIO; i++) {
        res->finished[i] = R[i].done;
        if (R[i].now > res->end_ms) res->end_ms = R[i].now;
        if (R[i].done && (R[i].regs[0x5A] != SYNC0 || R[i].regs[0x5B] != SYNC1))
            res->sync_restored = false;
    }
}

/* ======================= scenarios ======================= */

static int failures;

static void check(bool ok, const char *scen, uint32_t seed, const char *what)
{
    if (ok) return;
    failures++;
    printf("FAIL  %-22s seed %-4u %s\n", scen, seed, what);
}

static void report_line(const char *name, int runs, const result_t *sum, uint32_t max_ms)
{
    const double airA = sum->end_ms ? 100.0 * sum->tx_ms[0] / sum->end_ms : 0;
    const double airB = sum->end_ms ? 100.0 * sum->tx_ms[1] / sum->end_ms : 0;
    printf("%-26s %4d %6u %6u %7u %6u %6u %6u %7.1f%% %6.1f%% %7.1f\n", name, runs,
           sum->turns, sum->resends, sum->delivered, sum->dropped_loss + sum->corrupted,
           sum->dropped_deaf, sum->tx_frames[0] + sum->tx_frames[1], airA, airB,
           max_ms / 1000.0);
}

static void accumulate(result_t *sum, const result_t *r)
{
    sum->turns += r->turns; sum->resends += r->resends;
    sum->delivered += r->delivered; sum->dropped_loss += r->dropped_loss;
    sum->corrupted += r->corrupted; sum->dropped_deaf += r->dropped_deaf;
    for (int i = 0; i < NRADIO; i++) { sum->tx_frames[i] += r->tx_frames[i]; sum->tx_ms[i] += r->tx_ms[i]; }
    sum->end_ms += r->end_ms;
}

/* Full matches: both radios must finish with the same final state. */
static void matches(const char *name, int runs, double loss, double corrupt)
{
    result_t sum, r;
    uint32_t max_ms = 0;
    int lost_at_over = 0;
    memset(&sum, 0, sizeof sum);
    for (int i = 0; i < runs; i++) {
        scenario_t sc = { name, (uint32_t)(i + 1), loss, corrupt,
                          (uint32_t)(i % 4) * 700u, -1, -1, false, 7200000u,
                          1 + i % MAX_MATCH, false };
        run(&sc, &r);
        accumulate(&sum, &r);
        if (r.end_ms > max_ms) max_ms = r.end_ms;
        lost_at_over += r.lost_at_over;
        check(!r.timeout, name, sc.seed, "timeout");
        check(r.over[0] && r.over[1], name, sc.seed, "a radio did not reach the end of the match");
        check(r.finished[0] && r.finished[1], name, sc.seed, "a radio did not exit");
        check(!r.desync, name, sc.seed, "DESYNC raised");
        check(!r.bye_seen, name, sc.seed, "unexpected BYE");
        for (int m = 0; m < sc.matches; m++) {
            check(r.ended[0] > m && r.ended[1] > m &&
                  !memcmp(&r.final[m][0], &r.final[m][1], sizeof r.final[m][0]), name, sc.seed,
                  "final game states differ");
            check(bal_winner(&r.final[m][0]) != BAL_NONE, name, sc.seed, "no winner");
        }
        check(r.sync_restored, name, sc.seed, "sync word not restored on exit");
    }
    report_line(name, runs, &sum, max_ms);
    if (lost_at_over)
        printf("      note: %d run(s) showed LINK LOST on the result screen\n", lost_at_over);
}

static void special(void)
{
    result_t r;
    scenario_t sc;
    int won = 0;

    /* Nobody joins: the host stops after 24 INVITEs, about 2 minutes. */
    sc = (scenario_t){ "host alone", 1, 0, 0, 0, -1, -1, true, 600000u, 1, false };
    run(&sc, &r);
    check(r.no_player, sc.name, 1, "NO PLAYER FOUND not shown");
    check(r.invites == 24, sc.name, 1, "not 24 INVITEs");
    check(r.tx_ms[0] < 24u * 400u, sc.name, 1, "too much air time");
    printf("%-26s INVITEs %u, host transmitted %.1f s, gave up after %.0f s\n",
           sc.name, r.invites, r.tx_ms[0] / 1000.0, r.end_ms / 1000.0);

    /* A late guest still finds the host within the 2 minutes. */
    sc = (scenario_t){ "late guest (100 s)", 2, 0.1, 0, 100000u, -1, -1, false, 3600000u, 1, false };
    run(&sc, &r);
    check(r.over[0] && r.over[1] && !memcmp(&r.final[0][0], &r.final[0][1], sizeof r.final[0][0]),
          sc.name, 2, "match not completed");
    printf("%-26s match completed: %s\n", sc.name, r.over[0] && r.over[1] ? "yes" : "no");

    /* The guest quits during the match: the host sees it. */
    sc = (scenario_t){ "guest quits (turn 3)", 3, 0, 0, 0, 3, -1, false, 3600000u, 1, false };
    run(&sc, &r);
    check(r.bye_seen, sc.name, 3, "BYE not seen by the host");
    printf("%-26s host saw it: %s\n", sc.name, r.bye_seen ? "yes" : "no");

    /* Someone leaves while the guest's tank drives on the host's screen: its
     * shot must not leave (watch).  A BYE may get lost: nobody acknowledges it. */
    for (quit_roll = 1; quit_roll <= 2; quit_roll++)
        for (uint32_t seed = 1; seed <= 12u; seed++) {
            sc = (scenario_t){ "quit during a drive", seed, 0, 0, 0, -1, -1, false, 120000u, 1, false };
            run(&sc, &r);
        }
    quit_roll = 0;
    check(cut[1] && cut[2], sc.name, 0, "no drive was interrupted");
    printf("%-26s 24 matches, drives cut short: %u by a BYE, %u by EXIT\n", sc.name, cut[1], cut[2]);

    /* The guest dies while the host's shot waits for its ACK. */
    sc = (scenario_t){ "guest dies, host's turn", 4, 0, 0, 0, -1, 2, false, 600000u, 1, false };
    run(&sc, &r);
    check(r.lost_seen, sc.name, 4, "host never reported LINK LOST");
    printf("%-26s host LINK LOST: %s\n", sc.name, r.lost_seen ? "yes" : "no");

    /* The guest dies while it is its own turn: the host has nothing pending. */
    sc = (scenario_t){ "guest dies, guest's turn", 5, 0, 0, 0, -1, 1, false, 600000u, 1, false };
    run(&sc, &r);
    check(r.lost_seen && r.lost_after_ms < 120000u, sc.name, 5, "host still waits for the shot");
    printf("%-26s host LINK LOST after %.0f s\n", sc.name, r.lost_after_ms / 1000.0);

    /* The bot, each level: two matches, then the history. */
    for (uint32_t seed = 1; seed <= 12u; seed++) {
        sc = (scenario_t){ "against the bot", seed, 0, 0, 0, -1, -1, true, 3600000u, 2, true };
        run(&sc, &r);
        check(r.ended[0] == 2 && r.finished[0], sc.name, seed, "two matches not played");
        check(!r.tx_frames[0], sc.name, seed, "transmitted");
        int w[3] = { 0, 0, 0 };
        for (int m = 0; m < 2; m++) {
            const uint8_t win = bal_winner(&r.final[m][0]);  /* sides swap: us = m */
            w[win == BAL_DRAW ? 2 : win != m]++;
        }
        char want[32];
        snprintf(want, sizeof want, "BOT    W%d L%d D%d", w[0], w[1], w[2]);
        check(!strcmp(want, r.history), sc.name, seed, "wrong history");
        won += w[0];
        if (seed == 12u)
            printf("%-26s 24 matches, %d won; history: \"%s\"\n", sc.name, won, r.history);
    }
}

static void on_crash(int sig, siginfo_t *si, void *ctx)
{
    const ucontext_t *uc = ctx;
    void *pc = (void *)uc->uc_mcontext.gregs[REG_RIP];
    fprintf(stderr, "simulator crashed (signal %d at %p, address %p), radio %c at %u ms\n",
            sig, pc, si->si_addr, cur ? 'A' + cur->id : '-', cur ? cur->now : 0u);
    backtrace_symbols_fd(&pc, 1, 2);
    _exit(3);
}

int main(int argc, char **argv)
{
    static char altstack[64 * 1024];
    stack_t ss = { .ss_sp = altstack, .ss_size = sizeof altstack };
    sigaltstack(&ss, NULL);
    struct sigaction sa = { .sa_sigaction = on_crash, .sa_flags = SA_ONSTACK | SA_SIGINFO };
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    setvbuf(stdout, NULL, _IOLBF, 0);
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    FILE *f = fopen("ballistic_assets.bin", "rb");
    if (!f) { fprintf(stderr, "ballistic_assets.bin not found\n"); return 2; }
    assets_len = fread(assets, 1, sizeof assets, f);
    fclose(f);

    if (argc > 2 && !strcmp(argv[1], "-s")) {
        shots = fopen(argv[2], "wb");
        if (!shots) return 2;
        result_t r;
        scenario_t sc = { "screens", argc > 3 ? (uint32_t)atoi(argv[3]) : 1u, 0, 0, 0,
                          -1, -1, true, 3600000u, 2, true };
        run(&sc, &r);
        return fclose(shots) != 0;
    }
    if (verbose) {          /* sim -v [loss corrupt seed]: one match, traced */
        const double loss = argc > 2 ? atof(argv[2]) : 0.1;
        const double corrupt = argc > 3 ? atof(argv[3]) : 0.02;
        const int seed = argc > 4 ? atoi(argv[4]) : 1;
        result_t r;
        scenario_t sc = { "traced", (uint32_t)seed, loss, corrupt,
                          (uint32_t)((seed - 1) % 4) * 700u, -1, -1, false, 7200000u,
                          1 + (seed - 1) % MAX_MATCH, false };
        printf("loss %.2f, CRC errors %.2f, seed %d\n", loss, corrupt, seed);
        run(&sc, &r);
        printf("end %.1f s, timeout %d, over %d/%d, states %u/%u\n", r.end_ms / 1000.0,
               r.timeout, r.over[0], r.over[1], R[0].last_state, R[1].last_state);
        return 0;
    }
    printf("%-26s %4s %6s %6s %7s %6s %6s %6s %8s %7s %7s\n", "scenario", "runs", "shots",
           "resend", "frames", "lost", "deaf", "sent", "air A", "air B", "max s");
    matches("clean channel", 20, 0.0, 0.0);
    matches("10% loss", 50, 0.10, 0.0);
    matches("20% loss, 2% CRC errors", 50, 0.20, 0.02);
    matches("40% loss, 5% CRC errors", 30, 0.40, 0.05);
    check(rolled, "drives", 0, "the other tank never drove");
    printf("%-26s %u columns seen, one at a time\n", "drives replayed", rolled);
    puts("");
    special();
    puts("");
    if (failures) { printf("%d check(s) FAILED\n", failures); return 1; }
    puts("OK: every check passed");
    return 0;
}
