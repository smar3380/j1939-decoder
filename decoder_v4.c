// J1939 Decoder - Version 4 (in progress)
// Table-driven decoder: every signal is a row in key[], so adding a signal means adding a row.
// v2: lookup table, generic byte extraction, "Not Available" and "Unknown Message" handling
// v3: source address, priority, and reading messages from log.txt
// v4: PDU1/PDU2 handling, full 18-bit PGNs, DM1 fault decoding (single-frame and multi-frame),
//     and transport protocol (BAM) reassembly so messages longer than 8 bytes can be decoded

#include <stdio.h>   // printf, fopen, fscanf, fclose
#include <stdint.h>  // fixed-size types: uint8_t, uint16_t, uint32_t

// Blueprint for one incoming CAN message
struct CanMessage {
    uint32_t label;    // 29-bit J1939 ID (priority, PGN, source address), stored in 32 bits
    uint8_t data[8];   // 8 data bytes: slots 0-7 = J1939 bytes 1-8
};

// Blueprint for one row of the key: everything needed to decode one signal
struct Signal {
    uint16_t pgn;      // Parameter Group Number: which message the signal lives in
    char *name;        // signal name to print
    int startSlot;     // first data slot the signal uses (0-7, C numbering)
    int length;        // how many bytes the signal uses (1, 2, or 4)
    float scale;       // multiply the raw value by this...
    float offset;      // ...then add this
    char *unit;        // unit printed after the value
};

// Lookup table of J1939 signals (values based on the J1939 standard, see SIGNAL_KEY.md).
// To decode a new signal, add a row here. No other code changes needed.
struct Signal key[] = {
    {0xFEEE, "Coolant Temp",    0, 1, 1,       -40,  "C"},
    {0xFEEE, "Fuel Temp",       1, 1, 1,       -40,  "C"},
    {0xFEEE, "Oil Temp",        2, 2, 0.03125, -273, "C"},
    {0xF004, "Engine Speed",    3, 2, 0.125,   0,    "RPM"},
    {0xF003, "Pedal Position",  1, 1, 0.4,     0,    "%"},
    {0xFEEF, "Oil Pressure",    3, 1, 4,       0,    "kPa"},
    {0xFEF2, "Fuel Rate",       0, 2, 0.05,    0,    "L/h"},
    {0xFEF6, "Boost Pressure",  1, 1, 2,       0,    "kPa"},
    {0xFEF7, "Battery Voltage", 4, 2, 0.05,    0,    "V"},
    {0xFEE5, "Engine Hours",    0, 4, 0.05,    0,    "Hours"}
};

// Pulls one signal's raw value out of a message (before scale and offset).
// Inputs: the full CAN message (only the data bytes are used here)
//         and the key row describing which bytes to read.
// Returns uint32_t so it can handle signals up to 4 bytes long.
uint32_t getRaw(struct CanMessage msg, struct Signal sig) {
    uint32_t raw = 0;

    // J1939 sends multi-byte values smallest byte first.
    // Each byte gets shifted 8 bits further left than the one before it,
    // then OR'd into raw to build the full number.
    for (int i = 0; i < sig.length; i++) {
        raw = raw | ((uint32_t)msg.data[sig.startSlot + i] << (8 * i));
    }

    return raw;
}

// Turns a 2-bit lamp value into text
char *lampState(uint8_t value) {
    if (value == 0) return "Off";
    if (value == 1) return "On";
    if (value == 3) return "N/A";
    return "Reserved";   // value 2
}

// Decodes a DM1 (PGN FECA) of any length.
// Layout: bytes 0-1 = lamps, then 4 bytes per fault.
// Inputs: bytes = the DM1 data (8 bytes for single-frame, or the reassembled buffer for multi-frame)
//         size  = how many of those bytes are real DM1 data
void decodeDM1(uint8_t *bytes, int size) {
    uint8_t lamps = bytes[0];   // byte 0: lamp on/off byte, 4 lamps x 2 bits

    uint8_t mil     = (lamps >> 6) & 0x3;   // bits 8-7: Malfunction Indicator Lamp
    uint8_t red     = (lamps >> 4) & 0x3;   // bits 6-5: Red Stop Lamp
    uint8_t amber   = (lamps >> 2) & 0x3;   // bits 4-3: Amber Warning Lamp
    uint8_t protect = lamps & 0x3;          // bits 2-1: Protect Lamp

    printf("Lamps: MIL %s | Red Stop %s | Amber %s | Protect %s\n",
           lampState(mil), lampState(red), lampState(amber), lampState(protect));

    // Everything after the 2 lamp bytes is faults, 4 bytes each.
    // Integer division drops leftovers, so a single frame (8 bytes) gives (8-2)/4 = 1 fault.
    int numFaults = (size - 2) / 4;

    for (int f = 0; f < numFaults; f++) {
        int start = 2 + (f * 4);   // fault 0 starts at byte 2, fault 1 at byte 6, fault 2 at byte 10...

        uint8_t b0 = bytes[start];       // fault byte 1: SPN bits 1-8
        uint8_t b1 = bytes[start + 1];   // fault byte 2: SPN bits 9-16
        uint8_t b2 = bytes[start + 2];   // fault byte 3: top 3 bits = SPN bits 17-19, bottom 5 bits = FMI
        uint8_t b3 = bytes[start + 3];   // fault byte 4: top bit = CM, bottom 7 bits = OC

        // All 4 fault bytes FF means there's no fault data in this slot, so skip it
        if (b0 == 0xFF && b1 == 0xFF && b2 == 0xFF && b3 == 0xFF) {
            printf("No fault data\n");
            continue;   // skip to the next fault
        }

        // SPN is 19 bits spread across 3 bytes: shift each piece into place and OR them together
        uint32_t spn = b0 | ((uint32_t)b1 << 8) | (((uint32_t)b2 >> 5) << 16);
        uint8_t fmi  = b2 & 0x1F;   // keep b2's bottom 5 bits
        uint8_t oc   = b3 & 0x7F;   // keep b3's bottom 7 bits

        // SPN 0 + FMI 0 is how an ECU says "I'm reporting, and nothing is wrong"
        if (spn == 0 && fmi == 0) {
            printf("No active faults\n");
            continue;
        }

        printf("Fault %d: SPN %u | FMI %u | OC %u\n", f + 1, spn, fmi, oc);
    }
}

// One in-progress multi-frame message (transport protocol session).
// A BAM starts a session; data packets fill the buffer; once every packet arrives, it's decoded.
struct TransportSession {
    int active;            // 1 = a BAM was received and we're waiting for packets
    uint32_t pgn;          // the real PGN being carried (e.g. FECA), taken from the BAM
    int size;              // total number of real data bytes
    int packets;           // how many data packets to expect
    int received;          // how many data packets have arrived so far
    uint8_t buffer[1785];  // reassembled data (1785 bytes = the most transport protocol can carry)
};

// One session per source address (0x00-0xFF), so two ECUs sending
// multi-frame messages at the same time don't mix their packets together
struct TransportSession sessions[256];

int main(void) {
    // Open the log file (one message per line: label + 8 data bytes)
    FILE *fp = fopen("log.txt", "r");

    if (fp == NULL) {   // fopen returns NULL if the file can't be opened
        printf("Could not open log.txt\n");
        return 1;
    }

    struct CanMessage msg;
    unsigned int userLabel;   // fscanf("%x") reads into an unsigned int,
    unsigned int userData;    // then the value is copied into the struct

    // Read one message per loop; fscanf stops returning 1 at the end of the file
    while (fscanf(fp, "%x", &userLabel) == 1) {
        msg.label = userLabel;

        // %2x reads exactly one byte (2 hex digits), so spaces between bytes are optional
        for (int i = 0; i < 8; i++) {
            fscanf(fp, "%2x", &userData);
            msg.data[i] = userData;
        }

        // Split the label into its fields
        uint8_t priority = (msg.label >> 26) & 0x7;   // top 3 bits of the 29-bit ID = priority (0 = highest)
        uint8_t dp       = (msg.label >> 24) & 0x3;   // reserved + data page bits (part of the 18-bit PGN)
        uint8_t pf       = (msg.label >> 16) & 0xFF;  // PDU Format: decides PDU1 or PDU2
        uint8_t ps       = (msg.label >> 8) & 0xFF;   // PDU Specific: destination (PDU1) or part of PGN (PDU2)
        uint8_t source   = msg.label & 0xFF;          // bottom 8 bits = source address (who sent it)

        // Build the 18-bit PGN.
        // PDU1 (PF < 240): PS is a destination address, so the PGN uses 00 in its place.
        // PDU2 (PF >= 240): PS is part of the PGN (group extension), and the message is broadcast.
        uint32_t pgn;
        int isPDU1 = (pf < 0xF0);

        if (isPDU1) {
            pgn = ((uint32_t)dp << 16) | ((uint32_t)pf << 8);
        }
        else {
            pgn = ((uint32_t)dp << 16) | ((uint32_t)pf << 8) | ps;
        }

        // Count the rows in the key automatically,
        // so adding or removing rows doesn't break the loop
        int numSignals = sizeof(key) / sizeof(key[0]);

        int found = 0;   // flag: did any row in the key match this PGN?

        // Message header: printed once per message, before its signals.
        // PDU1 messages also show who they're addressed to (FF = global, all ECUs).
        if (isPDU1) {
            printf("[PGN: %04X | Source: %02X | Destination: %02X | Priority: %u]\n", pgn, source, ps, priority);
        }
        else {
            printf("[PGN: %04X | Source: %02X | Priority: %u]\n", pgn, source, priority);
        }

        // DM1 (fault message) has its own layout, so it gets its own decoder
        if (pgn == 0xFECA) {
            decodeDM1(msg.data, 8);   // single frame: all 8 data bytes
            found = 1;
        }

        // Transport protocol: connection management (EC00).
        // A BAM announces a multi-frame message: what PGN it is, how big, how many packets.
        if (pgn == 0xEC00) {
            found = 1;

            if (msg.data[0] == 0x20) {   // control byte 0x20 = BAM
                struct TransportSession *s = &sessions[source];   // this sender's session

                s->size     = msg.data[1] | (msg.data[2] << 8);   // bytes 2-3: total size (little-endian)
                s->packets  = msg.data[3];                        // byte 4: number of packets
                s->pgn      = msg.data[5] | (msg.data[6] << 8) | ((uint32_t)msg.data[7] << 16);   // bytes 6-8: real PGN
                s->received = 0;
                s->active   = 1;

                if (s->size > 1785) {   // too big to be real transport protocol; don't overflow the buffer
                    printf("BAM size too large, ignored\n");
                    s->active = 0;
                }
                else {
                    printf("BAM: PGN %04X coming, %d bytes in %d packets\n", s->pgn, s->size, s->packets);
                }
            }
            else {
                printf("Transport control message (not BAM), skipped\n");
            }
        }

        // Transport protocol: data transfer (EB00).
        // Byte 1 = sequence number (1, 2, 3...), bytes 2-8 = 7 bytes of the real message.
        if (pgn == 0xEB00) {
            found = 1;
            struct TransportSession *s = &sessions[source];
            int seq = msg.data[0];

            if (s->active == 0) {
                printf("Data packet with no BAM, ignored\n");
            }
            else if (seq < 1 || seq > s->packets) {
                printf("Bad sequence number %d, ignored\n", seq);
            }
            else {
                // Packet 1 fills buffer bytes 0-6, packet 2 fills 7-13, packet 3 fills 14-20...
                for (int i = 0; i < 7; i++) {
                    s->buffer[(seq - 1) * 7 + i] = msg.data[1 + i];
                }
                s->received++;
                printf("Packet %d of %d\n", seq, s->packets);

                // Every packet is in: decode the full message
                if (s->received == s->packets) {
                    printf("\n[Reassembled PGN: %04X | Source: %02X | %d bytes]\n", s->pgn, source, s->size);

                    if (s->pgn == 0xFECA) {
                        decodeDM1(s->buffer, s->size);   // only the real bytes, filler trimmed by size
                    }
                    else {
                        printf("Reassembled PGN not supported yet\n");
                    }
                    s->active = 0;   // session done
                }
            }
        }

        // Check every row and decode each one whose PGN matches.
        // Every row is checked (not just the first match) because one message
        // can hold several signals, e.g. 0xFEEE holds coolant, fuel, and oil temp.
        for (int j = 0; j < numSignals; j++) {
            if (key[j].pgn == pgn) {
                found = 1;

                // In J1939, all bytes 0xFF means the ECU isn't reporting this signal.
                // Assume "not available" until a real (non-0xFF) byte shows up.
                int notAvailable = 1;

                for (int k = 0; k < key[j].length; k++) {          // check each byte this signal uses
                    if (msg.data[key[j].startSlot + k] != 0xFF) {  // found a real byte
                        notAvailable = 0;
                    }
                }

                if (notAvailable == 1) {
                    printf("%s: Not Available\n", key[j].name);
                }
                else {
                    uint32_t raw = getRaw(msg, key[j]);                 // glue this signal's bytes into one number
                    float value = raw * key[j].scale + key[j].offset;   // convert raw to the real reading
                    printf("%s: %.1f %s\n", key[j].name, value, key[j].unit);
                }
            }
        }
        printf("\n");

        // No row matched, so this PGN isn't in the key
        if (found == 0) {
            printf("Unknown Message.\n");
            printf("\n");
        }
    }

    fclose(fp);
    return 0;
}