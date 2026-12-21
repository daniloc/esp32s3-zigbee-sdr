#pragma once
#include "commission.h"
#include "uplink.h"
namespace client {
static uint8_t nwkSeq, apsSeq;
static bool send(uint8_t *aps, int len, bool broadcast = false) {
    if (!joined || len > 90 || len < 2 || (counter == limit && !reserve()))
        return false;
    uint8_t mac[125] = {0x61,
                        0x88,
                        ++seq,
                        uint8_t(radio::pan),
                        uint8_t(radio::pan >> 8),
                        0,
                        0,
                        uint8_t(shortAddress),
                        uint8_t(shortAddress >> 8)};
    uint8_t *n = mac + 9;
    n[0] = 0x48;
    n[1] = 2;
    if (broadcast) {
        n[2] = 0xfd;
        n[3] = 0xff;
    }
    memcpy(n + 4, &shortAddress, 2);
    n[6] = 30;
    n[7] = ++nwkSeq;
    n[8] = 0x28;
    memcpy(n + 9, &counter, 4);
    ++counter;
    memcpy(n + 13, eui, 8);
    n[21] = keyId;
    if (!protect(true, key, n, 8, 22, len, aps))
        return false;
    esp_sdr_rx_span span{};
    for (int attempt = 0; attempt < 3; attempt++) {
        if (attempt)
            delay(8 + (esp_random() % 18));
        if (!uplink::send(mac, 35 + len))
            continue;
        esp_sdr_rx_burst b{};
        if (esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS, 14500, &b, 0, 0, &span.t0))
            continue;
        span.segs = 1;
        span.seg[0] = {b.words, b.count};
        process(span);
        if (f.length == 5 && (f.data[0] & 7) == 2 && f.data[2] == seq)
            return true;
    }
    return false;
}
static void announce() {
    uint8_t aps[] = {8, 0, 0x13, 0, 0, 0, 0, ++apsSeq, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x8c};
    aps[8] = apsSeq;
    memcpy(aps + 9, &shortAddress, 2);
    memcpy(aps + 11, eui, 8);
    bool ack = send(aps, sizeof(aps), true);
    Serial.printf("device announce macACK=%u refill=%lu/92160\n", ack, uplink::worst);
}
#include "interview.h"
static void downlink(uint8_t *n, int len) {
    if (len < 8 || word(n + 2) != shortAddress || word(n + 4) != 0 || (n[0] & 0x3f) != 8)
        return;
    if (!joined && n[1] == 0 && len == 62) {
        Serial.printf("commissioning envelope length=%d control=%02x mode=%02x sourceMatch=%d\n",
                      len - 8, n[8], n[10], !memcmp(n + 15, parent, 8));
        if (accept(n + 8, len - 8, eui, parent)) {
            Serial.println("trust center transport authenticated");
            apsSeq = esp_random();
            nwkSeq = esp_random();
            announce();
        }
        return;
    }
    uint8_t aps[127] = {};
    int count = open(n, len, parent, aps);
    Serial.printf("authenticated APS bytes=%d control=%02x cluster=%04x\n", count, aps[0],
                  word(aps + 2));
    if (count)
        interview(aps, count);
}
} // namespace client
