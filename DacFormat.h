#ifndef DACFORMAT_H
#define DACFORMAT_H

// Offset-Binary fuer DACs mit unsigned Eingang (R2R-Leitern, unsigned DAC-Eingaenge).
//
// Die Engines rechnen vorzeichenbehaftet (Zweierkomplement) mit +-(2^(bits-1)-1). Offset-Binary
// addiert die Mitte des Wertebereichs, 2^(bits-1): 128 bei 8 Bit (auch "8 Bit in 16 Bit"), 512 bei
// 10, 2048 bei 12, 8192 bei 14 und 32768 bei 16 Bit. Der Wertebereich wird dadurch 1 .. 2^bits-1,
// die Mitte 2^(bits-1) entspricht Stille. Das Ergebnis ist ein unsigned Wert in 16 Bit.
//
// bits = effektive DAC-Breite der Werte (816 = 8 Bit in einem 16-Bit-Wort -> 8).
#include <cstdint>

inline uint16_t to_offset_binary(int32_t value, int bits) {
    return static_cast<uint16_t>(value + (int32_t(1) << (bits - 1)));
}

#endif // DACFORMAT_H
