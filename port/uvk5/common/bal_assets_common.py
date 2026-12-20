# Shared by the two Ballistic apps' gen_assets.py: the BK4819 FSK register
# sequences (the firmware's BEAM/AirCopy modem settings: FSK 1200 bauds, CRC
# on) with a 24-byte packet (BAL_FRAME_LEN) and, unlike AirCopy, the FSK
# scrambler off (REG_59 bit 13): the data bytes go on the air as they are, so
# any 1200-baud FSK decoder reads them (doc/PROTOCOL.md, tools/bal_decode.py).

def add_fsk_sequences(a):
    SEQ_DELAY = 0xFF
    a.const("SEQ_DELAY", SEQ_DELAY)

    def seq(name, pairs):
            a.u16(name, [w for pair in pairs for w in pair])

    RESET = [                       # BK4819_ResetFSK
        (0x3F, 0x0000),             # disable interrupts
        (0x59, 0x0068),             # sync length 4 bytes, 7 byte preamble
        (SEQ_DELAY, 30),
        (0x30, 0x0000),             # BK4819_Idle
    ]
    seq("SEQ_RESET", RESET)
    SETUP = [                       # BK4819_SetupAircopy
        (0x70, 0x00C3),             # enable Tone2, tuning gain 48
        (0x72, 0x3065),             # Tone2 baudrate 1200
        (0x58, 0x00C1),             # FSK enable, 1.2K RX bandwidth, TX/RX FSK 1.2K
        (0x5C, 0x5665),             # enable CRC
        (0x5D, (24 - 1) << 8),      # FSK data length 24 bytes (BAL_FRAME_LEN)
        (0x5E, 0x3204),
        # Sync word, set explicitly: left alone, it is whatever the BK4819
        # last held (the firmware's MDC roger writes 55 55 55 AA there), and
        # two radios that disagree on it never hear each other.  1ACFFC1D is
        # the CCSDS attached sync marker: low autocorrelation, unlike the
        # AA/55 preamble.
        (0x5A, 0x1ACF),             # sync bytes 0-1
        (0x5B, 0xFC1D),             # sync bytes 2-3
    ]
    seq("SEQ_SETUP", SETUP + RESET) # before a transmission
    # SETUP, then BK4819_ResetFSK + BK4819_PrepareFSKReceive: (re)arm the
    # receiver, after a transmission, a tone or a received frame.
    seq("SEQ_ARM", SETUP + RESET + [
        (0x02, 0x0000),
        (0x3F, 0x0000),
        (0x37, 0x9F1F),             # BK4819_RX_TurnOn
        (0x30, 0x0000),
        (0x30, 0xBFF1),
        (0x3F, 0x3000),             # FSK RX finished | FIFO almost full interrupts
        (0x59, 0x4068),             # clear RX FIFO
        (0x59, 0x1068),             # FSK RX enable, scrambler off
    ])
    seq("SEQ_TX_LOAD", [            # BK4819_SendFSKData, before the FIFO fill
        (SEQ_DELAY, 30),
        (0x3F, 0x8000),             # FSK TX finished interrupt
        (0x59, 0x8068),             # clear TX FIFO
        (0x59, 0x0068),
    ])
    seq("SEQ_TX_GO", [              # BK4819_SendFSKData, after the FIFO fill
        (SEQ_DELAY, 20),
        (0x59, 0x0868),             # FSK TX enable, scrambler off
    ])
    seq("SEQ_TX_END", [             # BK4819_SendFSKData tail + PA bias off
        (0x02, 0x0000),
        (SEQ_DELAY, 30),
    ] + RESET + [
        (0x36, 0x0088),             # BK4819_SetupPowerAmplifier(0, 0)
    ])
