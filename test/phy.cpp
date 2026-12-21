#include "../src/phy.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

// Independently synthesize the staggered, half-sine I/Q pulses. The decoder
// works on differences in phase and is unaware of the input pulse timing.
static bool decode(const uint8_t *frame, size_t n, int invert, int offsetHz, int delay) {
    phy::Decoder receiver;
    receiver.begin();
    int i = 0, q = 0;
    for (int t = 0; t < 10000; t++) {
        int j = t - 1500 - delay;
        auto chip = [&](int k) {
            if (k < 0 || k >= int(n) * 64)
                return 0;
            int v = (frame[k / 64] >> (k % 64 >= 32 ? 4 : 0)) & 15;
            return int((phy::chips(v) >> (31 - k % 32)) & 1) * 2 - 1;
        };
        constexpr double pi = 3.14159265358979323846;
        double a = sin(pi * (j & 15) / 16) * chip((j >> 4) * 2);
        double b = sin(pi * ((j - 8) & 15) / 16) * chip(((j - 8) >> 4) * 2 + 1);
        double phi = offsetHz * 2 * pi * t / 16e6;
        i += round(60 * (a * cos(phi) - b * sin(phi)));
        q += round(60 * invert * (b * cos(phi) + a * sin(phi)));
        if (t & 1) {
            receiver.pair(i, q);
            i = q = 0;
        }
    }
    phy::Frame result{};
    bool found = receiver.find(result);
    if (found) {
        assert(result.length == frame[5] && size_t(result.length) + 6 == n);
        assert(!memcmp(result.data, frame + 6, result.length));
    }
    return found;
}

int main() {
    assert(phy::fcs((const uint8_t *)"123456789", 9) == 0x2189);
    uint8_t frame[] = {0, 0, 0, 0, 0xa7, 10, 0x03, 0x08, 0x55, 0xff, 0xff, 0xff, 0xff, 0x07, 0, 0};
    uint16_t crc = phy::fcs(frame + 6, frame[5] - 2);
    frame[14] = crc;
    frame[15] = crc >> 8;
    for (int invert : {-1, 1})
        for (int offset = -4; offset < 5; offset++)
            for (int delay = 0; delay < 8; delay++)
                assert(decode(frame, sizeof(frame), invert, offset * 25000, delay));
    frame[14] ^= 1;
    assert(!decode(frame, sizeof(frame), 1, 0, 0));
    frame[14] ^= 1;
    frame[5] = 128;
    assert(!decode(frame, sizeof(frame), 1, 0, 0));
    frame[5] = 10;
    frame[4] = 0;
    assert(!decode(frame, sizeof(frame), 1, 0, 0));
    puts("144 waveform cases passed. Bad FCS, invalid length and missing SFD rejected.");
}
