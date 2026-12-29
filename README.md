# J1939 CAN Message Decoder (C)

A command-line tool written in C that decodes SAE J1939 CAN messages into readable engineering values like engine speed, coolant temperature, and oil pressure, and decodes DM1 diagnostic trouble codes, including multi-frame fault messages.

The decoder reads a log file of CAN messages (`log.txt`), one message per line. For each message it pulls the priority, PGN, source address, and (for PDU1 messages) destination address out of the 29-bit label, then either decodes the signals defined for that PGN, decodes a DM1 fault message, or collects transport protocol packets and reassembles them.

## Repository contents

| File | Description |
|---|---|
| `decoder_v4.c` | Current version: adds PDU1/PDU2, DM1 fault codes, and multi-frame reassembly |
| `decoder_v3.c` | Earlier version: reads and decodes a full log file |
| `decoder_v2.c` | Earlier version: table-driven decoder with typed input |
| `decoder_v1.c` | First version: hard-coded decoding for three signals |
| `log.txt` | Sample log with 28 test messages covering every feature |
| `SIGNAL_KEY.md` | Reference for every supported signal, source address, and priority |
| `hardware/` | KiCad schematic (project files and SVG) for the two-node ESP32-S3 CAN bus |

## Features

- Reads and decodes an entire log file in one run
- Decodes 10 signals across 8 PGNs (see [`SIGNAL_KEY.md`](SIGNAL_KEY.md))
- **Table-driven design:** signal definitions live in a lookup table, so adding a signal means adding one row, with no new decoding logic
- Handles 1-, 2-, and 4-byte signals using J1939 byte order (smallest byte first)
- Decodes every signal in a message at once (e.g. one ET1 message gives coolant, fuel, and oil temperature)
- Extracts priority, source address, and full 18-bit PGN from the label
- **PDU1/PDU2 handling:** for PDU1 messages (PF < 0xF0), the PS byte is read as a destination address instead of part of the PGN
- **DM1 decoding:** lamp status (MIL, Red Stop, Amber Warning, Protect) plus SPN, FMI, and occurrence count for every active fault
- **Multi-frame reassembly:** collects transport protocol BAM (EC00) and data packets (EB00), tracked separately per source address, so DM1s with several faults decode correctly even when two ECUs send at once
- Reports **"Not Available"** when a signal's bytes are all `0xFF`
- Reports **"Unknown Message"** for PGNs not in the table
- Accepts data bytes with or without spaces (`78 FF FF ...` or `78FFFF...`)

## Hardware

Two-node CAN bus built with ESP32-S3 boards and SN65HVD230 transceivers. One board simulates an engine ECU, and the other listens on the bus and logs every frame for the decoder.

![Schematic](hardware/schematic.svg)

| Node | Role | Connections |
|---|---|---|
| ESP32-S3 #1 | Sender (simulated engine ECU) | RPM knob (GPIO 1), coolant knob (GPIO 2), fault button (GPIO 15), mode button (GPIO 16) |
| ESP32-S3 #2 | Listener (data logger) | Red stop LED (GPIO 6), amber LED (GPIO 7) |
| Both | CAN interface | GPIO 5 → transceiver TX (D), GPIO 4 → transceiver RX (R) |

- **Bus:** CANH and CANL shared between the two transceivers, 250 kbps, 29-bit extended IDs (J1939)
- **Termination:** 120 Ω at each end, built onto each transceiver module
- **Power:** each node runs from its own USB; the grounds are tied together

### Planned demo

- **Scripted mode:** the sender transmits the known test messages from `log.txt`, and the listener's capture is decoded and checked against the expected results
- **Live mode:** the knobs set engine speed and coolant temperature in real time. The sender sets faults on its own when values cross limits (with hysteresis), and the listener lights the matching dashboard LEDs:

| Condition | Fault (SPN / FMI) | Lamp |
|---|---|---|
| Engine speed above 2500 RPM | 190 / 0 (too high) | Red stop |
| Coolant temp above 110 °C | 110 / 0 (too high) | Amber |
| Fault button pressed (simulated broken sensor wire) | 110 / 5 (open circuit) | Amber |

Two or more active faults push the DM1 past 8 bytes, so the sender switches to BAM + data packets and the decoder reassembles them live.

## Build and run

Requires a C compiler such as GCC. Keep `log.txt` in the same folder as the program.

```bash
gcc decoder_v4.c -o decoder
./decoder
```

No compiler handy? Paste `decoder_v4.c` into an online compiler such as onlinegdb.com and add `log.txt` as a second file in the project.

## Log file format

One message per line: the 29-bit label in hex, followed by 8 data bytes in hex. Bytes can be separated by spaces or written together.

```
18FEEE00 78 64 00 2E FF FF FF FF
0CF00400 FF FF FF 80 25 FF FF FF
18FEEE00 7864002EFFFFFFFF
```

## Example

Input (from `log.txt`):
```
18FEEE00 78 64 00 2E FF FF FF FF
0CF00400 FF FF FF 80 25 FF FF FF
18EA00F9 E5 FE 00 FF FF FF FF FF
1CECFF00 20 0E 00 02 FF CA FE 00
1CEBFF00 01 04 FF 6E 00 00 01 BE
1CEBFF00 02 00 02 03 E7 0A 0D 02
```

Output:
```
[PGN: FEEE | Source: 00 | Priority: 6]
Coolant Temp: 80.0 C
Fuel Temp: 60.0 C
Oil Temp: 95.0 C

[PGN: F004 | Source: 00 | Priority: 3]
Engine Speed: 1200.0 RPM

[PGN: EA00 | Source: F9 | Destination: 00 | Priority: 6]

Unknown Message.

[PGN: EC00 | Source: 00 | Destination: FF | Priority: 7]
BAM: PGN FECA coming, 14 bytes in 2 packets

[PGN: EB00 | Source: 00 | Destination: FF | Priority: 7]
Packet 1 of 2

[PGN: EB00 | Source: 00 | Destination: FF | Priority: 7]
Packet 2 of 2

[Reassembled PGN: FECA | Source: 00 | 14 bytes]
Lamps: MIL Off | Red Stop Off | Amber On | Protect Off
Fault 1: SPN 110 | FMI 0 | OC 1
Fault 2: SPN 190 | FMI 2 | OC 3
Fault 3: SPN 2791 | FMI 13 | OC 2
```

## How it works

The program opens `log.txt` and reads it one message at a time with `fscanf`: first the label, then the 8 data bytes (`%2x` reads exactly one byte, so spaces are optional). The loop runs until `fscanf` reaches the end of the file, and each message goes through the steps below.

The walkthrough follows one message all the way through:

```
Label: 0CF00400      Data: FF FF FF 80 25 FF FF FF
```

### 1. Background: what a J1939 message is

Every CAN message has two parts:

- **A label (ID):** 29 bits that say *what* the message is and *who* sent it.
- **Data:** up to 8 bytes holding the actual values.

J1939 is the standard that defines what each label and each byte means, so any tool can decode messages from any J1939 device.

### 2. Breaking down the label

The 29-bit label packs these fields together:

| Priority | Reserved | Data Page | PF (PDU Format) | PS (PDU Specific) | Source |
|---|---|---|---|---|---|
| 3 bits | 1 bit | 1 bit | 8 bits | 8 bits | 8 bits |

For `0CF00400`: priority 3, reserved/data page 0, PF `F0`, PS `04`, source `00`.

The decoder pulls each field out with a **shift** (slide the bits right) and a **mask** (keep only the bits you want):

| Field | Code | How it works | Result |
|---|---|---|---|
| Source | `label & 0xFF` | Already at the bottom, so keep the last 8 bits | `00` |
| PS | `(label >> 8) & 0xFF` | Drop the source, keep 8 bits | `04` |
| PF | `(label >> 16) & 0xFF` | Drop PS and source, keep 8 bits | `F0` |
| Reserved + data page | `(label >> 24) & 0x3` | Drop PF, PS, source, keep 2 bits | `0` |
| Priority | `(label >> 26) & 0x7` | Shift the top 3 bits down to the bottom, then keep 3 bits | `3` |

**Building the PGN (PDU1 vs PDU2).** PF decides what PS means:

| PF | Type | PS means | PGN |
|---|---|---|---|
| < `F0` | PDU1 | Destination address (`FF` = everyone) | data page + PF + `00` |
| ≥ `F0` | PDU2 | Part of the PGN (always broadcast) | data page + PF + PS |

So `0CF00400` (PF `F0`) is PDU2 → PGN `F004`. But `18EA03F9` (PF `EA`) is PDU1 → PGN `EA00`, sent to destination `03`. Without this check, the decoder would wrongly read it as PGN `EA03`.

Priority comes from the first byte in binary: `0x0C` = `000 011 00`. The first 3 bits are unused (the label is 29 bits stored in 32), the next 3 bits (`011` = 3) are the priority, and the last 2 are reserved/data-page bits.

### 3. Looking up the signals

The decoder doesn't hard-code how to decode each value. Instead, every signal is a row in a lookup table (`key[]`), built from a `Signal` struct:

```c
struct Signal {
    uint16_t pgn;      // which message the signal lives in
    char *name;        // name to print
    int startSlot;     // first data byte it uses (0–7)
    int length;        // how many bytes it uses
    float scale;       // multiply the raw value by this
    float offset;      // then add this
    char *unit;        // unit to print
};
```

The decoder loops through every row and decodes each one whose PGN matches the message. For PGN `F004`, that's the Engine Speed row:

```c
{0xF004, "Engine Speed", 3, 2, 0.125, 0, "RPM"}
```

This means: *start at data slot 3, read 2 bytes, multiply by 0.125, add 0, unit is RPM.*

Because the logic is written once and the details live in the table, supporting a new signal only takes one new row. A single message can also hold several signals (ET1 holds coolant, fuel, and oil temperature), and the loop decodes all of them.

### 4. Checking availability

In J1939, a byte of `0xFF` means "not available": the ECU isn't reporting that value. Before decoding, the program checks every byte the signal uses. If they're all `0xFF`, it prints "Not Available" instead of a fake reading. (Without this check, an all-`FF` coolant byte would decode as 215 °C.)

### 5. Extracting the raw value

Multi-byte values in J1939 are sent **smallest byte first**. To rebuild the full number, `getRaw()` shifts each byte 8 bits further left than the one before it and combines them with OR:

```c
for (int i = 0; i < sig.length; i++) {
    raw = raw | ((uint32_t)msg.data[sig.startSlot + i] << (8 * i));
}
```

For the example (start slot 3, length 2):

| Round | Slot | Byte | Shift | raw after |
|---|---|---|---|---|
| start | | | | `0x0000` |
| i = 0 | 3 | `80` | 0 bits | `0x0080` |
| i = 1 | 4 | `25` | 8 bits | `0x2580` |

`0x2580` = **9600**. The same loop handles 1-byte, 2-byte, and 4-byte signals. Only the row's `startSlot` and `length` change.

### 6. Scaling to a real value

```
value = raw × scale + offset
      = 9600 × 0.125 + 0
      = 1200.0 RPM
```

The offset lets J1939 store negative values in unsigned bytes. Coolant temperature, for example, uses an offset of −40, so a raw byte of `0x00` means −40 °C.

### 7. Output

```
[Source Address: 00 | Priority: 3]
Engine Speed: 1200.0 RPM
```

If no row matches the PGN, the program prints "Unknown Message."

### 8. DM1 fault messages (PGN FECA)

DM1 doesn't fit the lookup table, because its values are split at the bit level, so it gets its own function, `decodeDM1()`.

Layout: 2 lamp bytes, then 4 bytes per active fault.

**Lamp byte** (byte 1): four lamps, 2 bits each: MIL | Red Stop | Amber Warning | Protect. `00` = off, `01` = on, `11` = not available.

**Each fault** (4 bytes b0–b3):

| Field | Code | Bits |
|---|---|---|
| SPN (what failed) | `b0 \| (b1 << 8) \| ((b2 >> 5) << 16)` | 19 |
| FMI (how it failed) | `b2 & 0x1F` | 5 |
| OC (times it happened) | `b3 & 0x7F` | 7 |

Example: `6E 00 00 01` → SPN 110 (coolant temp), FMI 0 (too high), OC 1.

Special cases: all `FF` → "No fault data"; SPN 0 + FMI 0 → "No active faults."

A single frame has room for one fault. More than one fault means the DM1 is longer than 8 bytes and is sent with the transport protocol.

### 9. Multi-frame messages (transport protocol BAM)

A message longer than 8 bytes is sent as:

1. **A BAM** (PGN `EC00`, byte 1 = `0x20`) announcing the size (bytes 2–3), number of packets (byte 4), and the **real PGN** (bytes 6–8, e.g. `FECA`).
2. **Data packets** (PGN `EB00`): byte 1 is the sequence number, bytes 2–8 are 7 bytes of the real message.

The decoder keeps one `TransportSession` per source address (`sessions[256]`). Each packet is copied into that sender's buffer at `(sequence − 1) × 7`. When every packet has arrived, the buffer is trimmed to the BAM's size and passed to `decodeDM1()`. Keeping sessions per source means two ECUs sending multi-frame messages at the same time don't get their packets mixed.

Packets with no BAM, bad sequence numbers, and oversized BAMs are ignored.

## Testing

The included `log.txt` holds 28 test messages. Running the decoder on it exercises every feature. Expected values were worked out by hand and match the program's output.

| Line(s) | Case | Expected |
|---|---|---|
| 1–8 | Every signal in the table | All 10 signals decode to their hand-calculated values |
| 9 | Partial availability | Coolant 50.0 C; Fuel and Oil Not Available |
| 10 | All bytes `0xFF` | All three ET1 signals Not Available |
| 11 | DM1, all `0xFF` | Lamps N/A, No fault data |
| 12 | Different source, same PGN | Same values as line 1, Source Address 03 |
| 13 | No-space input | Same values as line 1 |
| 14 | Minimum raw values | Coolant -40.0 C, Fuel -40.0 C, Oil -273.0 C |
| 15 | 2-byte signal all `0xFF` | Engine Speed: Not Available |
| 16 | PDU1 request to engine | PGN EA00, Destination 00 |
| 17 | PDU1 request to everyone | PGN EA00, Destination FF |
| 18 | PDU1 address claim | PGN EE00, Destination FF |
| 19 | Single-frame DM1 | Amber on; SPN 110, FMI 0, OC 1 |
| 20 | Single-frame DM1 | Red Stop on; SPN 177, FMI 0, OC 1 |
| 21 | DM1, no faults | No active faults |
| 22–27 | Two multi-frame DM1s (sources 00 and 03), packets interleaved | Source 00: SPN 110/190/2791; Source 03: SPN 177 and 520192 |
| 28 | Data packet with no BAM | Ignored |

## Known limitations

- Only BAM transport is handled. Peer-to-peer transport (RTS/CTS) is skipped.
- Only DM1 is decoded after reassembly; other multi-frame PGNs are reassembled but not decoded.
- The lamp flash byte (DM1 byte 2) and the SPN conversion method (CM) bit aren't decoded.
- SPN and FMI are shown as numbers. There's no lookup of SPN names yet.
- No timeout on transport sessions, so an incomplete multi-frame message stays open until the next BAM from that source.
- Error-indicator values (e.g. `0xFE`) and physically impossible readings aren't flagged yet.
- Input validation is minimal. A malformed line in the log file can throw off the lines after it.
- The log file name is fixed (`log.txt`).

## Roadmap

- [x] v1: hard-coded decoding for three signals
- [x] v2: table-driven decoder, availability and unknown-message handling
- [x] v3: source address, priority, and reading messages from a log file
- [x] v4: PDU1/PDU2 handling and full 18-bit PGNs
- [x] v4: DM1 diagnostic trouble code decoding (lamps, SPN, FMI, occurrence count)
- [x] v4: multi-frame DM1 via transport protocol (BAM) reassembly
- [x] Hardware: KiCad schematic for a two-node ESP32-S3 CAN bus
- [ ] ESP32-S3 firmware: sender and listener, scripted test mode
- [ ] Live mode: knobs, fault limits with hysteresis, dashboard LEDs
- [ ] Demo video
- [ ] SPN name lookup for fault codes
- [ ] Python version using `python-can` and `cantools` with a J1939 DBC file

## References

Signal definitions are based on the public SAE J1939-71 application layer. See [`SIGNAL_KEY.md`](SIGNAL_KEY.md) for the full table and sources.

## Author

Shanetonio Martin Jr.

Mathematics & Computer Engineering, Virginia State University
