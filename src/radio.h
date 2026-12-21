#pragma once
#include <Arduino.h>
#include <esp_sdr/esp_sdr.h>
#include "phy.h"
#if __has_include("network.local.h")
#include "network.local.h"
#else
#include "network.example.h"
#endif

extern "C" {
extern bool esp_sdr_turn_retune;
extern uint32_t esp_sdr_turn_settle_us;
int esp_sdr_dac_begin(enum esp_sdr_rate);
void esp_sdr_dac_end(void);
}

namespace radio {
static_assert(testChannel >= 11 && testChannel <= 26, "Invalid Zigbee channel");
static_assert(testPanId >= 0 && testPanId <= 0xffff, "Use a 16-bit PAN ID");
constexpr int mhz = 2405 + (testChannel - 11) * 5;
constexpr uint16_t pan = testPanId;
constexpr bool configured = pan != 0xffff;
static size_t counts[3];
static uint32_t rxDelay;
static int16_t pulse[40];

// MSK equivalent of the half-sine DSSS signal, sampled at 40 MS/s.
// Each new I or Q chip starts halfway through the other channel's pulse.
inline void init() {
    for (int k = 0; k < 40; k++)
        pulse[k] = lround(230 * sin(M_PI * k / 40));
    esp_sdr_turn_retune = false;
    esp_sdr_turn_settle_us = 25;
}
inline bool stage(const uint8_t *body, int len, bool invert) {
    if (len < 3 || len > 29)
        return false;
    uint8_t packet[37] = {0, 0, 0, 0, 0xa7, uint8_t(len + 2)};
    memcpy(packet + 6, body, len);
    uint16_t crc = phy::fcs(body, len);
    packet[len + 6] = crc;
    packet[len + 7] = crc >> 8;
    int length = (len + 8) * 64;
    auto chip = [&](int j) {
        if (j < 0 || j >= length)
            return 0;
        int s = (packet[j / 64] >> ((j & 32) ? 4 : 0)) & 15;
        return int((phy::chips(s) >> (31 - j % 32)) & 1) * 2 - 1;
    };
    constexpr int gap = ESP_SDR_SEAM_CYCLES / 6;
    int total = length * 20 + 20 + 160;
    int at = 0;
    for (int bank = 0; bank < 3; bank++) {
        size_t capacity;
        uint32_t *dst = esp_sdr_tx_loop_buf(bank, &capacity);
        int count = bank < 2 ? total / 3 : total - at;
        if (!dst || count < 256 || count > 16380 || count > int(capacity))
            return false;
        counts[bank] = count;
        for (int k = 0; k < count; k++, at++) {
            int t = at - 80;
            int i = t >= 0 ? chip(t / 40 * 2) * pulse[t % 40] : 0;
            int q = t >= 20 ? chip((t - 20) / 40 * 2 + 1) * pulse[(t - 20) % 40] : 0;
            dst[k] = esp_sdr_tx_word(i, invert ? -q : q);
        }
        at += gap;
    }
    return true;
}
inline int exchange(esp_sdr_rx_span &span, int gain, bool shortRx = false, bool live = false) {
    if (esp_sdr_get_freq() != mhz || gain < 0 || gain > 10)
        return -EINVAL;
    esp_sdr_tx_set_gain(gain);
    int err = esp_sdr_dac_begin(ESP_SDR_RATE_40MSPS);
    if (err)
        return err;
    uint32_t t = esp_cpu_get_cycle_count() + 240 * 25;
    err = esp_sdr_tx_fire_frame(counts, t);
    esp_sdr_dac_end();
    if (err)
        return err;
    if (live)
        return 0;
    if (shortRx) {
        esp_sdr_rx_burst b{};
        err = esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS, 14000, &b, 0, 0, &span.t0);
        span.segs = 1;
        span.count = b.count;
        span.seg[0] = {b.words, b.count};
    } else
        err = esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, 46080, 0, 0, nullptr, nullptr, &span);
    rxDelay = (uint32_t(span.t0) - t - (counts[0] + counts[1] + counts[2]) * 6 -
               2 * ESP_SDR_SEAM_CYCLES) /
              240;
    return err;
}
} // namespace radio
