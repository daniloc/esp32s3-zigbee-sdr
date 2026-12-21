#pragma once
#include <cmath>
#include <cstdint>

namespace lighting {
constexpr uint16_t onOff = 6, levelControl = 8, colorControl = 0x0300;
constexpr uint8_t backlight = 1, pixel = 2;
struct RGB {
    uint8_t r, g, b;
};

// State and wire values are independent of the board so we can test them on a host.
struct State {
    bool screen = true, led = false;
    uint8_t level = 48;
    uint16_t x = 20495, y = 21561; // D65 white, in Zigbee xy units

    RGB color() const {
        if (!led || !level || !y)
            return {0, 0, 0};
        // XYZ scaled by y, converted to linear sRGB and normalized to the selected peak.
        float X = x, Y = y, Z = 65536.f - X - Y;
        float r = 3.2406f * X - 1.5372f * Y - 0.4986f * Z;
        float g = -0.9689f * X + 1.8758f * Y + 0.0415f * Z;
        float b = 0.0557f * X - 0.2040f * Y + 1.0570f * Z;
        float peak = fmaxf(1, fmaxf(r, fmaxf(g, b)));
        auto channel = [&](float c) { return uint8_t(lroundf(fmaxf(0, c) * level / peak)); };
        return {channel(r), channel(g), channel(b)};
    }

    // Return ZCL status. Apply absolute targets immediately, including moves
    // that specify a transition time. Relative moves and scenes are unsupported.
    uint8_t command(uint8_t ep, uint16_t cluster, uint8_t id, const uint8_t *p, int n) {
        if (cluster == onOff && (ep == backlight || ep == pixel) && id <= 2) {
            bool &v = ep == backlight ? screen : led;
            v = id == 2 ? !v : id == 1;
            return 0;
        }
        if (ep != pixel)
            return 0x81;
        if (cluster == levelControl && (id == 0 || id == 4)) {
            if (n < 3)
                return 0x80;
            if (p[0] == 255)
                return 0x87;
            if (id == 4)
                led = p[0] != 0;
            if (p[0])
                level = p[0];
            else if (id == 0)
                level = 1;
            return 0;
        }
        if (cluster == colorControl && id == 7) {
            if (n < 6)
                return 0x80;
            unsigned xx = p[0] + 256u * p[1], yy = p[2] + 256u * p[3];
            if (!yy || xx + yy > 65536u || xx > 0xfeff || yy > 0xfeff)
                return 0x87;
            x = xx;
            y = yy;
            return 0;
        }
        return 0x81;
    }

    // Return ZCL type or zero for an unsupported attribute.
    uint8_t read(uint8_t ep, uint16_t cluster, uint16_t attr, uint16_t &v) const {
        if (cluster == onOff && attr == 0 && (ep == backlight || ep == pixel)) {
            v = ep == backlight ? screen : led;
            return 0x10;
        }
        if (ep != pixel)
            return 0;
        if (cluster == levelControl && attr == 0) {
            v = level;
            return 0x20;
        }
        if (cluster == colorControl) {
            if (attr == 3 || attr == 4) {
                v = attr == 3 ? x : y;
                return 0x21;
            }
            if (attr == 8 || attr == 0x4001) {
                v = 1;
                return 0x30;
            }
            if (attr == 0x400a) {
                v = 8;
                return 0x19;
            } // XY capability
            if (attr == 0x0f) {
                v = 0;
                return 0x18;
            }
        }
        return 0;
    }
};
} // namespace lighting
