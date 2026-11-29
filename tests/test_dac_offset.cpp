// Pruefung von DacFormat.h: Offset-Binary fuer alle DAC-Breiten (exhaustiv ueber den Wertebereich)
#include "../DacFormat.h"
#include <cstdio>
#include <cstdlib>

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { std::printf("FAIL: " __VA_ARGS__); std::printf("\n"); ++failures; } } while (0)

int main() {
    const int widths[] = { 8, 10, 12, 14, 16 };           // 8 gilt auch fuer "8 Bit in 16 Bit"
    for (int bits : widths) {
        const int center = 1 << (bits - 1);
        const int limit  = center - 1;                    // groesster Betrag der Engines (bitScale)
        int prev = -1;
        for (int v = -limit; v <= limit; ++v) {
            int out = to_offset_binary(v, bits);
            CHECK(out == v + center, "bits=%d v=%d out=%d", bits, v, out);
            CHECK(out >= 1 && out <= 2 * center - 1, "bits=%d v=%d out=%d out of range", bits, v, out);
            CHECK(prev < 0 || out == prev + 1, "bits=%d not monotonic at v=%d", bits, v);
            prev = out;
        }
        CHECK(to_offset_binary(0, bits) == center, "bits=%d silence is not the middle", bits);
        CHECK(to_offset_binary(-limit, bits) == 1, "bits=%d lowest value", bits);
        CHECK(to_offset_binary(limit, bits) == 2 * center - 1, "bits=%d highest value", bits);
    }
    // die Streamer-Engines speichern das Ergebnis in einem int16: gleiches Bitmuster
    const int16_t stored = static_cast<int16_t>(to_offset_binary(32767, 16));
    CHECK(static_cast<uint16_t>(stored) == 65535, "16 bit round trip through int16 storage");
    std::printf(failures ? "FAILED\n" : "OK\n");
    return failures ? 1 : 0;
}
