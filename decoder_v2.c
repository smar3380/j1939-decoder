// J1939 Decoder - Version 2
// Table-driven decoder: every signal is a row in key[], so adding a signal means adding a row.
// Adds a lookup table, generic byte extraction, and "Not Available" / "Unknown Message" handling.

#include <stdio.h>   // printf and scanf
#include <stdint.h>  // fixed-size types: uint8_t, uint16_t, uint32_t

// Blueprint for one incoming CAN message
struct CanMessage {
    uint32_t label;    // 29-bit J1939 ID (holds the PGN), stored in 32 bits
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

int main(void)
{
    char again;   // user's answer to "decode another?"

    // Keep decoding messages until the user says to stop
    while (1) {
        struct CanMessage msg;
        unsigned int userLabel;   // scanf("%x") reads into an unsigned int,
        unsigned int userData;    // then the value is copied into the struct

        // Read the label (hex)
        printf("Enter label: ");
        scanf("%x", &userLabel);
        msg.label = userLabel;
        printf("\n");

        // Read the 8 data bytes (hex).
        // %2x reads exactly 2 hex digits (one byte) at a time,
        // so input works with or without spaces between bytes.
        printf("Enter 8 data bytes (spaces or not spaces):");
        for (int i = 0; i < 8; i++) {
            scanf("%2x", &userData);
            msg.data[i] = userData;
        }
        printf("\n");

        // Pull the PGN out of the label:
        // shift right 8 bits to drop the source address, then mask to keep 16 bits
        uint16_t pgn = (msg.label >> 8) & 0xFFFF;

        // Count the rows in the key automatically,
        // so adding or removing rows doesn't break the loop
        int numSignals = sizeof(key) / sizeof(key[0]);

        int found = 0;   // flag: did any row in the key match this PGN?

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

        // Ask whether to decode another message.
        // The space before %c skips the leftover Enter from the last input.
        printf("Decode another? (y/n): ");
        scanf(" %c", &again);
        printf("\n");
        printf("\n");
        if (again != 'y')
            break;
    }

    return 0;
}
