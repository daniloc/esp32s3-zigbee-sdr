#pragma once
// Standard Zigbee HA trust-center commissioning for this end device only.
// Keys and commissioning frames stay on the MCU. All CCM operations use mbedTLS.
#include <mbedtls/aes.h>
#include <mbedtls/ccm.h>
#include <mbedtls/platform_util.h>
#include <Preferences.h>

namespace client {
static uint8_t key[16], keyId;
static bool joined = false;
static uint32_t counter, limit, incoming;
static bool reserve() {
    Preferences p;
    if (!p.begin("tt-zha", false))
        return false;
    uint32_t first = p.getUInt("next", 1);
    if (!first || first > 0xfffeffff)
        return false;
    if (p.putUInt("next", first + 65536) != 4)
        return false;
    counter = first;
    limit = first + 65536;
    return true;
}
// Zigbee AES-MMO for the fixed 17-byte inputs in KeyedHash (transport).
static bool hash17(uint8_t out[16], const uint8_t *input) {
    uint8_t blocks[32] = {};
    memcpy(blocks, input, 17);
    blocks[17] = 0x80;
    blocks[31] = 136;
    memset(out, 0, 16);
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    int rc = 0;
    for (int k = 0; k < 32; k += 16) {
        rc = mbedtls_aes_setkey_enc(&aes, out, 128);
        if (!rc)
            rc = mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, blocks + k, out);
        if (rc)
            break;
        for (int i = 0; i < 16; i++)
            out[i] ^= blocks[k + i];
    }
    mbedtls_aes_free(&aes);
    return !rc;
}
static bool transport(uint8_t out[16]) {
    // Public, standardized HA commissioning link key.
    const char *ha = "ZigBeeAlliance09";
    uint8_t inner[17] = {}, outer[32], mid[16];
    for (int k = 0; k < 16; k++) {
        inner[k] = ha[k] ^ 0x36;
        outer[k] = ha[k] ^ 0x5c;
    }
    if (!hash17(mid, inner))
        return false;
    // The outer message is 32 bytes, with a third padding block.
    memcpy(outer + 16, mid, 16);
    uint8_t pad[16] = {0x80};
    pad[14] = 1;
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    memset(out, 0, 16);
    int rc = 0;
    for (int k = 0; k < 3; k++) {
        uint8_t *b = k == 2 ? pad : outer + k * 16;
        rc = mbedtls_aes_setkey_enc(&aes, out, 128);
        if (!rc)
            rc = mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, b, out);
        if (rc)
            break;
        for (int i = 0; i < 16; i++)
            out[i] ^= b[i];
    }
    mbedtls_aes_free(&aes);
    return !rc;
}
// Zigbee writes the implicit security level as zero on air.
static bool protect(bool tx, const uint8_t *secret, uint8_t *header, int aux, int aad, int n,
                    uint8_t *plain) {
    if (n <= 0 || aad < aux + 13 || aad + n + 4 > 127)
        return false;
    uint8_t nonce[13];
    uint8_t sc = header[aux];
    header[aux] = sc | 5;
    memcpy(nonce, header + aux + 5, 8);
    memcpy(nonce + 8, header + aux + 1, 4);
    nonce[12] = header[aux];
    mbedtls_ccm_context ctx;
    mbedtls_ccm_init(&ctx);
    int rc = mbedtls_ccm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, secret, 128);
    uint8_t *wire = header + aad;
    if (!rc && tx)
        rc = mbedtls_ccm_encrypt_and_tag(&ctx, n, nonce, 13, header, aad, plain, wire, wire + n, 4);
    if (!rc && !tx)
        rc = mbedtls_ccm_auth_decrypt(&ctx, n, nonce, 13, header, aad, wire, plain, wire + n, 4);
    mbedtls_ccm_free(&ctx);
    header[aux] = sc;
    return rc == 0;
}
static bool accept(uint8_t *aps, int n, const uint8_t *self, const uint8_t *trust) {
    if (joined || n != 54 || (aps[0] & 0x3f) != 0x21 || (aps[2] & 0xf8) != 0x30 ||
        memcmp(aps + 7, trust, 8))
        return false;
    uint8_t tk[16], cmd[35] = {};
    bool ok = transport(tk) && protect(false, tk, aps, 2, 15, 35, cmd) && cmd[0] == 5 &&
              cmd[1] == 1 && !memcmp(cmd + 19, self, 8) && !memcmp(cmd + 27, trust, 8);
    if (ok && reserve()) {
        memcpy(key, cmd + 2, 16);
        keyId = cmd[18];
        joined = true;
    }
    mbedtls_platform_zeroize(cmd, sizeof(cmd));
    mbedtls_platform_zeroize(tk, sizeof(tk));
    return joined;
}
static int open(uint8_t *nwk, int n, const uint8_t *trust, uint8_t *plain) {
    if (!joined || n <= 26 || nwk[1] != 2 || nwk[8] != 0x28 || nwk[21] != keyId ||
        memcmp(nwk + 13, trust, 8))
        return 0;
    uint32_t c;
    memcpy(&c, nwk + 9, 4);
    if (c <= incoming || !protect(false, key, nwk, 8, 22, n - 26, plain))
        return 0;
    incoming = c;
    return n - 26;
}
} // namespace client
