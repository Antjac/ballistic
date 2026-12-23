/* The radio side of tests/usb_test.py: the real ballistic_app.c, built with
 * BAL_USB, against a mock firmware whose USB serial port is a pair of pipes.
 *
 * Virtual time, in lock step with the test: each delay_ms() writes
 *   u32 now, u8 app state, u16 n, n bytes sent to the PC     on stdout, reads
 *   u16 n, n bytes received from the PC                      on stdin.
 * A bot presses the keys: hosts or joins, plays a match and a rematch, exits.
 * stderr gets "winner me hash" for each match, then "desync lost bye".
 *
 * Usage: usb_radio host|join seed quit_turn(-1: never)   (native byte order)
 */
#include <stdio.h>
#include <stdlib.h>
#define BAL_USB
#define SIM_ID a
#include "app_inst.inc"

static app_api_t api;
static uint8_t fb[8][128], status[128], assets[4096], ring[256], out[4096];
static size_t assets_len;
static uint32_t now, rng, total, taken;
static unsigned nout;
static bool hosting, left_menu, reported, lost, bye;
static int played;
static int quit_turn, over_wait = 300;

static void need(bool ok, const char *what)
{
    if (!ok) { fprintf(stderr, "%s\n", what); exit(2); }
}

static void m_delay(uint32_t ms)
{
    uint8_t in[65536];
    uint16_t n = (uint16_t)nout;
    now += ms;
    fwrite(&now, 4, 1, stdout); fwrite(&g.state, 1, 1, stdout);
    fwrite(&n, 2, 1, stdout); fwrite(out, 1, n, stdout);
    fflush(stdout);
    nout = 0;
    need(fread(&n, 2, 1, stdin) == 1 && fread(in, 1, n, stdin) == n, "test gone");
    for (unsigned i = 0; i < n; i++) ring[total++ & 255u] = in[i];
}

/* As the firmware: a 256-byte ring, dropped whole when lapped. */
static uint16_t m_serial_read(uint8_t port, void *buf, uint16_t len)
{
    need(port == APP_SERIAL_USB, "wrong serial port");
    if (total - taken >= sizeof ring) taken = total;
    uint16_t n = 0;
    while (n < len && taken != total) ((uint8_t *)buf)[n++] = ring[taken++ & 255u];
    return n;
}
static bool m_serial_write(uint8_t port, const void *buf, uint16_t len)
{
    need(port == APP_SERIAL_USB && nout + len <= sizeof out, "bad serial_write");
    memcpy(out + nout, buf, len);
    nout += len;
    return true;
}

static uint32_t m_ticks(void) { return now; }
static uint32_t m_rand(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}
static uint16_t m_asset_read(uint16_t off, void *buf, uint16_t len)
{
    need((size_t)off + len <= assets_len, "asset_read out of range");
    memcpy(buf, assets + off, len);
    return len;
}
static void m_noop(void) {}
static void m_draw(app_fb_t f, int16_t a, int16_t b, int16_t c, int16_t d, bool e)
{ (void)f; (void)a; (void)b; (void)c; (void)d; (void)e; }
static void m_clear(void) { memset(fb, 0, sizeof fb); }
static void m_sclear(void) { memset(status, 0, sizeof status); }
static void m_print(const char *s, uint8_t a, uint8_t b, uint8_t c)
{ (void)s; (void)a; (void)b; (void)c; }
static void m_tiny(const char *s, uint8_t a, uint8_t b, bool c, bool d)
{ (void)s; (void)a; (void)b; (void)c; (void)d; }
static void m_tone(uint16_t hz, uint16_t ms) { (void)hz; m_delay(ms); }
/* The USB variant may only drive the tone generator: mute and pitch. */
static void m_bk_write(uint8_t reg, uint16_t v)
{ (void)v; need(reg == 0x50u || reg == 0x71u, "modem register written"); }
static void m_amp(bool on) { (void)on; }
static void m_cfg_load(uint8_t *b, uint8_t n) { memset(b, 0xFF, n); }
static void m_cfg_save(const uint8_t *b, uint8_t n) { (void)b; (void)n; }
static void m_call(char *b, uint8_t n) { memset(b, 0, n); memcpy(b, "F4AAA", 5); }
static int32_t m_log(uint8_t op, uint32_t arg, void *rec)
{ (void)op; (void)arg; (void)rec; return APP_LOG_NO_AREA; }
static int8_t m_dir(uint8_t k) { return k == APP_KEY_UP ? 1 : k == APP_KEY_DOWN ? -1 : 0; }
static char *m_u32(char *d, uint32_t u) { return d + sprintf(d, "%u", (unsigned)u); }

/* The best shot, spoiled a little. */
static void plan(uint8_t *angle, uint8_t *power)
{
    const uint8_t me = g.gm->turn & 1u;
    int best = -1000;
    for (int a = 5; a <= 175; a += 2)
        for (int p = 20; p <= 100; p += 2) {
            bal_game_t t = *g.gm;
            bal_shot_t s;
            uint8_t st;
            bal_fire(&t, &s, (uint8_t)a, (uint8_t)p, BAL_SHELL, 0);
            while ((st = bal_step(&t, &s)) == BAL_FLYING) {}
            if (st != BAL_IMPACT) continue;
            bal_explode(&t, s.x >> 8, s.y >> 8, BAL_SHELL);
            const int score = (g.gm->hp[me ^ 1] - t.hp[me ^ 1]) - 2 * (g.gm->hp[me] - t.hp[me]);
            if (score > best) { best = score; *angle = (uint8_t)a; *power = (uint8_t)p; }
        }
    *angle = (uint8_t)(*angle + m_rand() % 7u - 3u);
    *power = (uint8_t)(*power + m_rand() % 5u - 3u);
    if (*power > BAL_POWER_MAX) *power = BAL_POWER_MAX;
}

static uint8_t press(void)
{
    static int planned = -1;
    static uint8_t a = 45, p = 60, want;
    static int moves;
    if (g.state == ST_OVER && bal_winner(g.gm) == BAL_NONE) { bye = true; return APP_KEY_EXIT; }
    if (g.state != ST_OVER) { reported = false; over_wait = 300; }
    if (g.lost) { lost = true; return APP_KEY_MENU; }
    switch (g.state) {
    case ST_TITLE: return APP_KEY_MENU;
    case ST_MENU:
        if (left_menu) return APP_KEY_EXIT;
        if (now < 7000u) return APP_KEY_INVALID;  /* let INVITEs pile up */
        left_menu = true;
        return hosting ? APP_KEY_2 : APP_KEY_3;
    case ST_SEARCH: return g.invited ? APP_KEY_MENU : APP_KEY_INVALID;
    case ST_AIM: {
        const uint8_t w = shooter();
        if (quit_turn >= 0 && g.gm->turn >= quit_turn) return APP_KEY_EXIT;
        if (planned != g.gm->turn) { planned = g.gm->turn; plan(&a, &p); moves = (int)(m_rand() % 6u); want = m_rand() & 3u; }
        if (moves > 0) { moves--; return want & 1u ? APP_KEY_9 : APP_KEY_7; }
        if (g.weapon != want && !(want && !g.gm->ammo[w][want - 1u])) return APP_KEY_5;
        if (g.angle[w] < a) return APP_KEY_4;
        if (g.angle[w] > a) return APP_KEY_6;
        if (g.power[w] < p) return APP_KEY_UP;
        if (g.power[w] > p) return APP_KEY_DOWN;
        return APP_KEY_MENU;
    }
    case ST_OVER:
        if (!reported) {
            reported = true;
            planned = -1;
            played++;
            fprintf(stderr, "%u %u %u ", bal_winner(g.gm), g.me, bal_hash(g.gm));
        }
        if (over_wait-- > 0 || g.asked) return APP_KEY_INVALID;
        return played < 2 ? APP_KEY_MENU : APP_KEY_EXIT;
    default: return APP_KEY_INVALID;
    }
}

static uint8_t m_get_key(void)
{
    static uint8_t phase;
    return ++phase % 3u ? APP_KEY_INVALID : press();
}

int main(int argc, char **argv)
{
    need(argc == 4, "usage: usb_radio host|join seed quit_turn");
    hosting = !strcmp(argv[1], "host");
    rng = (uint32_t)atoi(argv[2]) * 2654435761u + 1u;
    quit_turn = atoi(argv[3]);
    FILE *f = fopen("ballistic_assets.bin", "rb");
    need(f, "ballistic_assets.bin not found");
    assets_len = fread(assets, 1, sizeof assets, f);
    fclose(f);
    /* bk_read, tx_*: left NULL, the USB variant must not transmit. */
    api = (app_api_t){
        .fb = fb, .status_line = status, .display_clear = m_clear,
        .status_clear = m_sclear, .draw_line = m_draw, .draw_rect = m_draw,
        .print_bold = m_print, .print_normal = m_print, .print_tiny = m_tiny,
        .blit_full = m_noop, .blit_status = m_noop, .get_key = m_get_key,
        .delay_ms = m_delay, .play_tone = m_tone, .backlight_on = m_noop,
        .backlight_update = m_noop, .my_call = m_call, .bk_write = m_bk_write,
        .prepare_tone = m_noop, .audio_path = m_amp, .tones_off_rx = m_noop,
        .cfg_load = m_cfg_load, .cfg_save = m_cfg_save, .leaf_load = sim_load_a, .rec_log = m_log, .nav_dir = m_dir,
        .ticks_ms = m_ticks, .rand32 = m_rand, .asset_read = m_asset_read,
        .append_u32 = m_u32, .serial_read = m_serial_read,
        .serial_write = m_serial_write,
    };
    app_main_a(&api);
    m_delay(10);                                  /* the last bytes (BYE) */
    fprintf(stderr, "%d %d %d\n", g.desync, lost, bye);
    return 0;
}
