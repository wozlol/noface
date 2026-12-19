# Sound Engine SysEx

Noface build only. Same framing as `SYSEX_PROTOCOL.md`: `F0 7D 4D cmd payload F7`, 7-bit data bytes, ACK is `F0 7D 4D 7E originalCmd status checksum extraLo extraHi F7`. A unit without a sound engine ignores these commands and sends nothing, so Patchling shows the Sound row only after a SOUND_DATA reply.

## Channels

| Item | Value |
|---|---|
| Channels | 4, numbered 0-3 on the wire, Sound 1-4 on screen |
| Where they play | USB Host 1-4. The unit reports a device named `Sound 1` to `Sound 4` on those slots. A route to USB Host n plays Sound n on any MIDI channel |
| Source 0 | Synth Patch: an AMY patch number, 0-390 |
| Source 1 | Samples: up to 16 samples on the channel |
| One sample | plays pitched across the keys, root note as sent |
| 2 to 16 samples | a kit: each sample plays only on its own note, at its own pitch, to the end |
| Voices | 1-8 for a Synth Patch, 1-6 for Samples |
| Level | 0-127 |
| Effects | bit 0 Chorus, bit 1 Reverb, bit 2 Echo. Factory: all on |
| Saved | on the unit at once, in `/snd/` on its flash. Not part of a preset |

## Factory Channels

| Channel | Patch | Voices |
|---|---|---|
| Sound 1 | 14, Juno A27 Elect. Piano I | 4 |
| Sound 2 | 36, Juno A55 Synth Bass II | 1 |
| Sound 3 | 128, first DX7 patch | 2 |
| Sound 4 | 258, GM drum kit | 1 |

## Sample Format

| Item | Value |
|---|---|
| Audio | mono, signed 16-bit little-endian PCM, 22,050 Hz |
| Longest sample | 131,072 frames (5.9 s, 256 KB) |
| All samples together | 3,072 KB |
| Name | up to 16 printable ASCII characters |

Patchling decodes any audio file the browser can read, mixes to mono, resamples to 22,050 Hz and trims to the longest sample. Note from a file name that starts with a number (`36 Kick.wav`), else C4 (60) for a single file, else 36 upward in name order.

## Commands

| Cmd | Name | Payload | Answer |
|---|---|---|---|
| 0x50 | SOUND_GET | ch | SOUND_DATA |
| 0x51 | SOUND_DATA | ch, source, patch lo7, patch hi7, voices, level, effects, sample count, used KB lo7, used KB hi7, free KB lo7, free KB hi7 | |
| 0x52 | SOUND_SET | ch, source, patch lo7, patch hi7, voices, level, effects | ACK, extra = ch |
| 0x53 | SAMPLE_BEGIN | ch, index 0-15, note, frames (3 bytes, low 7 bits first), name (0-16 ASCII) | ACK. ACK_ERR_FULL (3) when it does not fit, ACK_ERR_BAD_DATA (2) when too long |
| 0x54 | SAMPLE_DATA | chunk lo7, chunk hi7, pack7 of up to 128 PCM bytes | ACK, extra = chunk. ACK_ERR_BAD_INDEX (1) with extra = the chunk it wants |
| 0x55 | SAMPLE_END | none | ACK once the file is saved, the channel reloads right after. ACK_ERR_BAD_DATA when the byte count is short |
| 0x56 | SAMPLE_CLEAR | ch | ACK, extra = ch. Removes every sample on the channel |
| 0x57 | SAMPLE_INFO | ch, index | SAMPLE_INFO_DATA |
| 0x58 | SAMPLE_INFO_DATA | ch, index, present 0/1, note, frames (3 bytes, low 7 bits first), name (16 bytes, zero padded) | |
| 0x59 | PANEL_GET | none | PANEL_DATA |
| 0x5A | PANEL_DATA | screen I2C address (0 none), battery mV, velocity pot, ceiling pot, stick X, stick Y (each 2 bytes, low 7 bits first, pots and stick raw 0-4095), Stick Left (0 CC11, 1 CC7), Spare job, octave + 2 | |
| 0x5B | DOWNLOAD | "FLASH" (5 ASCII bytes) | none: the keyboard restarts into the chip's USB download mode for `flash_noface.sh` |

One upload is open at a time. SAMPLE_BEGIN drops any half-sent one. Chunks go in order from 0, each waits for its ACK. A chunk is 128 PCM bytes, the last may be shorter. pack7 is the same as the main protocol: each group of up to 7 bytes is a byte of their top bits (bit j for byte j) then the 7 low bits of each.
