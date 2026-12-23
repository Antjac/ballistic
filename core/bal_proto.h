/* Ballistic - over-the-air frame format (PHY independent).
 *
 * Every frame is BAL_FRAME_LEN bytes, fixed size, multi-byte fields little
 * endian:
 *
 *   0      magic 0xBA
 *   1      (protocol version << 4) | type
 *   2..3   session id (chosen at random by the host)
 *   4      sequence number of the sender (wraps)
 *   5..10  sender callsign, ASCII, NUL padded (station identification)
 *   11..21 payload, padded with 0x55 (alternating bits: no long runs of
 *          identical bits on the air, which carries the bytes unscrambled)
 *   22..23 CRC-16/CCITT-FALSE of bytes 0..21
 *
 * Frames are handled in place, as byte arrays: the sender fills bytes 1..21
 * (the type in the low nibble of byte 1) and calls bal_frame_seal(); the
 * receiver calls bal_frame_open() and reads the fields at the BAL_O_* offsets.
 *
 * Frames are plain text in the clear: no encryption, no obfuscation (amateur
 * radio rules).  See doc/PROTOCOL.md.
 */
#ifndef BAL_PROTO_H
#define BAL_PROTO_H

#include <stdint.h>

#define BAL_FRAME_LEN  24u
#define BAL_MAGIC      0xBAu
#define BAL_PROTO_VER  2u
#define BAL_CALL_LEN   6u
#define BAL_PAYLOAD    11u
#define BAL_PAD        0x55u
#define BAL_TAG_LEN    6u   /* ASCII "BAL" + app version, e.g. "BAL0.4" */

#define BAL_O_TYPE     1u
#define BAL_O_SESSION  2u
#define BAL_O_SEQ      4u
#define BAL_O_CALL     5u
#define BAL_O_P        11u
#define BAL_O_CRC      22u

enum {
    BAL_T_INVITE = 1,   /* host -> all : seed u32, game version u8, tag     */
    BAL_T_JOIN   = 2,   /* guest -> host : the same as the INVITE's         */
    BAL_T_SHOT   = 3,   /* turn, angle, power u8, hash u16, weapon, x, fuel u8 */
    BAL_T_ACK    = 4,   /* acked seq u8, acked type u8                      */
    BAL_T_BYE    = 5,   /* leaving the game                                 */
    BAL_T_PING   = 6,   /* are you still there? (waiting for a shot)        */
    BAL_T_REMATCH = 7,  /* another match: seed u32; session + 1 from then on */
};

/* Set the magic, the version nibble and the CRC. */
void    bal_frame_seal(uint8_t f[BAL_FRAME_LEN]);
/* The frame's type (1..15), or 0 when it is not a valid frame of ours. */
uint8_t bal_frame_open(const uint8_t f[BAL_FRAME_LEN]);

#endif
