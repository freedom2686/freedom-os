#ifndef CALC_H
#define CALC_H
/* Калькулятор: числа десяткові (15 цифр), тож 0,1 + 0,2 = 0,3. Множення й ділення - раніше за додавання. */
#include <stdint.h>
struct dec { uint64_t m; int e, neg; };                   /* (-1)^neg * m * 10^e; m = 0 або рівно 15 цифр */
struct calc {
    struct dec sum, prod;                                 /* sum op1 prod op2 (число, яке вводять) */
    char op1, op2;                                        /* '+' '-' / '*' '/' або 0 */
    char in[24]; int n;                                   /* введене число; порожнє - ще не почали */
    struct dec val;                                       /* що на екрані */
    int typed, err, done;                                 /* typed: введено чи вже обчислено значення для поточної операції */
    char line[96];                                        /* вираз над числом */
};
void calc_reset(struct calc *c);
void calc_key(struct calc *c, char k);                    /* 0-9 , . + - * / = % n (знак) b (стерти) c (скинути) */
void calc_show(const struct calc *c, char *o, uint32_t max);      /* число для екрана: "1 234,5" */
void calc_plain(const struct calc *c, char *o, uint32_t max);     /* те саме без пробілів - для копіювання */
void calc_paste(struct calc *c, const char *s);
#endif
