#!/usr/bin/env python3
# Ballistic assets: the texts (English, ASCII) and the BK4819 FSK
# register sequences.
#   ./gen_assets.py ballistic_assets.bin ballistic_assets.h
# With BAL_USB=1 in the environment: the USB variant, without the sequences.
import os, sys
sys.dont_write_bytecode = True
here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(here, ".."))
sys.path.insert(0, here)
from app_assets import Assets
from bal_assets_common import add_fsk_sequences
from title_art import add_title

USB = os.environ.get("BAL_USB") == "1"

a = Assets("BALLISTIC")
a.table("T_MSG", [            # indexed by the MSG_* enum of ballistic.h
    "PRESS MENU",             # MSG_PRESS
    "1 LOCAL 2 PLAYERS",      # MSG_LOCAL
    "2 HOST GAME",            # MSG_HOST
    "3 JOIN GAME",            # MSG_JOIN
    "4 VS BOT",               # MSG_BOT
    "5 HISTORY",              # MSG_HISTORY
    "1 EASY",                 # MSG_EASY
    "2 MEDIUM",               # MSG_MEDIUM
    "3 HARD",                 # MSG_HARD
    "WAITING PLAYER..",       # MSG_WAITING
    "SEARCHING GAME..",       # MSG_SEARCH
    "CONNECTING..",           # MSG_CONNECTING
    "MENU = JOIN",            # MSG_JOIN_KEY
    " TURN",                  # MSG_REMOTE: after the other player's callsign
    "YOU WIN !",              # MSG_WIN
    "YOU LOSE",               # MSG_LOSE
    "DRAW",                   # MSG_DRAW
    "PLAYER 1 WINS",          # MSG_P1
    "PLAYER 2 WINS",          # MSG_P2
    "LINK LOST: MENU",        # MSG_LOST
    "NO PC ON USB" if USB else "TX DENIED",   # MSG_TX_DENIED
    "NO CALLSIGN",            # MSG_NO_CALL
    " LEFT",                  # MSG_BYE: the same
    "DESYNC !",               # MSG_DESYNC
    "NO PLAYER FOUND",        # MSG_NO_PLAYER
    "MENU: REMATCH",          # MSG_AGAIN
    "REMATCH..",              # MSG_ASKING
    "HISTORY",                # MSG_MATCHES
    "NO MATCH YET",           # MSG_NO_MATCH
    "SHELL",                  # MSG_SHELL, then the other weapons in order
    "BIG",                    # MSG_BIG
    "TRIPLE",                 # MSG_TRIPLE
    "DRILL",                  # MSG_DRILL
])
if not USB:
    add_fsk_sequences(a)
add_title(a)
a.main()
