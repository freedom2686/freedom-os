/* RSA PKCS#1 v1.5: ключ і підпис згенеровано PyCryptodome (перевірено нею ж) - make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../rsa.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static void hex(const char *s, uint8_t *o, uint32_t n) { unsigned v; for (uint32_t i = 0; i < n; i++) { sscanf(s + i * 2, "%2x", &v); o[i] = (uint8_t)v; } }

static const char *N =
    "bed9e9a3ae6a540338ed287c1b1ce19c8a87961090bb4cab777c4ad72b81b10325ac22f9302b564fe4bf6a2eb257aacbe7b7490ed18223fd4b4ddecaf738d2e"
    "f152c87587ee6691984bffb8355ce97929eaf7f5000048f1f69de3f09a6c7d626827157ec5296b1ad6c077cd58a6d541ddadf6da8875f2c4383a81907960711"
    "a28947436e94f7443bfbc07a0866dd3abeb5c86bcdefbc41446ba58de0bc7de27c9ca3723b1eec91630817ddd0f3b118fa4c56472ebf69d20a78e243e82399b"
    "4593fac7bef0fc2e22fdcc55337603eee1a58f4d15476f18a6e245818d04309088df2866aaef15de3c9b5a73ed1996a477a6133336e2e7733baff4c35539dcf"
    "c44b";
static const char *SIG =
    "6d301bd0ae245f4a1d3ce9f68e1b7fbd174e5b3663a6eb652029de4be095e87b94d5df55bfc58d205cf837e7acbc50132f919e1d250db8c90102c3d406e6a3b"
    "7857debe041999bddd0fcd9894a8f877d37f10752bfcc94274a6ebea232e8ca02da94964ca21f973e19ee831a0861c9efd0485956f7832726e8dbfcca56c87a"
    "10d4f3dc9e30e398c105082e87b143d8cf1ed7700ae9ff857288731b05c959eac05142771e7e795501b481f04dd831731da0774e17d01a16d5f7242aad6bd57"
    "8a83ed70e53d5ef41a31a5ee7b11ea32805d57a2c99e555f9778082c0020116c4d8460eb48991cafa69dc1a417a507b280c259f7edaeda309b02550bb3557625"
    "e8a";
static const char *HASH = "4d480d275006d814d33b700f42e9dc1944b01ea81f557712dc8979a05e91443b";

int main(void) {
    uint8_t n[256], sig[256], h[32], t[256];
    hex(N, n, 256); hex(SIG, sig, 256); hex(HASH, h, 32);

    CHECK(rsa_pkcs1_verify_sha256(n, 256, 65537, sig, 256, h) == 1);
    memcpy(t, h, 32); t[0] ^= 1; CHECK(rsa_pkcs1_verify_sha256(n, 256, 65537, sig, 256, t) == 0);     /* підмінений хеш */
    memcpy(t, sig, 256); t[0] ^= 1; CHECK(rsa_pkcs1_verify_sha256(n, 256, 65537, t, 256, h) == 0);    /* підмінений підпис */
    CHECK(rsa_pkcs1_verify_sha256(n, 256, 3, sig, 256, h) == 0);                                      /* інший показник */
    memcpy(t, n, 256); t[200] ^= 1; CHECK(rsa_pkcs1_verify_sha256(t, 256, 65537, sig, 256, h) == 0);  /* інший модуль */
    CHECK(rsa_pkcs1_verify_sha256(n, 255, 65537, sig, 255, h) == 0);                                  /* невірна довжина */
    CHECK(rsa_pkcs1_verify_sha256(n, 256, 65537, sig, 255, h) == 0);                                  /* sig != n за розміром */
    CHECK(rsa_pkcs1_verify_sha256(n, 256, 0, sig, 256, h) == 0);                                      /* e=0 */

    static const char *N384 =
        "b6f245e642b3c8af1ddede6d2a993f06af951771baf00c3d212d377bc5520ff47b423b055fe46e10be34e8a529389da"
        "64af87c81ad21223ef3477633e3ec3bcbb7f3ba42c7b84fa46d4d4228685c950ebd45274dd3d4f951a58c9803bbbdb5b"
        "d6f0aa1957fd407b598d339d2f9689aaaca9a02e2d3b6931050b7e5eb198bff12552b830b5ebfac908b1f4ad832ca2e25"
        "099f434b06de32606c02819ab8aa3d6d1bb5cfad96684b64568d86382d7edd283370a9e71102d1bb7f252f52906e3091"
        "57732869d6efeaf13454a3909e5012e97217724565bc8b3d840e4797df1e106127e77c7faf60d4b310076bc431ee887d"
        "20b10e21b418810b03b443a409c8ab4f";
    static const char *SIG384 =
        "641df0b93786a05a454f06d77ab32d48cba60633de8a2be1f9e62c1b51c6fd7eab325a351c6653493551158bd1117423"
        "cd35622f84af948ccbe254a8bb0e46cbcde4d5042393e300fb813f5e1498f62f0b29650fecddeb4170555109df6e90cb"
        "6f46045df55641223d21bc6fe22bdd0f9f29c41a8000ec55cd340341fa725afd3ff30e9934f242af3f26151c44f9971d"
        "e2fffa05f0a9dc1fdab8de7bc8bfe3f2e9abba80ca055c35cc6ff073570b2af492cd2ee0246d2b54ddbaf1723703ce836"
        "31165f64f10d0b17a7eb6609ad84220a28d2eb3e1f7565557bfd64c2fa44a318a35069e7cd53676b6f163cd2ecbfc65ad"
        "ff9a2ef0eea7266c92b4410a861503";
    static const char *HASH384 = "9efc10fb2585325b5d0e2cbedd6a12c78a92b1b64c0fd51b00fb4bbee901d1df5b74659404aa44cb1c8a15bc92c8cab6";
    uint8_t n384[256], sig384[256], h384[48];
    hex(N384, n384, 256); hex(SIG384, sig384, 256); hex(HASH384, h384, 48);
    CHECK(rsa_pkcs1_verify_sha384(n384, 256, 65537, sig384, 256, h384) == 1);
    memcpy(t, h384, 48); t[0] ^= 1; CHECK(rsa_pkcs1_verify_sha384(n384, 256, 65537, sig384, 256, t) == 0);
    CHECK(rsa_pkcs1_verify_sha256(n384, 256, 65537, sig384, 256, h384) == 0);   /* SHA-384 підпис не проходить як SHA-256 */

    printf("rsa ok\n");
    return 0;
}
