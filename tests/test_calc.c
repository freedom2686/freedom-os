/* Калькулятор: послідовності клавіш і те, що має бути на екрані. make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../calc.h"

static void t(const char *keys, const char *want) {
    struct calc c; char o[64];
    calc_reset(&c);
    for (; *keys; keys++) calc_key(&c, *keys);
    calc_show(&c, o, sizeof o);
    if (strcmp(o, want)) { printf("FAIL: got '%s' instead of '%s' (%s)\n", o, want, c.line); exit(1); }
}
int main(void) {
    t("", "0"); t("007", "7"); t("1234567,80", "1 234 567,80"); t(",5", "0,5"); t("12b", "1"); t("5n", "-5"); t("5nb", "0"); t("1,,2", "1,2");
    t("2+3=", "5"); t("2+3*4=", "14"); t("2*3+4=", "10"); t("10-4-3=", "3"); t("8/4/2=", "1"); t("2+3*4-6/2=", "11"); t("2+3*", "3"); t("2+3+", "5");
    t(".1+.2=", "0,3"); t("1/3=", "0,3333333333333"); t("1/3*3=", "1"); t("2/3=", "0,6666666666667"); t("1-,9=", "0,1"); t("99999999999999*99999999999999=", "9,9999999999998e+27");
    t("1000000*1000000=", "1 000 000 000 000"); t("1/0=", "Помилка"); t("1/0=5", "5"); t("0/5=", "0"); t("5=", "5"); t("5+=", "10"); t("5+-3=", "2"); t("5*+3=", "8"); t("2+3=*4=", "20"); t("2+3=7", "7");
    t("200+10%=", "220"); t("50%", "0,5"); t("200*10%=", "20"); t("5n+3=", "-2"); t("5-8=n", "3"); t("1/3000000=", "3,333333333333e-7"); t("0,00001*1=", "0,00001"); t("c", "0"); t("9c1", "1");
    struct calc c; char o[64];
    calc_reset(&c); calc_paste(&c, " -1 234.5 грн"); calc_show(&c, o, sizeof o); if (strcmp(o, "-1 234,5")) { printf("FAIL paste %s\n", o); return 1; }
    calc_reset(&c); for (const char *k = "12*3-4"; *k; k++) calc_key(&c, *k); if (strcmp(c.line, "12 \xC3\x97 3 \xE2\x88\x92")) { printf("FAIL line '%s'\n", c.line); return 1; }
    srand(3);
    for (int i = 0; i < 20000; i++) {                        /* цілі: порівняти зі звичайною арифметикою */
        long a = rand() % 100000, b = rand() % 100000, d = rand() % 1000; char k[80], w[40]; snprintf(k, sizeof k, "%ld*%ld-%ld=", a, b, d);
        long r = a * b - d; snprintf(w, sizeof w, "%ld", r); calc_reset(&c); for (char *q = k; *q; q++) calc_key(&c, *q); calc_plain(&c, o, sizeof o); if (strcmp(o, w)) { printf("FAIL %s got %s want %s\n", k, o, w); return 1; }
    }
    calc_reset(&c);
    for (int i = 0; i < 2000000; i++) { calc_key(&c, "0123456789,.+-*/=%nbc"[rand() % (i % 1000 ? 20 : 21)]); if (i % 64 == 0) calc_show(&c, o, sizeof o); }
    printf("calc ok\n");
    return 0;
}
