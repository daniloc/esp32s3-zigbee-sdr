#pragma once
#include <stdint.h>
#include <stddef.h>

namespace phy {
// IEEE 802.15.4 2.4 GHz DSSS. Bit 31 is the first chip on air.
constexpr uint32_t chips(int s) {
    const uint32_t base = (s & 8) ? 0x8c96077bU : 0xd9c3522eU;
    int n = 4 * (s & 7);
    return n ? (base >> n) | (base << (32 - n)) : base;
}
// Adjacent chips alternate I and Q. Ignore the transition between symbols.
constexpr uint32_t transitions(int s) {
    return (chips(s) ^ (chips(s) >> 1) ^ 0x55555555U) & 0x7fffffff;
}
inline uint16_t fcs(const uint8_t *bytes, int n) {
    uint16_t v = 0;
    for (int i = 0; i < n; ++i) {
        v ^= bytes[i];
        for (int k = 0; k < 8; ++k)
            v = (v >> 1) ^ ((v & 1) ? 0x8408 : 0);
    }
    return v;
}
inline int errors(uint32_t a, uint32_t b) { return __builtin_popcount((a ^ b) & 0x7fffffff); }
struct Frame {
    uint8_t data[127];
    int length, quality;
};
struct Decoder {
    uint32_t code[16];
    // Four samples per chip after pairwise averaging at 16 MS/s.
    static constexpr int phases = 4;
    static constexpr int maxChips = 5850;
    uint8_t bits[phases][maxChips];
    int count[phases];
    unsigned syncs = 0, headers = 0, badCrc = 0, shortRx = 0;
    int prevI[4], prevQ[4], isum, qsum, index;
    Decoder() {
        for (int s = 0; s < 16; ++s)
            code[s] = transitions(s);
    }
    void begin() {
        index = isum = qsum = 0;
        for (int p = 0; p < 4; ++p)
            count[p] = prevI[p] = prevQ[p] = 0;
    }
    // One discriminator sample every 125 ns. Overlapping integrate-and-dump.
    void pair(int i, int q) {
        const int p = index++ & 3;
        isum += i - prevI[p];
        qsum += q - prevQ[p];
        prevI[p] = i;
        prevQ[p] = q;
        if (index > 4 && count[p] < maxChips)
            bits[p][count[p]++] = (lastI[p] * qsum - lastQ[p] * isum) > 0;
        lastI[p] = isum;
        lastQ[p] = qsum;
    }
    int lastI[4], lastQ[4];
    int symbol(int p, int at, uint32_t polarity, int &distance) const {
        uint32_t word = 0;
        for (int k = 0; k < 32; k++)
            word = (word << 1) | bits[p][at + k];
        int best = -1;
        distance = 32;
        for (int s = 0; s < 16; s++) {
            int d = errors(word ^ polarity, code[s]);
            if (d < distance) {
                distance = d;
                best = s;
            }
        }
        return best;
    }
    bool decode(int p, int at, uint32_t polarity, Frame &out) {
        int zeros = 1, d;
        auto next = [&]() {
            if (at + 32 > count[p])
                return -1;
            int s = symbol(p, at, polarity, d);
            at += 32;
            return s;
        };
        int s = next();
        while (s == 0 && d <= 7 && zeros < 8) {
            ++zeros;
            s = next();
        }
        if (zeros < 3)
            return false;
        ++syncs;
        if (s != 7 || d > 7 || next() != 10 || d > 7)
            return false;
        ++headers;
        int lo = next(), hi = next();
        if (lo < 0 || hi < 0 || hi > 7)
            return false;
        int n = lo + 16 * hi;
        if (n < 5)
            return false;
        if (at + n * 64 > count[p]) {
            ++shortRx;
            return false;
        }
        out.length = n;
        out.quality = 0;
        for (int j = 0; j < n; j++) {
            lo = next();
            out.quality += d;
            hi = next();
            out.quality += d;
            out.data[j] = lo + 16 * hi;
        }
        if (fcs(out.data, n)) {
            ++badCrc;
            return false;
        }
        return true;
    }
    bool find(Frame &out) {
        for (int p = 0; p < phases; p++) {
            uint32_t word = 0;
            for (int k = 0; k < count[p] - 128; k++) {
                word = (word << 1) | bits[p][k];
                if (k < 31)
                    continue;
                int d = errors(word, code[0]);
                if (d > 4 && d < 27)
                    continue;
                if (decode(p, k + 1, d > 15 ? ~0U : 0U, out))
                    return true;
            }
        }
        return false;
    }
};
} // namespace phy
