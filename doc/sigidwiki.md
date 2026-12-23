# Draft: Signal Identification Wiki page

A draft for a page on the [Signal Identification Wiki](https://www.sigidwiki.com/),
where listeners look up signals they do not know. Submit it once Ballistic has
been heard on the air: the wiki wants a real audio sample and a waterfall
screenshot, and the values marked *to measure* come from that recording.

The page uses the wiki's `{{SigInfo}}` box; check the field names against a
current page before pasting.

---

```
{{SigInfo
|imagename=Ballistic_waterfall.png
|desc=Ballistic, a two-player artillery game for UV-K5 / UV-K1 radios (F4HWN firmware): short 1200-baud FSK bursts carrying shots, acknowledgements and invitations.
|frequencies=
|frequency=VHF/UHF amateur bands (any frequency the players choose, usually a data segment)
|mode=NFM
|modulation=FSK
|baud=1200
|emission_designator=F1D (to confirm)
|bandwidth=to measure (12.5 kHz channel)
|location=Worldwide (amateur radio)
|audiosample=Ballistic.mp3
}}

== Description ==
'''Ballistic''' is an open-source, turn-based artillery game for two licensed
radio amateurs, played between two Quansheng UV-K5 or UV-K1 handhelds running
the F4HWN firmware (as an overlay app). Each radio transmits only short bursts:
an invitation while it waits for a player, then each player's shot and the
acknowledgements.

The bursts use the radio's BK4819 FSK modem, the same settings as the
firmware's AirCopy, without its scrambler:

* 2-FSK on the FM carrier, 1200 baud
* 7-byte preamble (AA/55), 4-byte sync word 1A CF FC 1D
* 24-byte frame, then a 2-byte hardware CRC; about 0.25 s per burst

== Identification ==
Every frame starts with the byte 0xBA and carries the sender's callsign in
ASCII. Invitations (INVITE) and replies (JOIN) also carry the ASCII tag
"BAL" plus the version, for example <code>BAL0.4</code>.

Typical pattern:
* while hosting: one burst every 5 to 5.5 seconds, for at most 2 minutes;
* during a game: a burst from one station (the shot), a burst from the other
  about 0.2 s later (the acknowledgement), then silence while the next player
  aims (seconds to minutes, with a short exchange every 45 s); repeats up to 6 times on a lossy channel.

== Decoding ==
The frames are neither encrypted nor scrambled. Record the NFM audio (or
discriminator output, de-emphasis off) to a WAV file and run the decoder from
the project:

<pre>
python3 tools/bal_decode.py recording.wav
    0.37 s  F4ABC  INVITE session 5a17 seq   1  seed c0ffee42 game v2 tag BAL0.4
    2.46 s  F4ABC  SHOT   session 5a17 seq   3  turn 0 angle 45 power 60 hash 1694 weapon 0 x 21 fuel 30
</pre>

== Links ==
* Source code, protocol specification and decoder: https://github.com/Antjac/ballistic
* Protocol: https://github.com/Antjac/ballistic/blob/main/doc/PROTOCOL.md

[[Category:Amateur Radio]]
[[Category:FSK]]
[[Category:Games]]
```
