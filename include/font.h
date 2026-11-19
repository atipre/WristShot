#ifndef WRISTSHOT_FONT_H
#define WRISTSHOT_FONT_H

#include <stdint.h>

// Printable ASCII 32..126, one byte per row, least-significant bit on the left.
extern const uint8_t font6x12[95][12];
extern const uint8_t font8x16[95][16];

#endif
