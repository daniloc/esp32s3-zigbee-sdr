// Exercise the server at the authenticated APS boundary, without radio hardware.
#include "../src/lighting.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
using Bytes = std::vector<uint8_t>;
static std::vector<Bytes> packets;
static uint16_t word(const uint8_t *p) { return p[0] + 256 * p[1]; }
static uint32_t now;
static uint32_t millis() { return now; }
static uint8_t eui[8] = {}, apsSeq;
static uint16_t shortAddress = 0x1234;
static bool send(const uint8_t *data, int n) {
    assert(n >= 8 && n <= 90);
    packets.emplace_back(data, data + n);
    return true;
}
struct Console {
    void printf(const char *, ...) {}
} Serial;
namespace uplink {
static unsigned long worst;
}
namespace panel {
static lighting::State lights;
static int reads, writes;
static void applyLights() { ++writes; }
} // namespace panel
#define TT_FEATHER_TFT
#include "../src/interview.h"

static Bytes ask(Bytes frame) {
    packets.clear();
    interview(frame.data(), frame.size());
    if (packets.empty())
        return {};
    return {packets.back().begin() + 8, packets.back().end()};
}
int main() {
    assert(ask({0, 0, 5, 0, 0, 0, 0, 7, 42, 0x34, 0x12}) == Bytes({42, 0, 0x34, 0x12, 2, 1, 2}));
    for (int ep = 1; ep <= 2; ep++) {
        auto desc = ask({0, 0, 4, 0, 0, 0, 0, 7, 42, 0x34, 0x12, uint8_t(ep)});
        assert(desc.size() == 5u + desc[4] && desc[5] == ep);
        assert(word(&desc[6]) == 0x0104 && word(&desc[8]) == (ep == 1 ? 0x0100 : 0x0102));
        assert(desc[11] == (ep == 1 ? 2 : 4) && desc.back() == 0);
        assert(word(&desc[12]) == 0 && word(&desc[14]) == 6);
        if (ep == 2)
            assert(word(&desc[16]) == 8 && word(&desc[18]) == 0x0300);
    }
    Bytes toggle = {0x40, 1, 6, 0, 4, 1, 1, 7, 1, 22, 2};
    assert(ask(toggle) == Bytes({0x18, 22, 11, 2, 0}));
    assert(packets.size() == 2 && packets[0] == Bytes({2, 1, 6, 0, 4, 1, 1, 7}));
    assert(!panel::lights.screen && panel::writes == 1);
    toggle[7]++;
    ask(toggle);
    assert(!panel::lights.screen && panel::writes == 1);
    now += 6000;
    ask(toggle);
    assert(panel::lights.screen && panel::writes == 2);
    assert(ask({0, 2, 8, 0, 4, 1, 1, 8, 0x11, 23, 4, 80, 0, 0}).empty());
    assert(panel::lights.led && panel::lights.level == 80 && panel::writes == 3);
    assert(ask({0, 2, 8, 0, 4, 1, 1, 8, 0, 24, 0, 0, 0}) ==
           Bytes({0x18, 24, 1, 0, 0, 0, 0x20, 80}));
    assert(ask({0, 2, 0, 3, 4, 1, 1, 9, 1, 25, 7, 0x53, 0x23, 0x0a, 0x17, 0, 0}) ==
           Bytes({0x18, 25, 11, 7, 0}));
    assert(ask({0, 2, 0, 3, 4, 1, 1, 10, 0, 26, 0, 3, 0, 4, 0, 10, 64, 255, 0}) ==
           Bytes({0x18, 26,   1,    3,  0,  0, 0x21, 0x53, 0x23, 4,   0, 0,
                  0x21, 0x0a, 0x17, 10, 64, 0, 0x19, 8,    0,    255, 0, 0x86}));
    assert(ask({0, 2, 0, 3, 4, 1, 1, 11, 1, 27, 7, 1}).back() == 0x80);
    assert(ask({0, 1, 8, 0, 4, 1, 1, 12, 1, 28, 4, 50, 0, 0}).back() == 0x81);
    assert(ask({0, 3, 6, 0, 4, 1, 1, 13, 1, 29, 0}).empty());
    assert(ask({0, 1, 6, 0, 4, 1, 1, 14, 9, 30, 0}).empty());
    for (size_t i = 0; i < toggle.size(); i++)
        ask(Bytes(toggle.begin(), toggle.begin() + i));
    assert(panel::writes == 4 && panel::reads == 2);
    puts("Discovery, APS ACK, ZCL commands, duplicate suppression and readback passed.");
}
