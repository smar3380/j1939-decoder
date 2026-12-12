# J1939 Signal Key

Reference for the signals this decoder supports. Every row in the `key[]` table in the C code comes from this file.

## How a message is read

A J1939 message has a 29-bit label (ID) and up to 8 data bytes.

```
Label:  18 FEEE 00        Data:  78 64 00 2E FF FF FF FF
        |   |   |
        |   |   +-- Source address (who sent it, e.g. 00 = engine)
        |   +------ PGN (which message it is)
        +---------- Priority + reserved bits
```

The decoder pulls the PGN out of the label with `(label >> 8) & 0xFFFF`, then decodes every signal in this table that has a matching PGN.

## Decoding formula

```
raw   = data bytes glued together, smallest byte first
value = raw × scale + offset
```

Byte numbers below use J1939 numbering (1–8). In C, J1939 byte 1 is `data[0]`.

## Signals

| PGN (hex) | PGN (dec) | Message | Signal | J1939 byte(s) | C slot(s) | Length | Scale | Offset | Unit |
|---|---|---|---|---|---|---|---|---|---|
| F004 | 61444 | EEC1 – Electronic Engine Controller 1 | Engine Speed | 4–5 | 3–4 | 2 | 0.125 | 0 | RPM |
| F003 | 61443 | EEC2 – Electronic Engine Controller 2 | Accelerator Pedal Position | 2 | 1 | 1 | 0.4 | 0 | % |
| FEEE | 65262 | ET1 – Engine Temperature 1 | Coolant Temp | 1 | 0 | 1 | 1 | -40 | °C |
| FEEE | 65262 | ET1 – Engine Temperature 1 | Fuel Temp | 2 | 1 | 1 | 1 | -40 | °C |
| FEEE | 65262 | ET1 – Engine Temperature 1 | Oil Temp | 3–4 | 2–3 | 2 | 0.03125 | -273 | °C |
| FEEF | 65263 | EFL/P1 – Engine Fluid Level/Pressure 1 | Oil Pressure | 4 | 3 | 1 | 4 | 0 | kPa |
| FEF2 | 65266 | LFE – Fuel Economy | Fuel Rate | 1–2 | 0–1 | 2 | 0.05 | 0 | L/h |
| FEF6 | 65270 | IC1 – Inlet/Exhaust Conditions 1 | Boost Pressure | 2 | 1 | 1 | 2 | 0 | kPa |
| FEF7 | 65271 | VEP1 – Vehicle Electrical Power 1 | Battery Voltage | 5–6 | 4–5 | 2 | 0.05 | 0 | V |
| FEE5 | 65253 | HOURS – Engine Hours | Total Engine Hours | 1–4 | 0–3 | 4 | 0.05 | 0 | hours |

## Special values

| Value | Meaning | How the decoder handles it |
|---|---|---|
| All bytes `FF` | Not available (ECU isn't reporting this signal) | Prints "Not Available" |
| PGN not in this table | Message the decoder doesn't know | Prints "Unknown Message" |

## Source address

The last byte of the label says which ECU sent the message. The decoder pulls it out with `label & 0xFF`.

| Address (hex) | Sender |
|---|---|
| 00 | Engine #1 |
| 03 | Transmission #1 |
| 0B | Brakes (system controller) |
| 17 | Instrument cluster |
| F9 | Service / diagnostic tool |
| FE | Null address (ECU has not claimed an address) |
| FF | Global (message sent to all ECUs) |

The same PGN can come from different senders, so the decoder uses the PGN (not the full label) to decide how to decode, and shows the source separately.

## Priority

Priority is 3 bits at the top of the 29-bit label. The decoder pulls it out with `(label >> 26) & 0x7`.

| Priority | Meaning |
|---|---|
| 0 | Highest priority |
| 1–2 | High |
| 3 | Default for control messages (e.g. EEC1 engine speed) |
| 4–5 | Medium |
| 6 | Default for most informational / broadcast messages (e.g. ET1 temperatures) |
| 7 | Lowest priority |

Priority only matters when two ECUs start sending at the same moment. The message with the lower priority number wins the bus, and the other one waits and retries. It does not change how the data is decoded.

## Sources

Signal definitions are based on SAE J1939-71 (application layer). The official SAE documents and the J1939 Digital Annex are paid standards, so these values should be verified against a licensed copy or a validated J1939 DBC file before being relied on.

Free background reading:
- CSS Electronics, "J1939 Explained – A Simple Intro"
- CSS Electronics, "CAN Bus Explained – A Simple Intro"

## Known limitations

- Only data page 0 PGNs are supported (16-bit PGN mask). Full 18-bit PGNs are planned.
- PDU1 messages (destination-specific PGNs) aren't handled yet.
- Error-indicator values (e.g. `FE` bytes) and out-of-range readings aren't flagged yet.
