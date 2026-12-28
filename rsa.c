/* PKCS#1 v1.5 (RFC 8017 §9.2): m = s^e mod n має бути 00 01 FF..FF 00 || DigestInfo(hash) || hash. */
#include "rsa.h"
#include "bignum.h"
#include "klib.h"

static const uint8_t sha256_prefix[19] = {
    0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20
};
static const uint8_t sha384_prefix[19] = {
    0x30, 0x41, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x02, 0x05, 0x00, 0x04, 0x30
};

static int verify(const uint8_t *n, uint32_t nlen, uint32_t e, const uint8_t *sig, uint32_t siglen,
                   const uint8_t *hash, uint32_t hlen, const uint8_t *prefix) {
    if (!nlen || nlen > RSA_MAX_BYTES || siglen != nlen || !e) return 0;
    int nw = (int)((nlen + 3) / 4);
    uint32_t N[BN_MAX_WORDS], S[BN_MAX_WORDS], M[BN_MAX_WORDS], E[1];
    E[0] = e;
    bn_from_be(N, n, nlen, nw);
    bn_from_be(S, sig, siglen, nw);
    if (bn_cmp(S, N, nw) >= 0) return 0;                /* підпис має бути < модуля */
    bn_modexp(M, S, E, 1, N, nw);
    uint8_t m[RSA_MAX_BYTES];
    bn_to_be(m, nlen, M, nw);

    if (nlen < 11 + 19 + hlen || m[0] != 0x00 || m[1] != 0x01) return 0;
    uint32_t i = 2;
    while (i < nlen && m[i] == 0xFF) i++;
    if (i - 2 < 8 || i >= nlen || m[i] != 0x00) return 0;
    i++;
    if (nlen - i != 19 + hlen || memcmp(m + i, prefix, 19)) return 0;
    return !memcmp(m + i + 19, hash, hlen);
}

int rsa_pkcs1_verify_sha256(const uint8_t *n, uint32_t nlen, uint32_t e, const uint8_t *sig, uint32_t siglen, const uint8_t hash[32]) {
    return verify(n, nlen, e, sig, siglen, hash, 32, sha256_prefix);
}
int rsa_pkcs1_verify_sha384(const uint8_t *n, uint32_t nlen, uint32_t e, const uint8_t *sig, uint32_t siglen, const uint8_t hash[48]) {
    return verify(n, nlen, e, sig, siglen, hash, 48, sha384_prefix);
}
