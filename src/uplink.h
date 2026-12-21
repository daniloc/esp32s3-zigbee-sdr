#pragma once
#include "live.h"
namespace uplink {
// 24 symbols = 384 us. A single bank can hold 24 symbols plus the
// half-chip Q tail. Refill the preceding bank while the DAC is busy.
static uint8_t packet[133];
static int lengths[13];
static int prev[12];
static uint32_t worst;
static int nr;
static inline int symbol(int n) { return (packet[n / 2] >> ((n & 1) * 4)) & 15; }
static IRAM_ATTR void fill(int k, int symbols) {
    uint32_t *dst = live::bank(2 - k % 3);
    int sign = prev[k];
    int gap = k ? ESP_SDR_SEAM_CYCLES / 6 : 0;
    int end = min(24 * k + 24, symbols);
    for (int j = 24 * k; j < end; j++) {
        int s = symbol(j);
        memcpy(dst, live::lut[s] + gap, (640 - gap) * 4);
        for (int t = gap; t < 20; t++)
            dst[t - gap] |= esp_sdr_tx_word(0, sign * radio::pulse[t + 20]);
        sign = (phy::chips(s) & 1) ? 1 : -1;
        dst += 640 - gap;
        gap = 0;
    }
    if (k == nr - 1) {
        for (int t = 0; t < 20; t++)
            dst[t] = esp_sdr_tx_word(0, sign * radio::pulse[t + 20]);
        memset(dst + 20, 0, 80);
    }
}
static IRAM_ATTR bool send(const uint8_t *body, int len) {
    if (len < 3 || len > 125 || esp_sdr_get_freq() != radio::mhz)
        return false;
    packet[4] = 0xa7;
    packet[5] = len + 2;
    memcpy(packet + 6, body, len);
    uint16_t crc = phy::fcs(body, len);
    packet[len + 6] = crc;
    packet[len + 7] = crc >> 8;
    int symbols = 2 * (len + 8);
    nr = (symbols + 23) / 24;
    for (int k = 0; k < nr; k++) {
        lengths[k] = min(24, symbols - 24 * k) * 640 - (k ? ESP_SDR_SEAM_CYCLES / 6 : 0) +
                     (k == nr - 1 ? 40 : 0);
        prev[k] = k ? ((phy::chips(symbol(24 * k - 1)) & 1) ? 1 : -1) : 0;
        if (k < 3)
            fill(k, symbols);
    }
    worst = 0;
    esp_sdr_tx_set_gain(7);
    if (esp_sdr_dac_begin(ESP_SDR_RATE_40MSPS))
        return false;
    uint32_t base = REG_READ(live::usage) & ~live::mask;
    auto irq = XTOS_SET_INTLEVEL(XCHAL_EXCM_LEVEL);
    bool ok = true;
    uint32_t select = base | (4u << live::shift);
    uint32_t mode = BIT(31) | lengths[0];
    REG_WRITE(live::usage, select);
    REG_WRITE(live::dac, 0);
    REG_WRITE(live::dac, mode);
    for (int k = 0; k < nr; k++) {
        uint32_t started = esp_cpu_get_cycle_count();
        esp_rom_delay_us(20);
        REG_WRITE(live::dac, mode | BIT(19));
        REG_WRITE(live::dac, mode);
        if (k >= 1 && k + 2 < nr) {
            fill(k + 2, symbols);
            unsigned cost = esp_cpu_get_cycle_count() - started;
            if (cost > worst)
                worst = cost;
        }
        uint32_t next = base | (1u << (live::shift + 2 - (k + 1) % 3));
        mode = BIT(31) | lengths[k + 1];
        while (!(REG_READ(live::dac) & BIT(18))) {
            if (esp_cpu_get_cycle_count() - started > 130000) {
                ok = false;
                break;
            }
        }
        if (!ok || k + 1 == nr)
            break;
        REG_WRITE(live::usage, next);
        REG_WRITE(live::dac, 0);
        REG_WRITE(live::dac, mode);
    }
    XTOS_RESTORE_INTLEVEL(irq);
    esp_sdr_dac_end();
    return ok;
}
} // namespace uplink
