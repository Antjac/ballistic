/* Ballistic - frame sealing and checking.  See bal_proto.h. */
#include "bal_proto.h"
#include "bal_core.h"

void bal_frame_seal(uint8_t f[BAL_FRAME_LEN])
{
    f[0] = BAL_MAGIC;
    f[BAL_O_TYPE] = (uint8_t)((BAL_PROTO_VER << 4) | (f[BAL_O_TYPE] & 15u));
    const uint16_t crc = bal_crc16(0xFFFFu, f, BAL_O_CRC);
    f[BAL_O_CRC] = (uint8_t)crc;
    f[BAL_O_CRC + 1u] = (uint8_t)(crc >> 8);
}

uint8_t bal_frame_open(const uint8_t f[BAL_FRAME_LEN])
{
    if (f[0] != BAL_MAGIC || (f[BAL_O_TYPE] >> 4) != BAL_PROTO_VER)
        return 0;
    if (bal_crc16(0xFFFFu, f, BAL_O_CRC) !=
        (uint16_t)(f[BAL_O_CRC] | (f[BAL_O_CRC + 1u] << 8)))
        return 0;
    return f[BAL_O_TYPE] & 15u;
}
