/* Ballistic, leaf: the match history, by callsign. */
#include "ballistic.h"

#define ROWS 6u
#define LAST 60          /* matches read: READ walks the log for each */

/* The latest opponents, most recent first: callsign, won - lost - drawn. */
SHARED void hist_draw(void)
{
    LEAF_CHECK(LEAF_HIST);
    struct { char call[BAL_CALL_LEN]; uint8_t n[3]; } row[ROWS];
    uint8_t rows = 0;
    record_t r;
    int32_t n = A->rec_log(APP_LOG_COUNT, 0, NULL);
    if (n > LAST) n = LAST;
    for (int32_t i = 0; i < n; i++) {
        if (A->rec_log(APP_LOG_READ, (uint32_t)i, &r) < 0 || r.result > 2u) continue;
        uint8_t k = 0;
        for (; k < rows; k++) {
            uint8_t j = 0;
            while (j < BAL_CALL_LEN && row[k].call[j] == r.call[j]) j++;
            if (j == BAL_CALL_LEN) break;
        }
        if (k == ROWS) continue;
        if (k == rows) {
            rows++;
            copy(row[k].call, r.call, BAL_CALL_LEN);
            row[k].n[0] = row[k].n[1] = row[k].n[2] = 0;
        }
        row[k].n[r.result]++;
    }
    print_msg(rows ? MSG_MATCHES : MSG_NO_MATCH, 0);
    for (uint8_t k = 0; k < rows; k++) {
        static const char tag[3] = { 'W', 'L', 'D' };
        static const uint8_t from[3] = { 1, 0, 2 };
        char s[24], *o = s;
        for (uint8_t j = 0; j < BAL_CALL_LEN; j++)
            *o++ = row[k].call[j] ? row[k].call[j] : ' ';
        for (uint8_t j = 0; j < 3u; j++) {
            *o++ = ' ';
            *o++ = tag[j];
            o = A->append_u32(o, row[k].n[from[j]]);
        }
        *o = 0;
        A->print_normal(s, 0, 0, (uint8_t)(1u + k));   /* left aligned */
    }
}
