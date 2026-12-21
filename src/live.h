#pragma once
#include "radio.h"
#include "soc/sensitive_reg.h"
#include <xtensa/xtruntime.h>

// Single channel RX, alternating two SRAM banks. The third holds an immediate
// ACK, staged by the other core as soon as the sequence byte is available.
namespace live {
static constexpr uint32_t ctrl = 0x60033d5c, idx = ctrl + 4, dac = ctrl + 8;
static constexpr uint32_t usage = SENSITIVE_INTERNAL_SRAM_USAGE_3_REG;
static constexpr uint32_t mask = SENSITIVE_INTERNAL_SRAM_MAC_DUMP_USAGE_M;
static constexpr int shift = SENSITIVE_INTERNAL_SRAM_MAC_DUMP_USAGE_S;
static constexpr int block = 1024;
static uint32_t *bank(int n) { return (uint32_t *)(0x3fcb0000U + n * 65536); }
static uint32_t code[16];
static uint8_t pop[256], prefix[4096];
static uint32_t lut[16][640];
static volatile int request = -1, ready = -1;
static volatile bool preparing = false;
static unsigned lag, peak, misses, headers, failures, sent, lastAck, received;
static int rxWait, ackSlack;
static phy::Frame reply;
static uint32_t ackAt;
static bool gotAck, pending;

inline void prepareAck(int seq) {
    uint8_t a[] = {0, 0, 0, 0, 0xa7, 5, 2, 0, uint8_t(seq), 0, 0};
    uint16_t v = phy::fcs(a + 6, 3);
    a[9] = v;
    a[10] = v >> 8;
    uint32_t *out = bank(0);
    int prev = 0;
    for (int j = 0; j < 22; j++) {
        int s = (a[j / 2] >> ((j & 1) * 4)) & 15;
        memcpy(out, lut[s], sizeof(lut[s]));
        for (int k = 0; k < 20; k++)
            out[k] |= esp_sdr_tx_word(0, prev * radio::pulse[k + 20]);
        prev = (phy::chips(s) & 1) ? 1 : -1;
        out += 640;
    }
    for (int k = 0; k < 20; k++)
        out[k] = esp_sdr_tx_word(0, prev * radio::pulse[k + 20]);
    memset(out + 20, 0, 80);
}
static TaskHandle_t helper;
static void helperTask(void *) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        preparing = true;
        const uint32_t start = esp_cpu_get_cycle_count();
        while (request == -1 && esp_cpu_get_cycle_count() - start < 240 * 14000) {
        }
        int seq = request;
        if (seq >= 0) {
            prepareAck(seq);
            ready = seq;
        }
        preparing = false;
    }
}
inline void init() {
    for (int k = 0; k < 256; k++)
        pop[k] = __builtin_popcount(k);
    for (int s = 0; s < 16; s++) {
        code[s] = phy::transitions(s);
        auto sign = [&](int c) { return (phy::chips(s) & (0x80000000U >> c)) ? 1 : -1; };
        for (int k = 0; k < 640; k++) {
            int i = sign(k / 40 * 2) * radio::pulse[k % 40];
            int q = k < 20 ? 0 : sign((k - 20) / 40 * 2 + 1) * radio::pulse[(k - 20) % 40];
            lut[s][k] = esp_sdr_tx_word(i, q);
        }
    }
    for (int i = 0; i < 4096; i++) {
        int d = __builtin_popcount((i ^ code[0]) & 4095);
        prefix[i] = (d <= 2 || d >= 10);
    }
    xTaskCreatePinnedToCore(helperTask, "ack", 3072, nullptr, 9, &helper, 0);
}
static inline __attribute__((always_inline)) int distance(uint32_t x) {
    return pop[x & 255] + pop[(x >> 8) & 255] + pop[(x >> 16) & 255] + pop[(x >> 24) & 127];
}
struct Stream {
    uint32_t reg[2] = {}, polarity = 0;
    int pos = 0, next = 0, nibble = -4, zeros = 0, phase = 0, oldI = 0, oldQ = 0, midI = 0,
        midQ = 0;
    int tailI = 0, tailQ = 0;
    uint8_t lo = 0;
    uint16_t crc = 0;
    int len = 0, quality = 0;
    uint8_t buf[127];
    void reset() {
        next = 0;
        zeros = 0;
        nibble = -4;
        crc = 0;
        quality = 0;
    }
    __attribute__((noinline)) bool consume() {
        if (!next) {
            int a = distance(reg[0] ^ code[0]), b = distance(reg[1] ^ code[0]);
            int ea = a > 15 ? 31 - a : a, eb = b > 15 ? 31 - b : b;
            if (ea > 4 && eb > 4)
                return false;
            phase = eb < ea;
            polarity = (phase ? b : a) > 15 ? ~0U : 0;
            next = pos + 32;
            zeros = 1;
            return false;
        }
        auto w = reg[phase] ^ polarity;
        next += 32;
        int d = distance(w ^ code[0]);
        if (nibble == -4 && d <= 8 && zeros <= 8) {
            if (distance(reg[1 - phase] ^ polarity ^ code[0]) < d)
                phase = 1 - phase;
            ++zeros;
            return false;
        }
        int best = 0;
        for (int s = 1; s < 16; s++) {
            int e = distance(w ^ code[s]);
            if (e < d) {
                d = e;
                best = s;
            }
        }
        if (nibble == -4 && (zeros < 2 || best != 7 || d > 7)) {
            reset();
            return false;
        }
        if (nibble == -3 && (best != 10 || d > 7)) {
            reset();
            return false;
        }
        if (nibble == -3)
            ++headers;
        if ((nibble & 1) == 0)
            lo = best;
        uint8_t byte = lo + (best << 4);
        if (nibble == -1) {
            len = byte;
            if (len < 5 || len > 127) {
                reset();
                return false;
            }
        }
        if (nibble >= 0) {
            quality += d;
            if (nibble & 1) {
                buf[nibble / 2] = byte;
                crc ^= byte;
                for (int i = 0; i < 8; i++)
                    crc = (crc >> 1) ^ ((crc & 1) ? 0x8408 : 0);
                if (nibble == 5 && (buf[0] & 32) && request == -1)
                    request = byte;
                if (nibble + 1 == 2 * len) {
                    if (crc)
                        ++failures;
                    else if (len == 5 && (buf[0] & 7) == 2) {
                        gotAck = true;
                        pending = buf[0] & 16;
                        lastAck = buf[2];
                    } else {
                        reply.length = len;
                        reply.quality = quality;
                        memcpy(reply.data, buf, len);
                        ++received;
                        return true;
                    }
                    reset();
                    return false;
                }
            }
        }
        ++nibble;
        return false;
    }
    __attribute__((noinline)) bool feed(const uint32_t *data) {
        for (int k = 0; k < block; k += 8) {
            // Integrate two samples in each half-chip. Signed samples
            // are independently extended, never added across I/Q fields.
            int a = 0, b = 0, c = 0, d = 0;
#pragma GCC unroll 4
            for (int j = 0; j < 4; j += 2) {
                uint32_t x = data[k + j], y = data[k + j + 4];
                a += esp_sdr_rx_i(x);
                b += esp_sdr_rx_q(x);
                c += esp_sdr_rx_i(y);
                d += esp_sdr_rx_q(y);
            }
            int i = a + c, q = b + d, u = a + tailI, v = b + tailQ;
            reg[0] = reg[0] * 2 + (oldI * q > oldQ * i);
            reg[1] = reg[1] * 2 + (midI * v > midQ * u);
            oldI = i;
            oldQ = q;
            midI = u;
            midQ = v;
            tailI = c;
            tailQ = d;
            ++pos;
            if ((next ? pos == next : (prefix[reg[0] & 4095] | prefix[reg[1] & 4095])) && consume())
                return true;
        }
        return false;
    }
};
static Stream stream;
// A block rollover may discard a few samples at the boundary. Keep the
// sample clock fixed, so the DSSS correlator absorbs a local chip error.
static IRAM_ATTR bool listen(int us) {
    lag = peak = 0;
    uint32_t saved = REG_READ(usage), base = saved & ~mask;
    REG_WRITE(ctrl, 0);
    REG_WRITE(0x60033d90, 0xc2040);
    REG_WRITE(usage, base | (4u << shift));
    constexpr uint32_t run = BIT(31) | BIT(17) | BIT(16) | BIT(14);
    uint32_t t = esp_cpu_get_cycle_count();
    REG_WRITE(ctrl, run);
    int active = 2;
    uint32_t at = REG_READ(idx) & 16383;
    uint32_t from = (at / block) * block;
    bool found = false;
    for (int i = 0; i < us / 64; i++) {
        uint32_t now;
        while (((REG_READ(idx) - from) & 16383) < block) {
            if (esp_cpu_get_cycle_count() - t > uint32_t(us + 300) * 240)
                goto finish;
        }
        int next = 3 - active;
        REG_WRITE(usage, base | (1u << (shift + next)));
        now = esp_cpu_get_cycle_count();
        uint32_t late = (REG_READ(idx) - from - block) & 16383;
        if (late > lag)
            lag = late;
        if (late > block / 2) {
            ++misses;
            break;
        }
        found = stream.feed(bank(active) + from);
        uint32_t cost = esp_cpu_get_cycle_count() - now;
        if (cost > peak)
            peak = cost;
        if (found) {
            ackAt = now - (late + block - (stream.pos % (block / 8)) * 8) * 15 + 192 * 240;
            if (stream.pos % (block / 8) == 0)
                ackAt += block * 15;
            break;
        }
        active = next;
        from = (from + block) & 16383;
    }
finish:
    REG_WRITE(ctrl, 0);
    REG_WRITE(usage, saved);
    return found;
}
static IRAM_ATTR bool respond() {
    if (ready != reply.data[2])
        return false;
    uint32_t saved = REG_READ(usage);
    if (esp_sdr_dac_begin(ESP_SDR_RATE_40MSPS))
        return false;
    uint32_t mode = BIT(31) | 14120;
    ackSlack = int32_t(ackAt - esp_cpu_get_cycle_count()) / 240;
    bool success = false;
    if (ackSlack >= -10) {
        REG_WRITE(usage, (saved & ~mask) | (1u << shift));
        REG_WRITE(dac, 0);
        while (int32_t(ackAt - esp_cpu_get_cycle_count()) > 0) {
        }
        REG_WRITE(dac, mode);
        esp_rom_delay_us(20);
        REG_WRITE(dac, mode | BIT(19));
        REG_WRITE(dac, mode);
        while (!(REG_READ(dac) & BIT(18)) &&
               int32_t(esp_cpu_get_cycle_count() - ackAt) < 240 * 500) {
        }
        success = (REG_READ(dac) & BIT(18)) != 0;
    }
    esp_sdr_dac_end();
    return success;
}
static void receive(int us, const uint8_t *eui, uint16_t address, bool allowAck) {
    gotAck = pending = false;
    reply.length = 0;
    ackSlack = -9999;
    stream = Stream{};
    request = ready = -1;
    if (allowAck && helper)
        xTaskNotifyGive(helper);
    auto key = XTOS_SET_INTLEVEL(XCHAL_EXCM_LEVEL);
    bool ok = listen(us);
    XTOS_RESTORE_INTLEVEL(key);
    if (ok && allowAck && reply.length >= 9) {
        auto d = reply.data;
        bool pan = d[3] + 256 * d[4] == radio::pan;
        bool dest = ((d[1] & 12) == 12 && reply.length >= 15 && !memcmp(d + 5, eui, 8)) ||
                    ((d[1] & 12) == 8 && address < 0xfff8 && d[5] + 256 * d[6] == address);
        if (pan && dest && (d[0] & 32) && respond())
            ++sent;
    }
    request = -2;
    while (preparing)
        delay(1);
}
static void report() {
    Serial.printf("live lag=%u cost=%u/15360 misses=%u sfd=%u bad=%u valid=%u ack=%u pending=%d "
                  "len=%d fc=%04x q=%d sent=%u slack=%d us\n",
                  lag, peak, misses, headers, failures, received, gotAck ? lastAck : 999, pending,
                  reply.length, reply.length ? reply.data[0] + 256 * reply.data[1] : 0,
                  reply.quality, sent, ackSlack);
}
} // namespace live
