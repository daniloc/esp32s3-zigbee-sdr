// Included inside namespace client. ZDO discovery and ZCL server requests.
static void interview(const uint8_t *a, int n) {
    if (n < 9 || (a[0] & 0xbf) != 0)
        return;
    uint16_t cluster = word(a + 2), profile = word(a + 4);
    uint8_t response[90] = {0, a[6], a[2], a[3], a[4], a[5], a[1], ++apsSeq};
    if (a[0] & 64) {
        response[0] = 2;
        response[7] = a[7];
        send(response, 8);
        response[0] = 0;
        response[7] = apsSeq;
    }
    uint8_t *p = response + 8;
    if (!profile && !a[1] && cluster == 0x21 && n >= 21 && !memcmp(a + 9, eui, 8)) {
        response[3] |= 128;
        *p++ = a[8];
        *p++ = 0x84; // Binding is unsupported.
    } else if (!profile && !a[1] && n >= 11 && word(a + 9) == shortAddress) {
        response[3] |= 128;
        *p++ = a[8];
        *p++ = 0;
        if (cluster == 1) {
            memcpy(p, eui, 8);
            p += 8;
        }
        memcpy(p, &shortAddress, 2);
        p += 2;
        switch (cluster) {
        case 1:
            break;
        case 2: {
            // End device, 2.4 GHz, allocate address, experimental manufacturer.
            const uint8_t node[] = {2, 0x40, 0x8c, 0xff, 0xff, 82, 82, 0, 0, 0, 82, 0, 0};
            memcpy(p, node, sizeof(node));
            p += sizeof(node);
            break;
        }
        case 3:
            *p++ = 0x11;
            *p++ = 0xc1;
            break;
        case 4: {
#ifdef TT_FEATHER_TFT
            if (n < 12 || (a[11] != 1 && a[11] != 2))
                return;
            // HA On/Off Light and Color Dimmable Light. All clusters are servers.
            const uint8_t backlight[] = {12, 1, 4, 1, 0, 1, 0, 2, 0, 0, 6, 0, 0};
            const uint8_t pixel[] = {16, 2, 4, 1, 2, 1, 0, 4, 0, 0, 6, 0, 8, 0, 0, 3, 0};
            auto simple = a[11] == 1 ? backlight : pixel;
            memcpy(p, simple, 1 + simple[0]);
            p += 1 + simple[0];
#else
            if (n < 12 || a[11] != 1)
                return;
            // HA profile, simple sensor, Basic server.
            const uint8_t simple[] = {10, 1, 4, 1, 12, 0, 0, 1, 0, 0, 0};
            memcpy(p, simple, sizeof(simple));
            p += sizeof(simple);
#endif
            break;
        }
        case 5:
#ifdef TT_FEATHER_TFT
            *p++ = 2;
            *p++ = 1;
            *p++ = 2;
#else
            *p++ = 1;
            *p++ = 1;
#endif
            break;
        default:
            return;
        }
    } else if (profile == 0x0104 && n >= 11 && !(a[8] & 0x0c)) {
        bool read = (a[8] & 3) == 0 && a[10] == 0 && n >= 13;
#ifdef TT_FEATHER_TFT
        if (a[1] != 1 && a[1] != 2)
            return;
        if (!read) {
            uint8_t status = 0x82; // Unsupported general command, e.g. Configure Reporting.
            if ((a[8] & 3) == 1) {
                // A repeated Toggle with a fresh NWK counter must not toggle twice.
                struct Recent {
                    uint32_t at;
                    uint8_t tsn, command, source;
                    bool valid;
                };
                static Recent recent[2][3] = {};
                auto &last = recent[a[1] - 1][cluster == 6 ? 0 : cluster == 8 ? 1 : 2];
                bool duplicate = last.valid && last.tsn == a[9] && last.command == a[10] &&
                                 last.source == a[6] && millis() - last.at < 5000;
                status =
                    duplicate ? 0 : panel::lights.command(a[1], cluster, a[10], a + 11, n - 11);
                if (!status && !duplicate) {
                    last = {millis(), a[9], a[10], a[6], true};
                    Serial.printf("ZCL ep=%u cluster=%04x cmd=%02x ", a[1], cluster, a[10]);
                    panel::applyLights();
                }
            } else if ((a[8] & 3) != 0 || a[10] == 0x0b)
                return;
            if (!status && (a[8] & 0x10))
                return;
            *p++ = 0x18;
            *p++ = a[9];
            *p++ = 0x0b;
            *p++ = a[10];
            *p++ = status;
            send(response, p - response);
            return;
        }
        ++panel::reads;
        constexpr const char *model = "Feather S3 SDR";
#else
        if (!read || a[1] != 1 || cluster != 0)
            return;
        constexpr const char *model = "ThermTerm S3 SDR";
#endif
        *p++ = 0x18;
        *p++ = a[9];
        *p++ = 1;
        for (int i = 11; i + 1 < n && p <= response + 65; i += 2) {
            uint16_t attr = word(a + i);
            *p++ = a[i];
            *p++ = a[i + 1];
#ifdef TT_FEATHER_TFT
            if (cluster != 0) {
                uint16_t v = 0;
                uint8_t type = panel::lights.read(a[1], cluster, attr, v);
                if (!type) {
                    *p++ = 0x86;
                    continue;
                }
                *p++ = 0;
                *p++ = type;
                *p++ = uint8_t(v);
                if (type == 0x21 || type == 0x19)
                    *p++ = v >> 8;
                continue;
            }
#endif
            if (attr == 4 || attr == 5 || attr == 0x4000) {
                const char *value = attr == 4 ? "ThermTerm" : attr == 5 ? model : "experimental";
                *p++ = 0;
                *p++ = 0x42;
                *p++ = strlen(value);
                memcpy(p, value, strlen(value));
                p += strlen(value);
            } else if (attr <= 3 || attr == 7) {
                *p++ = 0;
                *p++ = attr == 7 ? 0x30 : 0x20;
                *p++ = attr == 0 ? 3 : attr == 7 ? 4 : 1;
            } else
                *p++ = 0x86;
        }
    } else
        return;
    bool ack = send(response, p - response);
    Serial.printf("response profile=%04x cluster=%04x ack=%u refill=%lu\n", profile, cluster, ack,
                  uplink::worst);
}
