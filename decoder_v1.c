// J1939 Decoder - Version 1
// Hard-coded decoding for three signals: coolant temp, engine speed, oil pressure.
// Each signal gets its own if/else branch with its byte positions, scale, and offset built in.

#include <stdio.h>   // printf and scanf
#include <stdint.h>  // fixed-size types: uint8_t, uint16_t, uint32_t

// Blueprint for one incoming CAN message
struct CanMessage {
    uint32_t label;    // 29-bit J1939 ID (priority, PGN, source address), stored in 32 bits
    uint8_t data[8];   // 8 data bytes: slots 0-7 = J1939 bytes 1-8
};

int main(void) {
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

        // Read the 8 data bytes (hex), one at a time
        printf("Enter 8 data bytes.\n");
        for (int i = 0; i < 8; i++) {
            printf("Enter data byte %d:\n", i + 1);   // show J1939 numbering (1-8) to the user
            scanf("%x", &userData);
            msg.data[i] = userData;
        }

        // Pull the PGN out of the label:
        // shift right 8 bits to drop the source address, then mask to keep 16 bits
        uint16_t pgn = (msg.label >> 8) & 0xFFFF;

        // PGN 0xFEEE (ET1): coolant temp is byte 1, scale 1, offset -40
        if (pgn == 0xFEEE) {
            if (msg.data[0] == 0xFF) {   // 0xFF = signal not available
                printf("Coolant Temperature: Not Available\n");
            }
            else {
                float coolant = msg.data[0] - 40;
                printf("Coolant Temperature: %.1f C\n", coolant);
            }
        }

        // PGN 0xF004 (EEC1): engine speed is bytes 4-5, scale 0.125 RPM
        else if (pgn == 0xF004) {
            // J1939 sends the smallest byte first, so byte 5 (data[4]) is the high byte.
            // Shift it up 8 bits and OR in byte 4 (data[3]) to build the full value.
            uint16_t raw = ((uint16_t)msg.data[4] << 8) | msg.data[3];

            if (raw == 0xFFFF) {   // both bytes 0xFF = not available
                printf("Engine Speed: Not Available\n");
            }
            else {
                float rpm = raw * 0.125f;
                printf("Engine Speed: %.1f RPM\n", rpm);
            }
        }

        // PGN 0xFEEF (EFL/P1): oil pressure is byte 4, scale 4 kPa
        else if (pgn == 0xFEEF) {
            if (msg.data[3] == 0xFF) {   // 0xFF = signal not available
                printf("Oil Pressure: Not Available\n");
            }
            else {
                float oilPressure = msg.data[3] * 4;
                printf("Oil Pressure: %.1f kPa\n", oilPressure);
            }
        }

        // Any other PGN isn't supported in this version
        else {
            printf("Unknown message\n");
        }

        // Ask whether to decode another message.
        // The space before %c skips the leftover Enter from the last input.
        printf("Decode another? (y/n): ");
        scanf(" %c", &again);
        if (again != 'y')
            break;
    }

    return 0;
}
