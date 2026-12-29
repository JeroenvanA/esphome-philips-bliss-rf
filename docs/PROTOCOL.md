# Protocol

Captured from the remote of a Philips Bliss 929004749701. The remote contains a PL51WT02x chip
(PL1167 / LT8900 radio family).

## Radio

- 2.4 GHz, 1 Mbit/s, channels 2, 26, 50 and 74 (2402, 2426, 2450 and 2474 MHz)
- Preamble, sync word `8C 42 F3 7B` (most significant bit first), trailer `0101`
- All following bytes are sent **least significant bit first**
- The remote repeats a key press on all channels for well over 100 ms

An nRF24L01+ handles this with Enhanced ShockBurst and hardware CRC off, using `8C 42 F3` as a
3-byte address. The payload then starts with `7B`, the trailer and the frame.

## Frame

| Byte | Meaning |
|---|---|
| 0 | Length, always `0A` |
| 1 | Command |
| 2-6 | Remote id |
| 7 | Value |
| 8 | Counter, +1 for every key press, wraps from 255 to 0 |
| 9-10 | Sum of bytes 1-8, 16 bit, high byte first |
| 11-12 | CRC-16 over bytes 0-10: polynomial `0x1021` reflected (`0x8408`), initial value 0, low byte first |

## Commands

| Command | Value | Key |
|---|---|---|
| `65` | 0 | Brighter |
| `66` | 0 | Darker |
| `68` | 1, 2, 3 | Timer 1, 2, 4 hours |
| `69` | 0 | Cooler |
| `6A` | 0 | Warmer |
| `6E` | 0 | Night light |
| `6F` | 0 | Light on/off (toggle) |
| `82` | 1-6 | Fan speed |
| `8D` | 0 | Fan direction (toggle) |
| `8E` | 0 | Natural wind |
| `8F` | 0 | Fan off |

## Behaviour of the fan

- It repeats an accepted packet with the same counter. This component uses that as confirmation.
- Copies with the same counter are executed only once, so a packet can safely be repeated.
- After some idle time the first packets may be missed; it seems to listen only part of the time.
  Sending until the reply arrives solves this.
- It never sends its actual state.
