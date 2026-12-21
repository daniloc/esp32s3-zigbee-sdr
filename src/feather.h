#pragma once

#include <Adafruit_ST7789.h>
#include "radio.h"
#include "lighting.h"

// Keep the framebuffer out of the internal SRAM banks used by the radio.
namespace panel {
constexpr int width = 240, height = 135;
static Adafruit_ST7789 display(TFT_CS, TFT_DC, TFT_RST);
struct Canvas : GFXcanvas16 {
    Canvas() : GFXcanvas16(panel::width, panel::height, false) {}
    bool allocate() {
        buffer = static_cast<uint16_t *>(ps_malloc(panel::width * panel::height * 2));
        buffer_owned = (buffer != nullptr);
        setTextWrap(false);
        return buffer_owned;
    }
};
static Canvas screen;
static uint32_t refreshed, history;
static unsigned reads, draws;
static constexpr uint16_t bg = 0x0863, band = 0x1106, muted = 0x96da, line = 0x222a, white = 0xf7bf,
                          mint = 0x4ff5, amber = 0xfd68, cyan = 0x55df;

static void label(int x, int y, uint16_t color, int size, const char *s) {
    screen.setTextSize(size);
    screen.setTextColor(color);
    screen.setCursor(x, y);
    screen.print(s);
}

static void draw(int error, bool joining, bool secure, uint16_t address, unsigned polls,
                 unsigned confirmed, uint32_t contact, bool force = false) {
    uint32_t now = millis();
    if (!screen.getBuffer() || (!force && now - refreshed < 1000))
        return;
    refreshed = now;
    bool assigned = address < 0xfff8;
    bool stale = secure && (!contact || now - contact > 15000);
    uint16_t accent = secure && !stale ? mint : amber;
    const char *state = error                ? "RF ERROR"
                        : !radio::configured ? "SET PAN"
                        : stale              ? "STALE"
                        : secure             ? "SECURE"
                        : assigned           ? "KEY WAIT"
                        : joining            ? "JOINING"
                                             : "READY";
    screen.fillScreen(bg);
    screen.fillRect(0, 0, width, 26, band);
    for (int i = 0; i < 4; i++)
        screen.fillRect(9 + i * 5, 16 - i * 3, 3, 4 + i * 3, cyan);
    label(35, 6, white, 2, "ZIGBEE");
    int start = width - 10 - 6 * strlen(state);
    screen.fillCircle(start - 10, 12, 3, accent);
    label(start, 9, accent, 1, state);

    char text[32];
    label(10, 33, muted, 1, "CHANNEL");
    label(83, 33, muted, 1, "PAN ID");
    label(163, 33, muted, 1, "NODE");
    snprintf(text, sizeof(text), "%d", 11 + (radio::mhz - 2405) / 5);
    label(10, 45, white, 2, text);
    snprintf(text, sizeof(text), "%04X", radio::pan);
    label(83, 45, white, 2, text);
    if (assigned)
        snprintf(text, sizeof(text), "%04X", address);
    else
        strcpy(text, "----");
    label(163, 45, assigned ? cyan : muted, 2, text);
    screen.drawFastHLine(10, 65, 220, line);

    label(10, 73, muted, 1, "POLL ACK");
    if (polls)
        snprintf(text, sizeof(text), "%u%%", unsigned((100ULL * confirmed + polls / 2) / polls));
    else
        strcpy(text, "--");
    label(10, 86, white, 2, text);
    snprintf(text, sizeof(text), "%u / %u", confirmed, polls);
    label(230 - 6 * strlen(text), 73, white, 1, text);
    // Last 24 polls, newest at right. Amber means no matching ACK was decoded.
    for (unsigned k = 0; k < 24; k++) {
        bool known = k < polls, ack = history & (1u << k);
        int h = !known ? 3 : ack ? 13 : 6;
        screen.fillRect(225 - k * 6, 100 - h, 4, h, !known ? line : ack ? mint : amber);
    }
    screen.fillRect(0, 109, width, 26, band);
    if (!assigned) {
        label(10, 118, white, 1,
              !radio::configured ? "Set src/network.local.h and rebuild"
              : joining          ? "Waiting for coordinator"
                                 : "Open ZHA pairing + press D0");
    } else {
        if (contact)
            snprintf(text, sizeof(text), "LAST RX  %lus", (unsigned long)((now - contact) / 1000));
        else
            strcpy(text, "LAST RX  --");
        label(10, 118, stale ? amber : white, 1, text);
        snprintf(text, sizeof(text), "ZHA READS  %u", reads);
        label(230 - 6 * strlen(text), 118, cyan, 1, text);
    }
    display.drawRGBBitmap(0, 0, screen.getBuffer(), width, height);
    ++draws;
}
static lighting::State lights;
static void lightStatus() {
    auto rgb = lights.color();
    Serial.printf("backlight=%d led=%d level=%u xy=%u,%u rgb=%u,%u,%u\n", digitalRead(TFT_BACKLITE),
                  lights.led, lights.level, lights.x, lights.y, rgb.r, rgb.g, rgb.b);
}
static void applyLights() {
    digitalWrite(TFT_BACKLITE, lights.screen ? HIGH : LOW);
    auto rgb = lights.color();
    rgbLedWrite(PIN_NEOPIXEL, rgb.r, rgb.g, rgb.b);
    lightStatus();
}
static void init() {
    pinMode(0, INPUT_PULLUP);
    pinMode(TFT_BACKLITE, OUTPUT | INPUT);
    digitalWrite(TFT_BACKLITE, LOW);
    display.init(135, 240);
    display.setRotation(3);
    if (!screen.allocate()) {
        display.fillScreen(bg);
        display.setTextColor(amber);
        display.setCursor(10, 50);
        display.print("Framebuffer allocation failed");
    } else
        draw(0, false, false, 0xffff, 0, 0, 0, true);
    applyLights();
}
static bool joinPressed() {
    static bool held = false;
    bool low = digitalRead(0) == LOW;
    bool pressed = low && !held;
    held = low;
    return pressed;
}
static void dump() {
    if (!screen.getBuffer())
        return;
    Serial.printf("RGB565LE %d %d %u\n", width, height, draws);
    const uint8_t *data = (const uint8_t *)screen.getBuffer();
    for (size_t i = 0; i < width * height * 2;) {
        size_t written = Serial.write(data + i, min(size_t(512), width * height * 2 - i));
        if (!written)
            break;
        i += written;
    }
    Serial.println();
}
} // namespace panel
