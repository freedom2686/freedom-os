#ifndef JSINT_H
#define JSINT_H
/* Внутрішні структури рушія JavaScript */
#include "js.h"
#include "klib.h"
#include "mem.h"

/* ================= значення ================= */
enum { V_UNDEF, V_NULL, V_BOOL, V_NUM, V_STR, V_SYM, V_OBJ, V_HOLE, V_TDZ };      /* HOLE - пропуск у масиві, TDZ - let до ініціалізації */
typedef struct { uint64_t t; union { double n; uint64_t u; struct jstr *s; struct jobj *o; } v; } jv;

enum { K_FREE, K_STR, K_OBJ, K_ENV };
struct gch { uint8_t kind, mark, cls, fl; uint32_t size; };

/* Рядок UTF-8. Конкатенація будує "мотузку" (s = 0, частини у u.r), яку розплутуємо, коли потрібні байти */
struct jstr {
    struct gch g;
    uint32_t len, chars, hash;                            /* chars - довжина в символах (для JavaScript) */
    uint8_t interned, pinned;
    char *s;
    union { char in[24]; struct { struct jstr *a, *b; } r; } u;
    struct jstr *hnext;
};

enum { P_ENUM = 1, P_WRITE = 2, P_CONF = 4, P_ACC = 8, P_ALL = 7 };
struct prop { struct jstr *k; jv v; uint8_t fl; };        /* P_ACC: v - масив [get, set] */

enum { C_OBJ, C_ARR, C_FUNC, C_NATIVE, C_BOUND, C_ERROR, C_REGEX, C_MAP, C_BOX, C_NODE, C_GEN, C_PROXY };
enum { O_NOEXT = 1, O_FROZEN = 2, O_SET = 4, O_CTOR = 8, O_DERIVED = 16 };
struct jobj;
typedef jv (*jnative)(struct js *j, jv self, int argc, jv *argv, int magic);
struct ment { jv k, v; uint32_t next; };                  /* Map/Set: записи в порядку вставляння; k = HOLE - видалено */
struct coro;
struct jobj {
    struct gch g;                                         /* g.cls - клас, g.fl - O_* */
    struct jobj *proto;
    struct prop *p; uint32_t np, cp;
    uint16_t *idx; uint32_t nidx;                         /* хеш-індекс властивостей (коли їх більше за 8) */
    union {
        struct { jv *v; uint32_t n, cap; } a;
        struct { struct fn *fn; struct env *env; jv self; struct jobj *home; } f;
        struct { jnative fn; int magic; } n;
        struct { jv fn, self; struct jobj *args; } b;     /* bind; у Proxy fn - ціль, self - обробник (не об'єкт - відкликано) */
        struct { struct ment *e; uint32_t n, cap, live; uint32_t *h; uint32_t nh; } m;
        struct { struct rx *rx; struct jstr *src, *flags; } r;
        jv box;                                           /* обгорнутий примітив */
        struct node *node;
        struct coro *co;
    } u;
};
struct env { struct gch g; struct env *up; struct scope *sc; jv v[]; };

/* ================= дерево ================= */
/* func: 1 - функція, 2 - верхній рівень, 3 - with (єдиний слот тримає об'єкт) */
struct scope { struct jstr **names; uint8_t *kind; uint32_t n, cap; int captured, func; struct scope *up; struct an *fdecl, **ftail; struct fn *fn; };
enum { D_VAR, D_LET, D_CONST, D_PARAM, D_FUNC };
struct fn {
    struct jstr *name;
    struct an *params, *body;
    struct scope *sc, *self;                              /* self - окрема область для імені функції-виразу */
    int nparams, simple, arrow, async, gen, uses_args, method, ctor, derived, expr;
    int args_slot;
    uint32_t src, end; const char *text, *file;
    struct an *fields;                                    /* поля класу - у конструктора */
};
struct an {                                               /* вузол дерева */
    uint8_t op, fl, res; uint8_t paren; uint16_t hops, slot; uint32_t line;
    struct an *a, *b, *c, *next;
    union { double num; struct jstr *str; struct fn *fn; struct scope *sc; struct an *d; } u;
};
enum {
    E_NUM = 1, E_STR, E_TMPL, E_TAGGED, E_IDENT, E_THIS, E_SUPER, E_NULL, E_TRUE, E_FALSE, E_REGEX, E_ARRAY, E_OBJECT, E_PROP, E_FUNC, E_CLASS,
    E_UN, E_INC, E_BIN, E_AND, E_OR, E_NULLISH, E_COND, E_ASSIGN, E_SEQ, E_CALL, E_NEW, E_DOT, E_INDEX, E_CHAIN, E_YIELD, E_AWAIT, E_SPREAD, E_HOLE, E_NEWT,
    S_EXPR, S_VAR, S_RETURN, S_IF, S_FOR, S_FORIN, S_FOROF, S_WHILE, S_DO, S_BREAK, S_CONT, S_THROW, S_TRY, S_SWITCH, S_CASE, S_BLOCK, S_LABEL, S_EMPTY, S_CLASS, S_WITH
};
enum { PR_INIT, PR_GET, PR_SET, PR_SPREAD, PR_METHOD, PR_STATIC = 16, PR_COMP = 32, PR_FIELD = 64 };      /* an.fl у E_PROP */
/* лексеми: односимвольні - своїм кодом, решта - нижче */
enum { TK_EOF = 256, TK_NUM, TK_STR, TK_TMPL, TK_IDENT, TK_REGEX, TK_PRIV,
    TK_EQ, TK_NE, TK_SEQ, TK_SNE, TK_LE, TK_GE, TK_AND, TK_OR, TK_NULLISH, TK_INC, TK_DEC, TK_SHL, TK_SHR, TK_USHR, TK_POW, TK_ARROW, TK_DOTS, TK_OPT,
    TK_ASSIGN_OP };                                       /* складене присвоєння: операція - у tokop */

/* ================= рушій ================= */
struct gblk { struct gblk *next; uint32_t csz, n; struct pool *pool; };
#define GC_CLASSES 17                                     /* по 32 байти, до 512; клас 0 - великі об'єкти поодинці */
#define GC_BLOCK   32768u
struct frame { jv self; struct jobj *fn, *newt; struct env *env; int argc; jv *argv; struct frame *up; uint32_t line; };      /* up, line - для стека викликів у помилках */
/* state: 0 не починав, 1 спить, 2 виконується, 3 завершено, 4 згортається; back - стек того, хто розбудив; up - якщо це теж coro */
struct coro { struct coro *next, *up; uint8_t *stack; void *sp, *back; struct jobj *obj; struct frame fr; struct jobj *args; jv in, out; int mode, state; };
struct js {
    struct pool pool;                                     /* дерева, буфери рядків, таблиці властивостей */
    trap_t trap; int dead;
    struct doc *d; struct js_host h;
    /* купа зі збирачем сміття */
    struct gblk *blk[GC_CLASSES]; void *fl[GC_CLASSES];
    size_t live, next_gc, nobj;
    struct jstr **tab; uint32_t ntab, ctab;               /* інтерновані рядки */
    uintptr_t stack_hi, stack_lim; struct coro *co, *coros;
    int ncoro, gc_off;
    /* виконання */
    jv exc, ret; int thrown, fatal; struct jstr *label; int fuel; uint32_t deadline;
    uint32_t line; const char *name; struct frame *fr;
    struct jobj *global, *ob_p, *fn_p, *arr_p, *str_p, *num_p, *bool_p, *sym_p, *err_p, *rx_p, *map_p, *set_p, *gen_p, *iter_p, *node_p, *priv;
    struct jobj *errs[6];                                 /* прототипи Error, TypeError, ... */
    struct jstr *k_length, *k_proto, *k_ctor, *k_iter, *k_next, *k_done, *k_value, *k_name, *k_message, *k_get, *k_set, *k_index, *k_toString, *k_valueOf, *k_return, *k_raw, *k_stack, *k_lastIndex, *k_empty, *k_toJSON, *k_arguments, *k_anon, *k_throw, *k_input, *k_groups, *k_toprim, *k_hasinst;
    struct jstr *ch[128];                                 /* односимвольні рядки ASCII */
    char tmp[512]; uint32_t seed;
    struct jobj *np[4];                                   /* прототипи обгорток: елемент, текст, документ, фрагмент */
    struct selc *sels[64];                                /* кеш розібраних селекторів */
};
enum { ERR_ERROR, ERR_TYPE, ERR_RANGE, ERR_SYNTAX, ERR_REF, ERR_URI };

/* ---- значення ---- */
#define UNDEF ((jv){ V_UNDEF, { .u = 0 } })
#define JNULL ((jv){ V_NULL, { .u = 0 } })
static inline jv jbool(int b) { return (jv){ V_BOOL, { .u = b != 0 } }; }
static inline jv jnum(double n) { return (jv){ V_NUM, { .n = n } }; }
static inline jv jstrv(struct jstr *s) { return (jv){ V_STR, { .s = s } }; }
static inline jv jobjv(struct jobj *o) { return (jv){ V_OBJ, { .o = o } }; }
static inline int is_obj(jv v) { return v.t == V_OBJ; }
static inline int is_str(jv v) { return v.t == V_STR; }
static inline int is_num(jv v) { return v.t == V_NUM; }
static inline int is_nullish(jv v) { return v.t <= V_NULL || v.t == V_HOLE; }
static inline int is_cls(jv v, int c) { return v.t == V_OBJ && v.v.o->g.cls == c; }
static inline int callable(jv v) { while (is_cls(v, C_PROXY)) v = v.v.o->u.b.fn; return v.t == V_OBJ && v.v.o->g.cls >= C_FUNC && v.v.o->g.cls <= C_BOUND; }
static inline int is_arr(jv v) { while (is_cls(v, C_PROXY)) v = v.v.o->u.b.fn; return is_cls(v, C_ARR); }      /* Array.isArray: крізь Proxy */

/* js.c */
void *gc_alloc(struct js *j, int kind, size_t n);
void gc_run(struct js *j);
struct jstr *str_new(struct js *j, const char *s, size_t n);
struct jstr *str_z(struct js *j, const char *s);
struct jstr *str_cat(struct js *j, struct jstr *a, struct jstr *b);
const char *str_c(struct js *j, struct jstr *s);          /* байти з нулем у кінці */
struct jstr *intern(struct js *j, struct jstr *s);
struct jstr *atom(struct js *j, const char *s);           /* інтернований і ніколи не звільняється */
struct jobj *obj_new(struct js *j, int cls, struct jobj *proto);
struct jobj *arr_new(struct js *j, uint32_t n);
void arr_push(struct js *j, struct jobj *a, jv v);
struct prop *prop_find(struct jobj *o, struct jstr *k);
void prop_def(struct js *j, struct jobj *o, struct jstr *k, jv v, int fl);
int  prop_del(struct js *j, struct jobj *o, struct jstr *k);
int  del_key(struct js *j, struct jobj *o, struct jstr *k);      /* оператор delete: також елементи масиву і Proxy */
jv   px_trap(struct js *j, struct jobj *o, const char *name);      /* пастка обробника Proxy або UNDEF */
struct jobj *proto_get(struct js *j, struct jobj *o);
jv   get_on(struct js *j, struct jobj *o, struct jstr *k, jv self);      /* Reflect.get з окремим отримувачем */
void acc_def(struct js *j, struct jobj *o, struct jstr *k, jv get, jv set, int fl);
jv   get_k(struct js *j, jv o, struct jstr *k);
void set_k(struct js *j, jv o, struct jstr *k, jv v);
jv   get_v(struct js *j, jv o, jv k);
void set_v(struct js *j, jv o, jv k, jv v);
struct jstr *to_key(struct js *j, jv k);                   /* інтернований рядок або символ */
int  has_prop(struct js *j, struct jobj *o, jv k, int own);
int  arr_index(const struct jstr *k, uint32_t *i);        /* 1 = рядок є записом індексу */
int  truthy(jv v);
double to_num(struct js *j, jv v);
int32_t to_i32(struct js *j, jv v);
double to_int(struct js *j, jv v);                         /* ціле до нуля, NaN -> 0 */
struct jstr *to_str(struct js *j, jv v);
jv   to_prim(struct js *j, jv v, int want_str);
struct jstr *num_str(struct js *j, double d);
double str_num(const char *s, uint32_t n, uint32_t *used); /* найдовше число на початку; used = 0 - немає */
int  strict_eq(struct js *j, jv a, jv b);
int  same_zero(struct js *j, jv a, jv b);
jv   call(struct js *j, jv fn, jv self, int argc, jv *argv);
jv   construct(struct js *j, jv fn, int argc, jv *argv, jv newt);
jv   throw_err(struct js *j, int type, const char *fmt, const char *arg);
struct jobj *err_new(struct js *j, int type, struct jstr *msg);
jv   run_program(struct js *j, const char *src, uint32_t n, const char *name);
int  iterate(struct js *j, jv it, int (*f)(struct js *j, void *u, jv v), void *u);      /* f повертає 1, щоб зупинитись */
jv   co_resume(struct js *j, struct jobj *g, int mode, jv v);      /* mode 0 next, 1 throw, 2 return -> {value, done} */
void rx_free(struct js *j, struct rx *r);
struct ment *map_get(struct js *j, struct jobj *m, jv k);
void map_set(struct js *j, struct jobj *m, jv k, jv v);
int  map_del(struct js *j, struct jobj *m, jv k);

/* jsparse.c */
struct fn *js_parse(struct js *j, const char *s, uint32_t n, int body_of);      /* 0 = SyntaxError уже кинуто. body_of: дозволити return */
uint32_t js_utf8(char *o, uint32_t cp);
/* jslib.c, jsdom.c */
void lib_init(struct js *j);
enum { K_KEYS, K_NAMES, K_SYMS };
struct jobj *own_keys(struct js *j, jv v, int which);
void dom_init_js(struct js *j);
jv   make_regex(struct js *j, struct jstr *src, struct jstr *flags);
jv   node_wrap(struct js *j, struct node *n);
void def_fn(struct js *j, struct jobj *o, const char *name, jnative f, int magic, int len);
struct jobj *new_native(struct js *j, const char *name, jnative f, int magic, int len);
/* jsregex.c */
struct rx *rx_compile(struct js *j, const char *s, uint32_t n, const char *flags, const char **err);
int  rx_exec(struct js *j, const struct rx *r, const char *s, uint32_t n, uint32_t at, int *cap);       /* cap[2*i], cap[2*i+1]; 1 = збіг */
int  rx_groups(const struct rx *r);
const char *rx_name(const struct rx *r, int g);           /* ім'я групи або 0 */
int  rx_flag(const struct rx *r, char f);
#endif
