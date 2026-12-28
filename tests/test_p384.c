/* ECDSA P-384: підпис обчислено Python ecdsa (перевірено нею ж) - make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../p256.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static void hex(const char *s, uint8_t *o, int n) { unsigned v; for (int i = 0; i < n; i++) { sscanf(s + i * 2, "%2x", &v); o[i] = (uint8_t)v; } }

int main(void) {
    uint8_t qx[48], qy[48], h[48], r[48], s[48], t[48];
    hex("87bc868db777d31a75877ee936f854ce61b7b820acb1e7a0ff718b16d4d0d6f6095112b859fafadec50e911742bae58d", qx, 48);
    hex("a39c14563e5cd36860517543532d1f6fecb29d7077602711e5e4bedfbe49418174df2e9a9350d32250aaec73673373c8", qy, 48);
    hex("1e07421357170b002fbd27b33fee88401254bfcce06878ff7cc14a65de3dd69db573acf10b7bcc0da71bc42f71e216c6", h, 48);
    hex("65bccb09230bea05e5e3d2c506c0c604e56f3566a3dab97e2869961500999436ac8adc78366064d1482621f8baa93195", r, 48);
    hex("f749f7fcf529c9f29a2e4edc33dc06eb07e4fbfffa872c3f25e1334b004066ef59654dcebf868b2b1721db36d667c320", s, 48);

    CHECK(p384_verify(qx, qy, h, r, s) == 1);
    memcpy(t, h, 48); t[0] ^= 1; CHECK(p384_verify(qx, qy, t, r, s) == 0);         /* підмінений хеш */
    memcpy(t, r, 48); t[0] ^= 1; CHECK(p384_verify(qx, qy, h, t, s) == 0);         /* підмінений r */
    memcpy(t, s, 48); t[0] ^= 1; CHECK(p384_verify(qx, qy, h, r, t) == 0);         /* підмінений s */
    memcpy(t, qx, 48); t[0] ^= 1; CHECK(p384_verify(t, qy, h, r, s) == 0);         /* чужий ключ */
    memset(t, 0, 48); CHECK(p384_verify(qx, qy, h, t, s) == 0);                    /* r=0 */
    CHECK(p384_verify(qx, qy, h, r, t) == 0);                                      /* s=0 */
    memset(t, 0xFF, 48); CHECK(p384_verify(qx, qy, h, t, s) == 0);                 /* r >= n */

    uint8_t bx[48], by[48];                                                       /* точка не на кривій */
    memset(bx, 0, 48); bx[47] = 1; memset(by, 0, 48); by[47] = 2;
    CHECK(p384_verify(bx, by, h, r, s) == 0);

    printf("p384 ok\n");
    return 0;
}
