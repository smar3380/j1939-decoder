# J1939 CAN Message Decoder (C)

A command-line tool written in C that decodes SAE J1939 CAN messages into readable engineering values like engine speed, coolant temperature, and oil pressure.

The decoder reads a log file of CAN messages (`log.txt`), one message per line. For each message it pulls the PGN, source address, and priority out of the 29-bit label, looks up every signal defined for that PGN, and prints the scaled values.

## Repository contents

| File | Description |
|---|---|
| `decoder_v3.c` | Current version: reads and decodes a full log file |
| `decoder_v2.c` | Earlier version: table-driven decoder with typed input |
| `decoder_v1.c` | First version: hard-coded decoding for three signals |
| `log.txt` | Sample log with 15 test messages covering every feature |
| `SIGNAL_KEY.md` | Reference for every supported signal, source address, and priority |

## Features

- Reads and decodes an entire log file in one run
- Decodes 10 signals across 8 PGNs (see [`SIGNAL_KEY.md`](SIGNAL_KEY.md))
- **Table-driven design:** signal definitions live in a lookup table, so adding a signal means adding one row, with no new decoding logic
- Handles 1-, 2-, and 4-byte signals using J1939 byte order (smallest byte first)
- Decodes every signal in a message at once (e.g. one ET1 message gives coolant, fuel, and oil temperature)
- Extracts source address and priority from the label
- Reports **"Not Available"** when a signal's bytes are all `0xFF`
- Reports **"Unknown Message"** for PGNs not in the table
- Accepts data bytes with or without spaces (`78 FF FF ...` or `78FFFF...`)

## Build and run

Requires a C compiler such as GCC. Keep `log.txt` in the same folder as the program.

```bash
gcc decoder_v3.c -o decoder
./decoder
```

No compiler handy? Paste `decoder_v3.c` into an online compiler such as onlinegdb.com and add `log.txt` as a second file in the project.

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
18FECA00 FF FF FF FF FF FF FF FF
```

Output:
```
[Source Address: 00 | Priority: 6]
Coolant Temp: 80.0 C
Fuel Temp: 60.0 C
Oil Temp: 95.0 C

[Source Address: 00 | Priority: 3]
Engine Speed: 1200.0 RPM

[Source Address: 00 | Priority: 6]

Unknown Message.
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

The 29-bit label packs three fields together:

```
 0C       F004      00
 │         │        │
 │         │        └── Source address: which ECU sent it
 │         └─────────── PGN (Parameter Group Number): which message it is
 └───────────────────── Priority (top 3 bits) + reserved bits
```

The decoder pulls each field out with a **shift** (slide the bits right) and a **mask** (keep only the bits you want):

| Field | Code | How it works | Result |
|---|---|---|---|
| PGN | `(label >> 8) & 0xFFFF` | Shift right 8 bits to drop the source, then keep the bottom 16 bits | `F004` |
| Source | `label & 0xFF` | Already at the bottom, so keep the last 8 bits | `00` |
| Priority | `(label >> 26) & 0x7` | Shift the top 3 bits down to the bottom, then keep 3 bits | `3` |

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

## Testing

The included `log.txt` holds 15 test messages. Running the decoder on it exercises every feature. Expected values were worked out by hand and match the program's output.

| Line(s) | Case | Expected |
|---|---|---|
| 1–8 | Every signal in the table | All 10 signals decode to their hand-calculated values |
| 9 | Partial availability | Coolant 50.0 C; Fuel and Oil Not Available |
| 10 | All bytes `0xFF` | All three ET1 signals Not Available |
| 11 | Unknown PGN (`0xFECA`, DM1) | Unknown Message |
| 12 | Different source, same PGN | Same values as line 1, Source Address 03 |
| 13 | No-space input | Same values as line 1 |
| 14 | Minimum raw values | Coolant -40.0 C, Fuel -40.0 C, Oil -273.0 C |
| 15 | 2-byte signal all `0xFF` | Engine Speed: Not Available |

## Known limitations

- Only data page 0 PGNs are supported (16-bit PGN mask).
- PDU1 (destination-specific) PGNs aren't handled yet.
- Error-indicator values (e.g. `0xFE`) and physically impossible readings aren't flagged yet.
- Input validation is minimal. A malformed line in the log file can throw off the lines after it.
- The log file name is fixed (`log.txt`).

## Roadmap

- [x] v1: hard-coded decoding for three signals
- [x] v2: table-driven decoder, availability and unknown-message handling
- [x] v3: source address, priority, and reading messages from a log file
- [ ] PDU1/PDU2 handling and full 18-bit PGNs
- [ ] DM1 diagnostic trouble code decoding (SPN, FMI, occurrence count)
- [ ] Python version using `python-can` and `cantools` with a J1939 DBC file

## References

Signal definitions are based on the public SAE J1939-71 application layer. See [`SIGNAL_KEY.md`](SIGNAL_KEY.md) for the full table and sources.

## Author

Shanetonio Martin Jr.
Mathematics & Computer Engineering, Virginia State University
