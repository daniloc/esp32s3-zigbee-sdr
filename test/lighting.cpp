#include "../src/lighting.h"
#include <cassert>
#include <cstdio>
using namespace lighting;
int main() {
    State s;
    assert(s.screen && !s.led);
    assert(s.command(1, onOff, 2, nullptr, 0) == 0 && !s.screen);
    assert(s.command(2, onOff, 1, nullptr, 0) == 0 && s.led && !s.screen);
    uint8_t level[] = {127, 0, 0};
    assert(!s.command(2, levelControl, 4, level, 3));
    auto white = s.color();
    assert(white.r == 127 && white.g == 127 && white.b == 127);
    uint8_t red[] = {0xd7, 0xa3, 0x7b, 0x54, 0, 0};
    assert(!s.command(2, colorControl, 7, red, 6));
    auto rgb = s.color();
    assert(rgb.r == 127 && !rgb.g && !rgb.b);
    uint16_t value;
    assert(s.read(2, colorControl, 3, value) == 0x21 && value == 0xa3d7);
    assert(s.read(2, colorControl, 0x400a, value) == 0x19 && value == 8);
    assert(!s.read(1, colorControl, 3, value));
    assert(s.command(1, colorControl, 7, red, 6) == 0x81);
    assert(s.command(2, colorControl, 7, red, 5) == 0x80);
    uint8_t invalid[] = {0xff, 0xff, 0xff, 0xff, 0, 0};
    assert(s.command(2, colorControl, 7, invalid, 6) == 0x87 && s.x == 0xa3d7);
    level[0] = 0;
    assert(!s.command(2, levelControl, 4, level, 3) && !s.led && !s.color().r);
    assert(!s.command(2, onOff, 1, nullptr, 0) && s.color().r == 127);
    assert(!s.command(1, onOff, 1, nullptr, 0) && s.screen && s.led);
    puts("Lighting tests passed");
}
