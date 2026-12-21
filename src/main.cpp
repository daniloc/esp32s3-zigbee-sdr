#include <Arduino.h>
#include <esp_sdr/esp_sdr.h>
#include "live.h"
#include "esp_mac.h"
#ifdef TT_FEATHER_TFT
#include "feather.h"
#endif
extern "C" void sdr_os_init(void);

static phy::Decoder rx;
static int status;
static uint8_t eui[8], seq;
static uint16_t shortAddress = 0xffff;
static uint32_t openUntil;
static phy::Frame f;
static uint16_t word(const uint8_t *p) { return p[0] + 256 * p[1]; }
static unsigned ok, fail, valid, target;
static uint32_t joinedAt, lastPoll, lastContact;
static unsigned polls, confirmed;
void setup() {
    Serial.begin(115200);
    delay(800);
#ifdef TT_FEATHER_TFT
    panel::init();
#endif
    sdr_os_init();
    status = esp_sdr_init();
    if (!status)
        status = esp_sdr_set_freq(radio::mhz);
    radio::init();
    live::init();
    uint8_t mac[6] = {};
    if (esp_efuse_mac_get_default(mac) != ESP_OK)
        status = -1;

    eui[0] = mac[5];
    eui[1] = mac[4];
    eui[2] = mac[3];
    eui[3] = 0xfe;
    eui[4] = 0xff;
    eui[5] = mac[2];
    eui[6] = mac[1];
    eui[7] = mac[0];
    seq = esp_random();
    if (!radio::configured)
        Serial.println("Join disabled. Set src/network.local.h and rebuild.");
}
static bool process(const esp_sdr_rx_span &span) {
    int i = 0, q = 0;
    bool odd = false;
    rx.begin();
    for (unsigned s = 0; s < span.segs; s++) {
        auto words = span.seg[s].words;
        for (unsigned j = 0; j < span.seg[s].count; j++) {
            auto w = words[j];
            i += esp_sdr_rx_i(w);
            q += esp_sdr_rx_q(w);
            if (odd) {
                rx.pair(i, q);
                i = q = 0;
            }
            odd = !odd;
        }
    }
    f.length = 0;
    unsigned s = rx.headers, crc = rx.badCrc;
    if (!rx.find(f)) {
        if (rx.headers > s && openUntil == 1)
            Serial.printf("partial sfd=%u badcrc=%u length=%d q=%d\n", rx.headers - s,
                          rx.badCrc - crc, f.length, f.quality);
        f.length = 0;
        return false;
    }
    if (openUntil == 1)
        Serial.printf("valid len=%u type=%u seqmatch=%u q=%d\n", f.length, f.data[0] & 7,
                      f.data[2] == seq, f.quality);
    ++valid;
    bool ours = f.length >= 9 && (f.data[3] + 256 * f.data[4]) == radio::pan;
    if (ours && (f.data[0] & 7) == 0 && (f.data[1] & 0xcc) == 0x80 && f.length >= 15) {
        Serial.printf("beacon parent=%04x permit=%d capacity=%d errors=%d\n",
                      f.data[5] + 256 * f.data[6], f.data[8] >> 7, f.data[13] >> 7, f.quality);
        if (word(f.data + 5) == 0 && (f.data[8] & 0x80) && (f.data[13] & 0x80))
            openUntil = millis() + 4500;
        return true;
    }
    if (ours && (f.data[1] & 12)) {
        ++target;
        Serial.printf("ZHA frame type=%u bytes=%d errors=%d\n", f.data[0] & 7, f.length, f.quality);
    }
    return false;
}
static void discover(bool invert, int gain) {
    const uint8_t request[] = {3, 8, uint8_t(esp_random()), 255, 255, 255, 255, 7};
    if (!radio::stage(request, sizeof(request), invert))
        return;
    esp_sdr_rx_span span{};
    unsigned sfd = rx.headers;
    int e = radio::exchange(span, gain);
    bool seen = !e && process(span);
    Serial.printf("discovery err=%d invert=%d gain=%d rxWait=%lu us sfd=%u match=%d\n", e, invert,
                  gain, radio::rxDelay, rx.headers - sfd, seen);
}
static uint8_t parent[8];
#include "endpoint.h"
static void dispatch() {
    auto d = live::reply.data;
    if (live::reply.length > 21 && (word(d) & 0xcc47) == 0x8841 && word(d + 3) == radio::pan &&
        word(d + 5) == shortAddress && word(d + 7) == 0) {
        lastContact = millis();
        live::report();
        client::downlink(d + 9, live::reply.length - 11);
    }
}
static void pollParent() {
    if (shortAddress >= 0xfff8)
        return;
    uint8_t poll[] = {0x63,
                      0x88,
                      ++seq,
                      uint8_t(radio::pan),
                      uint8_t(radio::pan >> 8),
                      0,
                      0,
                      uint8_t(shortAddress),
                      uint8_t(shortAddress >> 8),
                      4};
    if (!radio::stage(poll, sizeof(poll), false))
        return;
    esp_sdr_rx_span span{};
    if (radio::exchange(span, 7, false, true))
        return;
    live::receive(8768, eui, shortAddress, true);
    ++polls;
#ifdef TT_FEATHER_TFT
    panel::history = (panel::history << 1) | (live::gotAck && live::lastAck == seq);
#endif
    if (live::gotAck && live::lastAck == seq) {
        ++confirmed;
        lastContact = millis();
    }
    dispatch();
}
// Join as a mains-powered end device. Accept only the coordinator on the configured PAN.
static void associate() {
    if (!openUntil || int32_t(openUntil - millis()) <= 0 || shortAddress != 0xffff) {
        Serial.println("no current coordinating beacon permitting association");
        return;
    }
    openUntil = 1;
    uint8_t cmd[] = {0x23,
                     0xc8,
                     ++seq,
                     uint8_t(radio::pan),
                     uint8_t(radio::pan >> 8),
                     0,
                     0,
                     255,
                     255,
                     0,
                     0,
                     0,
                     0,
                     0,
                     0,
                     0,
                     0,
                     1,
                     0x8c};
    memcpy(cmd + 9, eui, 8);
    if (!radio::stage(cmd, sizeof(cmd), false))
        return;
    esp_sdr_rx_span span{};
    int e = radio::exchange(span, 7, false, true);
    if (e)
        return;
    uint8_t poll[] = {
        0x63, 0xc8, 0, uint8_t(radio::pan), uint8_t(radio::pan >> 8), 0, 0, 0, 0, 0, 0, 0, 0,
        0,    0,    4};
    memcpy(poll + 7, eui, 8);
    uint32_t before = millis();
    for (int attempt = 0; attempt < 110; attempt++) {
        if (attempt > 0 && millis() - before >= 500) {
            poll[2] = ++seq;
            if (!radio::stage(poll, sizeof(poll), false))
                return;
            e = radio::exchange(span, 7, false, true);
            if (e)
                return;
            before = millis();
        }
        live::receive(11520, eui, shortAddress, true);
        if (!attempt)
            Serial.printf("association request ack=%d\n", live::gotAck && live::lastAck == seq);
        if (!live::reply.length) {
            delay(1);
            continue;
        }
        live::report();
        f = live::reply;
        auto d = f.data;
        Serial.printf("poll %d bytes=%d fcf=%04x rxWait=%lu us\n", attempt, f.length,
                      f.length ? word(d) : 0, radio::rxDelay);
        if (f.length >= 21 && (word(d) & 0x0c0f) == 0x0c03 && word(d + 3) == radio::pan &&
            !memcmp(d + 5, eui, 8)) {
            int pos = 13 + ((d[0] & 64) ? 0 : 2);
            int mode = d[1] >> 6;
            if (mode == 2 && word(d + pos) != 0)
                return;
            if (mode != 2 && mode != 3)
                return;
            pos += (mode == 3 ? 8 : 2);
            if (f.length != pos + 6 || d[pos] != 2)
                return;
            uint16_t assigned = word(d + pos + 1);
            Serial.printf("association response status=%u address=%04x\n", d[pos + 3], assigned);
            if (!d[pos + 3] && assigned > 0 && assigned < 0xfff8) {
                shortAddress = assigned;
                if (mode == 3)
                    memcpy(parent, d + pos - 8, 8);
                joinedAt = millis();
            }
            return;
        }
        delay(1);
    }
}
void loop() {
    static unsigned last = 0, lastRequest = 0;
    int c = Serial.available() ? Serial.read() : -1;
#ifdef TT_FEATHER_TFT
    // Leave the receiver available for the first trust center messages.
    if (shortAddress == 0xffff || millis() - joinedAt > 1200)
        panel::draw(status, false, client::joined, shortAddress, polls, confirmed, lastContact);
    if (c == '?')
        panel::lightStatus();
    if (c == 'V')
        panel::dump();
    if (panel::joinPressed() && !client::joined)
        c = 'J';
#endif
    if (!status && c >= 0) {
        if (c == '?')
            Serial.printf(
                "address=%04x secure=%d polls=%u confirmed=%u lastContactAgeMs=%u apsSeq=%u\n",
                shortAddress, client::joined, polls, confirmed, millis() - lastContact,
                client::apsSeq);
        if (!radio::configured && c == 'J')
            Serial.println("Join disabled. Set src/network.local.h and rebuild.");
        if (c == 'P')
            pollParent();
        if (c == 'A')
            client::announce();
        if (c == 'L') {
            for (int k = 0; k < 500; k++) {
                live::receive(5056, eui, shortAddress, false);
                if (k % 100 == 0 || live::reply.length)
                    live::report();
                delay(1);
            }
        }
        if (radio::configured && millis() - lastRequest > 1500 && c == 'J') {
            lastRequest = millis();
            if (client::joined) {
                client::announce();
                return;
            }
            shortAddress = 0xffff;
#ifdef TT_FEATHER_TFT
            panel::history = panel::reads = polls = confirmed = lastContact = 0;
            panel::draw(status, true, false, shortAddress, 0, 0, 0, true);
#endif
            openUntil = 0;
#ifdef TT_FEATHER_TFT
            for (int n = 0; n < 10 && !openUntil; n++) {
                if (n)
                    delay(140 + esp_random() % 110);
                discover(false, 7);
            }
#else
            for (int n = 0; n < 5 && !openUntil; n++) {
                discover(false, 4);
                delay(175);
            }
#endif
            associate();
            openUntil = 0;
        }
    }
    if (shortAddress != 0xffff) {
        unsigned age = millis() - joinedAt;
        unsigned interval = age < 30000 ? 340 : 3000;
        if (!client::joined && age > 15000) {
            shortAddress = 0xffff;
            return;
        }
        if (millis() - lastPoll >= interval && age > 320) {
            lastPoll = millis();
            pollParent();
        } else {
            live::receive(11520, eui, shortAddress, true);
            if (live::reply.length)
                dispatch();
        }
        delay(1);
        return;
    }
    esp_sdr_rx_span span{};
    int e = status ? status
                   : esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, 46080, 0, 0, nullptr, nullptr,
                                                &span);
    if (e)
        ++fail;
    else {
        ++ok;
        process(span);
    }
    if (millis() - last >= 2000) {
        last = millis();
        Serial.printf(
            "ms=%u rx=%u err=%d fails=%u sync=%u sfd=%u partial=%u crcErr=%u valid=%u zha=%u\n",
            last, ok, e, fail, rx.syncs, rx.headers, rx.shortRx, rx.badCrc, valid, target);
        delay(5);
    }
}
