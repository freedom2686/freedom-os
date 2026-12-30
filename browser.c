/* Вікно браузера: адресний рядок, історія, прокрутка, малювання. Саму сторінку (мережа, розбір, стилі, скрипти,
 * розкладка) веде окрема задача "browser" через page.c. Дві задачі обмінюються лише готовими кадрами (struct view),
 * чергою подій і кількома прапорцями, тож стільниця не завмирає, що б сторінка не робила. */
#include "browser.h"
#include "gfx.h"
#include "page.h"
#include "paint.h"
#include "text.h"
#include "cookie.h"
#include "ui.h"
#include "html.h"
#include "http.h"
#include "net.h"
#include "tls.h"
#include "clock.h"
#include "klib.h"
#include "mem.h"
#include "sched.h"

#define BAR_H BROWSER_BAR_H
#define STAT_H 22
#define SB_W 14
#define HIST 32
#define STACK (2u * 1024 * 1024)         /* розкладка й скрипти рекурсивні */
#define STACK_LAYOUT (900u * 1024)       /* стільки лишаємо розкладці під скриптом, що її викликав */
#define SCRIPT_TICKS 1000                /* скільки один скрипт може працювати, не віддаючи керування (10 с) */

/* ---- обмін між задачами (зміни - під irq_save) ---- */
static char req_url[URL_MAX];
static char *req_post, req_page[URL_MAX]; /* форма: тип і тіло (0 - звичайний перехід) і сторінка, з якої її надіслано */
static volatile uint32_t req_gen = 0, done_gen = 0;
static struct http_progress prog;
static struct view *ready;                /* новий кадр для вікна */
static char ready_url[URL_MAX];
static volatile int ready_fresh, busy, halt, page_edit, js_on = 1, js_errors;     /* ready_fresh: кадр уже нової сторінки */
static volatile int want_w = 792, want_h = 540, cur_scroll;
static volatile int ask, ask_y;           /* команда сторінки вікну (WC_*); одна за раз */
static char ask_arg[URL_MAX], *ask_post;
static int task_id = -1;
enum { EV_CLICK, EV_HOVER, EV_KEY, EV_SCROLL };
static struct { int kind, x, y; char key[12]; } evq[512];
static volatile uint32_t ev_w = 0, ev_r = 0;

/* ---- стан вікна (лише задача gui) ---- */
static struct view *view;
static int scroll = 0, view_w = 0, view_h = 0, hover = -1, sb_drag = 0, sb_off = 0;
static char cur_url[URL_MAX], input[URL_MAX], alert[400];
static uint32_t ilen = 0;
static int editing = 0, sel_all = 0, touched = 0;      /* touched: людина вже щось робила на цій сторінці */
static char *hist[HIST];
static int nhist = 0;

/* ---- пошук ---- */
static const struct { const char *name, *url; } engines[] = {
    { "DuckDuckGo", "https://html.duckduckgo.com/html/?q=" }, { "Bing", "https://www.bing.com/search?q=" }, { "Google", "https://www.google.com/search?q=" } };
enum { ENGINES = 3, GOOGLE = 2 };
static volatile int engine;
static char last_q[512];                  /* останній запит, уже закодований */

/* ================= службові сторінки ================= */
#define SMALL 16384
static void cat_esc(char *o, const char *s) {          /* текст у HTML: екранувати спецсимволи */
    uint32_t n = (uint32_t)strlen(o);
    for (; *s && n + 8 < SMALL; s++) {
        const char *e = *s == '<' ? "&lt;" : *s == '&' ? "&amp;" : *s == '"' ? "&quot;" : 0;
        if (e) while (*e) o[n++] = *e++; else o[n++] = *s;
    }
    o[n] = 0;
}
static void cat_query(char *o, const char *s, uint32_t max) {       /* значення параметра запиту: %XX */
    static const char hex[] = "0123456789ABCDEF";
    for (; *s; s++) {
        uint8_t c = (uint8_t)*s;
        char b[4] = { (char)c, 0, 0, 0 };
        if (c == ' ') b[0] = '+';
        else if (!((c >= '0' && c <= '9') || (ks_lower((char)c) >= 'a' && ks_lower((char)c) <= 'z') || c == '-' || c == '.' || c == '_')) {
            b[0] = '%'; b[1] = hex[c >> 4]; b[2] = hex[c & 15];
        }
        ks_cat(o, b, max);
    }
}
static const char *err_uk(int e) {
    switch (e) {
    case NET_ENOIF: return "Немає з'єднання з мережею. Перевірте вікно «Мережа».";
    case NET_EARP: return "Шлюз або сервер недоступний.";
    case NET_ETIMEOUT: return "Сервер не відповів вчасно.";
    case NET_EREFUSED: return "Сервер відхилив з'єднання.";
    case NET_ERESET: return "З'єднання обірвано.";
    case NET_EDNS: return "Такого сайту не знайдено.";
    case NET_ENOMEM: return "Не вистачає пам'яті.";
    case HTTP_EURL: return "Некоректна адреса.";
    case HTTP_EPROTO: return "Сервер надіслав незрозумілу відповідь.";
    case HTTP_EREDIR: return "Забагато переадресацій.";
    case TLS_EALERT: return "Сервер відхилив захищене з'єднання (TLS).";
    case TLS_EPROTO: return "Сервер надіслав незрозумілу відповідь TLS.";
    case TLS_EUNTRUSTED: return "Сертифікат сайту не підписаний жодним відомим цьому браузеру коренем.";
    case TLS_EHOSTNAME: return "Сертифікат сайту видано на іншу адресу.";
    case TLS_EEXPIRED: return "Термін дії сертифіката сайту закінчився (або ще не почався).";
    case TLS_ECIPHER: return "Сервер не підтримує жодного зі способів шифрування, які вміє цей браузер.";
    case TLS_ECERT: return "Сертифікат сайту недійсний.";
    default: return "Помилка мережі.";
    }
}
#define PAGE_CSS "<style>body{margin:0;background:#f5f7fb;color:#1f2937;font-size:15px;line-height:1.5}main{max-width:680px;margin:32px auto;padding:0 20px}h1{font-size:28px;margin:0 0 14px;line-height:1.2}h3{font-size:15px;margin:0 0 8px}a{color:#2563eb;text-decoration:none}" \
    ".c{background:#fff;border-radius:14px;padding:18px 22px;margin:16px 0;box-shadow:0 1px 3px rgba(15,23,42,.12)}.n{color:#6b7280;font-size:13px}pre{background:#f3f4f6;padding:10px;border-radius:8px;white-space:pre-wrap}ul{margin:0;padding-left:20px}li{margin:3px 0}</style><main>"

static void engine_links(char *o, const char *act) {   /* кнопки вибору: "about:engine0" ... або той самий запит в іншому пошуку */
    for (int i = 0; i < ENGINES; i++) {
        char d[2] = { (char)('0' + i), 0 };
        ks_cat(o, "<a class='e", SMALL); if (i == engine) ks_cat(o, " on", SMALL);
        ks_cat(o, "' href='", SMALL); ks_cat(o, act, SMALL); ks_cat(o, d, SMALL); ks_cat(o, "'>", SMALL); ks_cat(o, engines[i].name, SMALL); ks_cat(o, "</a>", SMALL);
    }
}
#define ENGINE_CSS "<style>.e{display:inline-block;padding:6px 14px;margin:0 8px 0 0;border-radius:16px;background:#e5eaf3;color:#334155}.on{background:#2563eb;color:#fff}</style>"
static void home_page(char *o) {
    char ip[16];
    struct netif *n = net_active();
    ks_cpy(o, "<title>Початкова сторінка</title>" PAGE_CSS ENGINE_CSS
              "<style>.top{text-align:center;padding:26px 0 10px}form{display:flex;background:#fff;border-radius:26px;padding:6px 6px 6px 20px;margin:20px 0 14px;box-shadow:0 2px 10px rgba(15,23,42,.14)}"
              "input{flex:1;border:0;font-size:17px;padding:6px 0}button{border:0;border-radius:20px;background:#2563eb;color:#fff;font-size:15px;padding:9px 20px}.g{display:grid;grid-template-columns:1fr 1fr;gap:10px}.g a{background:#fff;border-radius:12px;padding:12px 16px;box-shadow:0 1px 3px rgba(15,23,42,.12)}.g span{display:block;color:#6b7280;font-size:13px}</style>"
              "<div class=top><h1>Freedom OS</h1><form action='about:search'><input name=q placeholder='Що шукаємо?'><button>Знайти</button></form>", SMALL);
    engine_links(o, "about:engine"); ks_cat(o, "</div>", SMALL);
    if (engine == GOOGLE) ks_cat(o, "<div class=c>Google часто просить довести, що ви не робот. Таку перевірку цей браузер пройти не може, тож замість результатів буде відмова. DuckDuckGo і Bing працюють без цього.</div>", SMALL);
    ks_cat(o, "<div class=g><a href='https://uk.wikipedia.org/'>Вікіпедія<span>вільна енциклопедія</span></a><a href='https://www.debian.org/'>Debian<span>операційна система</span></a>"
              "<a href='https://news.ycombinator.com/'>Hacker News<span>новини технологій</span></a><a href='http://info.cern.ch/'>info.cern.ch<span>перший сайт у світі</span></a></div>"
              "<div class=c><h3>Стан</h3>", SMALL);
    if (n) { ip_str(n->ip, ip); ks_cat(o, "Мережа: ", SMALL); ks_cat(o, n->name, SMALL); ks_cat(o, ", адреса ", SMALL); ks_cat(o, ip, SMALL); }
    else ks_cat(o, "<b>Мережі немає.</b> Відкрийте «Мережа» в меню.", SMALL);
    ks_cat(o, "<br>Cookies у пам'яті: ", SMALL); ks_catu(o, (uint32_t)cookie_count(), SMALL);
    ks_cat(o, ". <a href='about:clear'>Очистити</a><p class=n>Пошукові запити йдуть на вибраний сторонній сервіс. Cookies живуть лише до вимкнення, чужі сайти їх не отримують. "
              "Відео, звуку й веб-шрифтів немає, тож складні сайти виглядатимуть простіше. Помилки скриптів - на <a href='about:log'>about:log</a>.</div>", SMALL);
}
static void captcha_page(char *o) {                     /* Google не пускає: запропонувати той самий запит деінде */
    ks_cpy(o, "<title>Google не відповів</title>" PAGE_CSS ENGINE_CSS "<div class=c><h1>Google просить довести, що ви не робот</h1><p>Для цієї перевірки потрібні можливості, яких цей браузер не має, тому результатів Google показати не вдалося.<p>Той самий запит в іншому пошуку:<p>", SMALL);
    for (int i = 0; i < GOOGLE; i++) { ks_cat(o, "<a class='e on' href='", SMALL); ks_cat(o, engines[i].url, SMALL); ks_cat(o, last_q, SMALL); ks_cat(o, "'>", SMALL); ks_cat(o, engines[i].name, SMALL); ks_cat(o, "</a>", SMALL); }
    ks_cat(o, "</div>", SMALL);
}
static void error_page(char *o, int e, const char *url) {
    ks_cpy(o, "<title>Помилка</title>" PAGE_CSS "<div class=c><h1>Не вдалося відкрити сторінку</h1><p>", SMALL);
    ks_cat(o, err_uk(e), SMALL); ks_cat(o, "<p class=n>", SMALL); cat_esc(o, url);
    ks_cat(o, "</div>", SMALL);
}

/* ================= задача сторінки ================= */
static struct web *web;
static uint32_t gen, t0;                                /* яку сторінку ведемо; коли почалась поточна дія */
static char plog[8192];                                 /* журнал скриптів сторінки (about:log) */

static int h_stop(void *u) { (void)u; return gen != req_gen || sched_now() - t0 > SCRIPT_TICKS; }
static uint32_t h_ms(void *u) { (void)u; return sched_now() * 10; }
static uint32_t h_unix(void *u) { (void)u; return clock_now_unix(); }
static int h_scroll(void *u) { (void)u; return cur_scroll; }
static void h_log(void *u, int lv, const char *s) {
    (void)u;
    if (lv == 2) js_errors++;
    uint32_t n = (uint32_t)strlen(plog);
    if (n + 600 > sizeof plog) {                        /* місце скінчилось: викинути старішу половину */
        const char *c = plog + n / 2;
        while (*c && *c != '\n') c++;
        memmove(plog, c, strlen(c) + 1);
    }
    n = (uint32_t)strlen(plog);
    ks_cat(plog, lv == 2 ? "! " : lv ? "? " : "  ", sizeof plog);
    ks_cat(plog, s, n + 590 < sizeof plog ? n + 590 : sizeof plog); ks_cat(plog, "\n", sizeof plog);
}
static void h_cookie(void *u, const char *url, const char *set, char *o, uint32_t max) {
    struct url *a = kmalloc(sizeof *a);
    (void)u;
    if (a && !url_parse(url, a)) { if (set) cookie_set(a, set, (uint32_t)strlen(set), 1, clock_now_unix()); else cookie_get(a, 1, clock_now_unix(), o, max); }
    kfree(a);
}
static int h_get(void *u, const char *url, const char *post, struct http_resp *r) {
    (void)u;
    if (gen != req_gen || halt) return NET_EABORT;
    prog.cors = web_cors(web);
    int e = http_request(url, post, web_url(web), r, &prog);
    prog.cors = 0;
    t0 = sched_now();                                   /* час мережі скрипту не рахуємо */
    return e;
}
static const struct web_host host = { 0, h_get, h_stop, h_ms, h_unix, h_log, http_strerror, h_scroll, h_cookie };

static void publish(struct view *v, int fresh, const char *url) {
    uint32_t f = irq_save();
    struct view *old = ready;
    if (gen != req_gen) { old = v; v = 0; }             /* вже просять іншу сторінку */
    else { ready = v; if (fresh) { ready_fresh = 1; ks_cpy(ready_url, url, URL_MAX); done_gen = gen; } }
    irq_restore(f);
    view_free(old);
}
static struct web *load(const char *url, const char *post, const char *page) {      /* завантажити адресу (або скласти службову сторінку) */
    static struct http_resp r;
    struct web *w = 0;
    char *o = kmalloc(SMALL);
    if (!o) return 0;
    int own = 1, js = js_on;
    o[0] = 0;
    memset(&r, 0, sizeof r);
    ks_cpy(r.url, url, URL_MAX);
    if (ks_eq(url, "about:log")) {
        ks_cpy(o, "<title>Журнал скриптів</title>" PAGE_CSS "<div class=c><h1>Журнал скриптів</h1><p class=n>Попередня сторінка. ! - помилка, ? - попередження<pre>", SMALL);
        cat_esc(o, plog[0] ? plog : "порожньо");
    } else if (ks_ieqn(url, "about:", 6)) {
        if (ks_ieqn(url, "about:engine", 12) && url[12] >= '0' && url[12] < '0' + ENGINES) engine = url[12] - '0';
        if (ks_eq(url, "about:clear")) cookie_clear();
        home_page(o); ks_cpy(r.url, "about:home", URL_MAX);
    }
    else {
        plog[0] = 0;
        int e = http_request(url, post, post ? page : 0, &r, &prog), sorry = 0;
        for (const char *c = r.url; *c; c++) if (ks_ieqn(c, ".google.", 8)) sorry |= 1; else if (ks_ieqn(c, "/sorry/", 7)) sorry |= 2;
        if (e) error_page(o, e, r.url);
        else if (sorry == 3 && last_q[0]) captcha_page(o);
        else {
            int html = !r.type[0] || ks_ieqn(r.type, "text/html", 9) || ks_ieqn(r.type, "application/xhtml", 17), img = ks_ieqn(r.type, "image/", 6);
            if (!r.len) {
                ks_cpy(o, "<title>Порожня відповідь</title>" PAGE_CSS "<div class=c><h1>Порожня відповідь</h1><p>Код ", SMALL);
                ks_catu(o, (uint32_t)r.status, SMALL); ks_cat(o, " ", SMALL); cat_esc(o, r.reason);
            } else if (html) own = 0;
            else if (img) { ks_cpy(o, "<title>Картинка</title><body style='margin:0;background:#202020;text-align:center'><img style='max-width:100%' src=\"", SMALL); cat_esc(o, r.url); ks_cat(o, "\">", SMALL); }
            else if (ks_ieqn(r.type, "text/", 5) || ks_ieqn(r.type, "application/json", 16) || ks_ieqn(r.type, "application/javascript", 22)) {
                char *p = kmalloc(r.len * 5 + 64);         /* простий текст: екранований, у <pre> */
                if (p) {
                    uint32_t n = 0;
                    ks_cpy(p, "<pre style='white-space:pre-wrap'>\n", 64); n = (uint32_t)strlen(p);
                    for (uint32_t i = 0; i < r.len; i++) { const char *c = r.body[i] == '<' ? "&lt;" : r.body[i] == '&' ? "&amp;" : 0; if (c) while (*c) p[n++] = *c++; else p[n++] = (char)r.body[i]; }
                    http_free(&r);
                    r.buf = r.body = (uint8_t *)p; r.len = n; own = 0; js = 0;
                }
            } else {
                ks_cpy(o, "<title>Файл</title>" PAGE_CSS "<div class=c><h1>Цей файл показати не можна</h1><p>Тип: ", SMALL);
                cat_esc(o, r.type); ks_cat(o, "<p>Зберегти його можна в терміналі: get адреса ім'я", SMALL);
            }
        }
    }
    if (own) { http_free(&r); r.buf = 0; r.body = (uint8_t *)o; r.len = (uint32_t)strlen(o); ks_cpy(r.charset, "utf-8", sizeof r.charset); js = 0; }
    t0 = sched_now();
    w = web_open(&host, &r, want_w, want_h, js, (uintptr_t)sched_cur_task()->stack + STACK_LAYOUT);
    if (!own) http_free(&r);
    kfree(o);
    return w;
}
static int events(void) {                               /* скільки подій передано сторінці */
    int n = 0;
    while (ev_r != ev_w && gen == req_gen) {
        uint32_t i = ev_r % 512;
        int k = evq[i].kind, x = evq[i].x, y = evq[i].y; char key[12];
        memcpy(key, evq[i].key, sizeof key);
        ev_r++;
        t0 = sched_now();
        if (k == EV_CLICK) web_click(web, x, y);
        else if (k == EV_HOVER) web_hover(web, x, y);
        else if (k == EV_KEY) web_key(web, key);
        else web_event(web, "scroll");
        n++;
    }
    return n;
}
static void commands(void) {                            /* передати вікну, чого хоче сторінка */
    static char a[URL_MAX];
    int y;
    while (!ask) {
        int k = web_command(web, a, sizeof a, &y);
        if (!k) return;
        if (k == WC_POST) { const char *b = web_post(web); uint32_t n = (uint32_t)strlen(b) + 1; if (!(ask_post = kmalloc(n))) return; memcpy(ask_post, b, n); }
        uint32_t f = irq_save();
        memcpy(ask_arg, a, sizeof a); ask_y = y; ask = k;
        irq_restore(f);
    }
}
static void loader(void *arg) {
    static char url[URL_MAX], page[URL_MAX];
    int more = 0, wait = -1;
    uint32_t drawn = 0, next = 0, opened = 0, cost = 0;      /* cost - скільки тривала остання розкладка */
    (void)arg;
    gen = done_gen;
    for (;;) {
        if (gen != req_gen) {                           /* нова адреса */
            uint32_t f = irq_save();
            gen = req_gen;
            memcpy(url, req_url, URL_MAX); memcpy(page, req_page, URL_MAX);
            char *post = req_post; req_post = 0;
            prog.abort = 0; prog.stage = 0; prog.bytes = 0; prog.keep = prog.jar = 1; halt = 0; js_errors = 0;
            irq_restore(f);
            web_close(web);
            web = load(url, post, page);
            kfree(post);
            f = irq_save(); ev_r = ev_w; page_edit = 0; ask = 0; irq_restore(f);
            if (gen != req_gen) continue;
            if (!web) { publish(0, 1, url); busy = 0; continue; }
            more = busy = 1; wait = 0; drawn = 0; next = opened = sched_now();
        }
        if (!web) { task_sleep(5); continue; }
        web_resize(web, want_w, want_h);
        if (events()) { wait = 0; next = sched_now(); }
        t0 = sched_now();
        if (wait >= 0 && (int32_t)(sched_now() - next) >= 0) { wait = web_timers(web); next = sched_now() + (uint32_t)(wait > 0 ? (wait + 9) / 10 : 1); }
        commands();
        t0 = sched_now();
        if (!halt) more = web_step(web); else more = 0;
        if (more) { wait = 0; next = sched_now(); }     /* скрипт міг завести таймер, коротший за той, якого чекаємо */
        busy = more;
        /* Поки сторінка вантажиться, показуємо проміжний стан не частіше ніж 4 рази на секунду, далі - одразу */
        int bare = !drawn && more && !web_styled(web) && sched_now() - opened < 400;      /* без стилів не показуємо, але й не чекаємо їх понад 4 с */
        if (gen == req_gen && !bare && (!more || sched_now() - drawn > 25 + cost * 4)) {
            uint32_t r0 = sched_now();
            struct view *v = web_render(web);
            cost = sched_now() - r0;
            page_edit = web_editing(web);
            if (v || (!drawn && !more)) { publish(v, !drawn, web_url(web)); drawn = sched_now() | 1; }
            else if (!drawn) drawn = 0;
        }
        commands();
        if (!more && ev_r == ev_w) {
            uint32_t s = wait < 0 ? 10 : (int32_t)(next - sched_now()) > 0 ? next - sched_now() : 1;
            task_sleep(s > 10 ? 10 : s);
            if (wait < 0) wait = web_timers(web);       /* події теж могли завести таймер */
        } else if (more) task_sleep(1);                 /* дати дихнути стільниці */
    }
}

/* ================= навігація ================= */
static int loading(void) { return done_gen != req_gen; }
static void push(int kind, int x, int y, const char *key) {
    uint32_t f = irq_save();
    if (kind == EV_HOVER && ev_w != ev_r && evq[(ev_w - 1) % 512].kind == EV_HOVER) ev_w--;      /* рухи миші зливаємо в один */
    if (ev_w - ev_r < 512) {
        uint32_t i = ev_w % 512;
        evq[i].kind = kind; evq[i].x = x; evq[i].y = y; ks_cpy(evq[i].key, key, sizeof evq[i].key);
        ev_w++;
    }
    irq_restore(f);
    if (task_id > 0) sched_wake(task_id, 0);
}
static void request_with(const char *url, char *post) {  /* post (kmalloc) переходить до задачі сторінки */
    static char u[URL_MAX];
    if (ks_ieqn(url, "about:search?q=", 15)) {          /* поле пошуку на початковій сторінці */
        ks_cpy(last_q, url + 15, sizeof last_q);
        ks_cpy(u, engines[engine].url, URL_MAX); ks_cat(u, last_q, URL_MAX);
        url = u;
    }
    uint32_t f = irq_save();
    char *old = req_post;
    ks_cpy(req_url, url, URL_MAX); ks_cpy(req_page, cur_url, URL_MAX); req_post = post;
    req_gen++; prog.abort = 1;
    irq_restore(f);
    kfree(old);
    touched = 0;
    ks_cpy(input, url, URL_MAX); ilen = (uint32_t)strlen(input);
    editing = 0; alert[0] = 0;
}
static void request(const char *url) { request_with(url, 0); }
static void stop(void) {                                /* перше натискання - не вантажити далі, показати, що є */
    uint32_t f = irq_save();
    if (loading()) { prog.abort = 1; req_gen++; done_gen = req_gen; ks_cpy(req_url, "about:home", URL_MAX); }
    else { halt = 1; prog.abort = 1; }
    irq_restore(f);
    ks_cpy(input, cur_url, URL_MAX); ilen = (uint32_t)strlen(input);
}
static void remember(void) {                           /* поточна адреса -> історія */
    if (!cur_url[0]) return;
    if (nhist == HIST) { kfree(hist[0]); memmove(hist, hist + 1, sizeof hist[0] * (HIST - 1)); nhist--; }
    char *s = kmalloc((uint32_t)strlen(cur_url) + 1);
    if (s) { ks_cpy(s, cur_url, (uint32_t)strlen(cur_url) + 1); hist[nhist++] = s; }
}
static void go(const char *url) { remember(); request(url); }
static void back(void) {
    if (!nhist) return;
    char *s = hist[--nhist];
    request(s);
    kfree(s);
}
static void submit(void) {                             /* Enter в адресному рядку: адреса чи пошук? */
    static char u[URL_MAX];
    uint32_t n = 0;
    int space = 0, dot = 0;
    while (ilen && input[ilen - 1] == ' ') input[--ilen] = 0;
    while (input[n] == ' ') n++;
    const char *s = input + n;
    if (!*s) return;
    for (const char *p = s; *p && *p != '/'; p++) { if (*p == ' ' || (uint8_t)*p >= 128) space = 1; if (*p == '.' || *p == ':') dot = 1; }
    if (space || !dot) { last_q[0] = 0; cat_query(last_q, s, sizeof last_q); ks_cpy(u, engines[engine].url, URL_MAX); ks_cat(u, last_q, URL_MAX); }
    else {
        u[0] = 0;
        if (!ks_ieqn(s, "http://", 7) && !ks_ieqn(s, "https://", 8) && !ks_ieqn(s, "about:", 6)) ks_cpy(u, "http://", URL_MAX);
        ks_cat(u, s, URL_MAX);
    }
    go(u);
}

int browser_open(void) {
    const struct task *t = task_get(task_id);
    if (task_id < 0 || !ks_eq(t->name, "browser") || t->state == T_ZOMBIE || t->state == T_UNUSED) {
        done_gen = req_gen;
        web = 0;                                        /* якщо задачу вбили командою kill, її пам'ять уже не повернути */
        struct heap_stats h;
        heap_get_stats(&h);
        web_memory = (h.used_bytes + h.free_bytes) / 4 * 3;       /* решта купи - стільниці, файлам і завантаженням */
        if (web_memory > (size_t)2400 << 20) web_memory = (size_t)2400 << 20;
        task_id = task_create_big("browser", loader, 0, STACK);
        if (task_id < 0) return -1;
    }
    if (!view && !loading()) { cur_url[0] = 0; request("about:home"); }
    editing = 1; sel_all = 1;
    return 0;
}
const char *browser_title(void) { return view && view->title[0] ? view->title : 0; }

static int max_scroll(void) { int m = (view ? view->h : 0) - view_h; return m > 0 ? m : 0; }
static void scroll_to(int y) {
    int m = max_scroll(), o = scroll;
    scroll = y > m ? m : y;
    if (scroll < 0) scroll = 0;
    cur_scroll = scroll;
    if (scroll != o) push(EV_SCROLL, 0, 0, "");
}

int browser_tick(void) {
    static uint32_t last_bytes, last_stage, last_frame;
    static int last_busy, last_err;
    int dirty = 0, b = loading() * 2 + busy;
    if (ready || ready_fresh) {
        uint32_t f = irq_save();
        struct view *old = view;
        int fresh = ready_fresh;
        if (ready || fresh) { view = ready; ready = 0; } else old = 0;
        ready_fresh = 0;
        if (fresh) memcpy(cur_url, ready_url, URL_MAX);
        irq_restore(f);
        view_free(old);
        hover = -1;
        if (fresh) {
            scroll = cur_scroll = 0; touched = 0;
            if (!editing || sel_all) { ks_cpy(input, ks_eq(cur_url, "about:home") ? "" : cur_url, URL_MAX); ilen = (uint32_t)strlen(input); }
        } else if (scroll > max_scroll()) scroll_to(scroll);
        dirty = 1;
    }
    if (ask) {
        static char a[URL_MAX];
        int k = ask, y = ask_y;
        memcpy(a, ask_arg, sizeof a);
        ask = 0;
        dirty = 1;
        if (k == WC_NAV) { if (touched) go(a); else request(a); }      /* сторінка сама перейшла далі: "Назад" має її проминути */
        else if (k == WC_POST) { char *b = ask_post; ask_post = 0; remember(); request_with(a, b); }
        else if (k == WC_BACK) back();
        else if (k == WC_RELOAD) request(cur_url);
        else if (k == WC_URL) { ks_cpy(cur_url, a, URL_MAX); if (!editing) { ks_cpy(input, a, URL_MAX); ilen = (uint32_t)strlen(input); } }
        else if (k == WC_ALERT) ks_cpy(alert, a, sizeof alert);
        else if (k == WC_SCROLL) scroll_to(y);
    }
    if (b && (prog.bytes != last_bytes || (uint32_t)prog.stage != last_stage)) dirty = 1;
    if (b != last_busy || js_errors != last_err) dirty = 1;
    if (view && view->animated && sched_now() - last_frame >= 6) { last_frame = sched_now(); dirty = 1; }      /* рухомі GIF */
    last_bytes = prog.bytes; last_stage = (uint32_t)prog.stage; last_busy = b; last_err = js_errors;
    return dirty;
}

/* ================= малювання ================= */
static struct surf canvas(void) { struct surf s; s.px = gfx_surface(&s.x0, &s.y0, &s.x1, &s.y1); s.w = gfx_w(); return s; }
static void btn(int x, int y, int w, int h, const char *t, int size, uint32_t bg, uint32_t fg) {
    if (bg >> 24) ui_round(x, y, w, h, h / 2, bg);
    ui_text(x + (w - ui_text_w(t, size, 0)) / 2, ui_mid(y, h, size), t, size, 0, fg);
}
#define X_BACK 8
#define X_LOAD 44
#define X_HOME 80
#define X_URL  122
#define B_SIZE 32
#define JS_W   36
#define ENG_W  98
static int js_x(int cw) { return cw - JS_W - 8; }
static int eng_x(int cw) { return js_x(cw) - ENG_W - 6; }

static int imin(int a, int b) { return a < b ? a : b; }
static void sb_geometry(int *y, int *h) {              /* повзунок відносно верху сторінки */
    int total = view ? view->h : 0;
    *h = total > view_h ? (int)((int64_t)view_h * view_h / total) : view_h;
    if (*h < 24) *h = 24;
    if (*h > view_h) *h = view_h;
    int m = max_scroll();
    *y = m ? (int)((int64_t)(view_h - *h) * scroll / m) : 0;
}
static void draw_alert(int cx, int cy) {               /* повідомлення alert() */
    int w = imin(view_w - 40, 440), x = cx + (view_w - w) / 2, y = cy + 40, rows = 1;
    const char *s = alert, *p; int tw = 0, max = (w - 48) * 64;
    for (int pass = 0; pass < 2; pass++) {              /* спершу рахуємо рядки, потім малюємо */
        const char *line = s, *sp = 0; int n = 0; tw = 0;
        if (pass) {
            struct surf c = canvas(); int h = rows * 21 + 84;
            paint_shadow(&c, x, y, w, h, 14, 8, 30, 0x50000000); paint_round(&c, x, y, w, h, 14, 0xFFFFFFFF);
        }
        for (p = s;;) {
            uint32_t k = 1; while ((p[k] & 0xC0) == 0x80 && *p) k++;
            int c = *p ? txt_width(0, 15, p, k) : 0, wrap = *p && *p != '\n' && tw + c > max && p > line;
            if (!*p || *p == '\n' || wrap) {
                const char *e = wrap && sp ? sp : p;
                if (pass && n < 14) { struct surf q = canvas(); paint_text(&q, x + 24, y + 34 + n * 21, line, (uint32_t)(e - line), 0, 15, 0x1F2937); }
                n++;
                if (!*p) break;
                p = line = *e == ' ' || *e == '\n' ? e + 1 : e; sp = 0; tw = 0;
                continue;
            }
            if (*p == ' ') sp = p;
            tw += c; p += k;
        }
        if (!pass) rows = imin(n, 14);
    }
    btn(x + w - 96, y + rows * 21 + 36, 76, 32, "OK", 14, 0xFF2563EB, 0xFFFFFF);
}

void browser_draw(int cx, int cy, int cw, int ch) {
    view_w = cw - SB_W; view_h = ch - BAR_H - STAT_H;
    if (view_h < 16) view_h = 16;
    want_w = view_w; want_h = view_h;
    gfx_rect(cx, cy, cw, BAR_H, 0xF1F4F9);
    gfx_rect(cx, cy + BAR_H - 1, cw, 1, 0xDCE2EC);
    btn(cx + X_BACK, cy + 5, B_SIZE, B_SIZE, "\xE2\x86\x90", 20, 0, nhist > 0 ? 0x334155 : 0xB6C0CF);
    btn(cx + X_LOAD, cy + 5, B_SIZE, B_SIZE, loading() || busy ? "\xE2\x9C\x95" : "\xE2\x86\xBB", loading() || busy ? 16 : 21, 0, 0x334155);
    btn(cx + X_HOME, cy + 5, B_SIZE, B_SIZE, "\xE2\x8C\x82", 22, 0, 0x334155);
    btn(cx + eng_x(cw), cy + 7, ENG_W, 28, engines[engine].name, 13, 0xFFE2E8F2, 0x334155);
    btn(cx + js_x(cw), cy + 7, JS_W, 28, "JS", 13, js_on ? 0xFF2563EB : 0xFFE2E8F2, js_on ? 0xFFFFFF : 0x64748B);

    int ux = cx + X_URL, uw = eng_x(cw) - X_URL - 8;
    if (editing) ui_round(ux - 2, cy + 4, uw + 4, 34, 17, 0xFF93B8FA);
    ui_round(ux, cy + 6, uw, 30, 15, 0xFFFFFFFF);
    int tw = ui_text_w(input, 14, 0), tx = ux + 16, base = cy + 26, sec = !editing && ks_ieqn(cur_url, "https:", 6) && !loading() && ilen && view && !ks_eq(view->title, "Помилка") && !ks_eq(view->title, "Google не відповів");
    if (sec) {                                          /* замочок: з'єднання захищене */
        ui_round(tx + 1, cy + 14, 8, 10, 4, 0xFF15803D); ui_round(tx + 3, cy + 16, 4, 8, 2, 0xFFFFFFFF); ui_round(tx - 1, cy + 19, 12, 9, 2, 0xFF15803D);
        tx += 18;
    }
    gfx_clip(ux + 12, cy + 6, uw - 24, 30);
    if (editing && tw > uw - 40) tx -= tw - (uw - 40);          /* видно кінець, де курсор */
    if (editing && sel_all && ilen) gfx_rect(tx, cy + 12, tw, 19, 0xBBD3FF);
    if (!ilen && !editing) ui_text(tx, base, "Адреса або пошук", 14, 0, 0x94A3B8);
    int ex = ui_text(tx, base, input, 14, 0, 0x1F2937);
    if (editing && ui_caret) gfx_rect(ex, cy + 12, 1, 19, 0x111111);

    int py = cy + BAR_H;
    gfx_clip(cx, py, view_w, view_h);
    gfx_rect(cx, py, view_w, view_h, view ? view->bg & 0xFFFFFF : 0xFFFFFF);
    if (view) { struct surf s = canvas(); view_paint(&s, view, cx, py - scroll, hover, sched_now()); }
    if (alert[0]) draw_alert(cx, py);
    gfx_clip(cx, cy, cw, ch);
    gfx_rect(cx + view_w, py, SB_W, view_h, 0xF1F4F9);
    if (max_scroll()) { int y, h; sb_geometry(&y, &h); ui_round(cx + view_w + 3, py + y + 2, SB_W - 6, h - 4, (SB_W - 6) / 2, sb_drag ? 0xFF64748B : 0xFFB6C0CF); }

    int sy = cy + ch - STAT_H;
    static char s[URL_MAX + 200];
    gfx_rect(cx, sy, cw, STAT_H, 0xF1F4F9);
    gfx_rect(cx, sy, cw, 1, 0xDCE2EC);
    s[0] = 0;
    if (loading()) {
        int st = prog.stage;
        ks_cat(s, st <= 1 ? "Шукаю сервер..." : st == 2 ? "З'єднуюсь..." : "Завантажую... ", sizeof s);
        if (st == 3) { ks_catu(s, prog.bytes / 1024, sizeof s); ks_cat(s, " КБ", sizeof s); }
    } else if (hover >= 0 && view && (uint32_t)hover < view->nl) ks_cat(s, view->lpool + view->links[hover], sizeof s);
    else if (busy) { ks_cat(s, "Завантажую стилі, скрипти й картинки... ", sizeof s); if (prog.stage == 3) { ks_catu(s, prog.bytes / 1024, sizeof s); ks_cat(s, " КБ", sizeof s); } }
    else {
        ks_cat(s, view && view->oom ? "Сторінку показано не повністю" : "Готово", sizeof s);
        if (!view || !ks_eq(view->title, "Помилка")) {          /* сторінка помилки - про (не)захищеність мовчимо */
            if (ks_ieqn(cur_url, "http:", 5)) ks_cat(s, ". З'єднання не захищене (HTTP)", sizeof s);
            else if (ks_ieqn(cur_url, "https:", 6)) ks_cat(s, ". З'єднання захищене (TLS)", sizeof s);
        }
        if (js_errors) { ks_cat(s, ". Помилок скриптів: ", sizeof s); ks_catu(s, (uint32_t)js_errors, sizeof s); ks_cat(s, " (див. about:log)", sizeof s); }
    }
    gfx_clip(cx, sy, cw - 20, STAT_H);
    ui_text(cx + 10, sy + 16, s, 13, 0, 0x64748B);
}

/* ================= миша і клавіатура ================= */
static int link_at(int x, int y) {                     /* координати вмісту вікна */
    if (!view || y < BAR_H || y >= BAR_H + view_h || x < 0 || x >= view_w) return -1;
    y += scroll - BAR_H;
    for (uint32_t i = view->n; i--;) {
        const struct ditem *q = &view->it[i];
        if (x < q->x || x >= q->x + q->w || y < q->y || y >= q->y + q->h || x < q->cx0 || x >= q->cx1 || y < q->cy0 || y >= q->cy1) continue;
        if (q->kind == IT_SHADOW || !q->alpha || q->nohit) continue;
        if (q->link >= 0) return q->link;
        if (q->kind != IT_BOX || q->bg >> 24) return -1;       /* непрозоре закриває те, що під ним */
    }
    return -1;
}
static void sb_move(int y) {
    int sy, h;
    sb_geometry(&sy, &h);
    int range = view_h - h, p = y - BAR_H - sb_off;
    if (range <= 0) return;
    if (p < 0) p = 0;
    if (p > range) p = range;
    scroll_to((int)((int64_t)p * max_scroll() / range));
}
void browser_press(int x, int y) {
    int cw = view_w + SB_W;
    if (alert[0]) { alert[0] = 0; return; }
    if (y < BAR_H) {
        if (x >= X_BACK && x < X_BACK + B_SIZE) back();
        else if (x >= X_LOAD && x < X_LOAD + B_SIZE) { if (loading() || busy) stop(); else request(cur_url); }
        else if (x >= X_HOME && x < X_HOME + B_SIZE) go("about:home");
        else if (x >= js_x(cw)) { js_on = !js_on; if (!loading()) request(cur_url); }
        else if (x >= eng_x(cw)) { engine = (engine + 1) % ENGINES; if (ks_eq(cur_url, "about:home") && !loading()) request(cur_url); }
        else if (x >= X_URL) { sel_all = !editing; editing = 1; }
        return;
    }
    editing = 0;
    if (y >= BAR_H + view_h || !view) return;
    if (x >= view_w) {
        int sy, h;
        sb_geometry(&sy, &h);
        int p = y - BAR_H;
        sb_off = p >= sy && p < sy + h ? p - sy : h / 2;
        sb_drag = 1;
        sb_move(y);
        return;
    }
    touched = 1;
    if (!loading()) push(EV_CLICK, x, y - BAR_H + scroll, "");
}
static int last_x, last_y;
int browser_cursor(void) {
    if (hover >= 0) return 1;
    return last_y < BAR_H && last_y >= 0 && last_x >= X_URL && last_x < eng_x(view_w + SB_W) - 8 ? 2 : 0;
}
int browser_link_at(int x, int y, char *o, uint32_t max) {
    int l = link_at(x, y); char *t = kmalloc(URL_MAX); int ok = 0;
    if (t && l >= 0 && (uint32_t)l < view->nl && !url_join(cur_url, view->lpool + view->links[l], t) && strlen(t) < max) { ks_cpy(o, t, max); ok = 1; }
    kfree(t);
    return ok;
}
void browser_action(int a, const char *link) {
    alert[0] = 0;
    switch (a) {
    case BA_BACK: back(); break;
    case BA_RELOAD: if (!loading()) request(cur_url); break;
    case BA_HOME: go("about:home"); break;
    case BA_LINK: go(link); break;
    case BA_COPYLINK: ks_cpy(ui_clip, link, sizeof ui_clip); break;
    case BA_COPYURL: ks_cpy(ui_clip, cur_url, sizeof ui_clip); break;
    case BA_PASTE: {
        uint32_t n = 0;
        for (const char *c = ui_clip; *c && *c != '\n' && n + 1 < URL_MAX; c++) if ((uint8_t)*c >= 32) input[n++] = *c;
        input[n] = 0; ilen = n;
        submit();
        break;
    }
    }
}
int browser_move(int x, int y, int down) {
    last_x = x; last_y = y;
    int s0 = scroll, h0 = hover, d0 = sb_drag;
    if (sb_drag) sb_move(y);                 /* і коли кнопку вже відпущено: врахувати останню позицію */
    if (!down) sb_drag = 0;
    hover = sb_drag || alert[0] ? -1 : link_at(x, y);
    if (!sb_drag && js_on && view && !loading() && x >= 0 && x < view_w && y >= BAR_H && y < BAR_H + view_h) push(EV_HOVER, x, y - BAR_H + scroll, "");
    return scroll != s0 || hover != h0 || sb_drag != d0;
}
void browser_wheel(int dz) { scroll_to(scroll + dz * 3 * LINE_H); }

void browser_key(uint8_t b) {
    static char part[8]; static int np = 0;
    if (alert[0]) { if (b == '\n' || b == 27 || b == ' ') alert[0] = 0; return; }
    if (b == GK_F5) { if (!loading()) request(cur_url); return; }
    if (b == GK_COPY) { ks_cpy(ui_clip, editing ? input : cur_url, sizeof ui_clip); return; }
    if (b == GK_PASTE) {                                /* в адресний рядок або в поле сторінки - ніби набрано з клавіатури */
        for (const char *c = ui_clip; *c && *c != '\n'; c++) if ((uint8_t)*c >= 32 && *c != 127) browser_key((uint8_t)*c);
        return;
    }
    if (!editing) {                                     /* сторінці: у поле вводу чи обробникам клавіш */
        static const char *const nm[] = { 0, "ArrowUp", "ArrowDown", "PageUp", "PageDown", "Home", "End" };
        const char *k = b >= GK_UP && b <= GK_END ? nm[b] : b == 0x08 ? "Backspace" : b == '\n' ? "Enter" : b == 27 ? "Escape" : 0;
        if (b == '\n' || b >= 32) touched = 1;
        if (k) push(EV_KEY, 0, 0, k);
        else if (b >= 32 && b != 127) {                 /* символ UTF-8 приходить по байтах */
            if ((b & 0xC0) != 0x80) np = 0;
            if (np < 6) part[np++] = (char)b;
            part[np] = 0;
            int need = (uint8_t)part[0] < 0x80 ? 1 : (uint8_t)part[0] < 0xE0 ? 2 : (uint8_t)part[0] < 0xF0 ? 3 : 4;
            if (np == need) push(EV_KEY, 0, 0, part);
        }
        if (page_edit && b != GK_PGUP && b != GK_PGDN) return;
    }
    if (b == GK_PGUP || b == GK_PGDN) { scroll_to(scroll + (b == GK_PGDN ? 1 : -1) * (view_h - 2 * LINE_H)); return; }
    if (b == GK_UP || b == GK_DOWN) { scroll_to(scroll + (b == GK_DOWN ? 2 : -2) * LINE_H); return; }
    if (b == GK_HOME) { scroll_to(0); return; }
    if (b == GK_END) { scroll_to(max_scroll()); return; }
    if (!editing) {
        if (b == ' ') scroll_to(scroll + view_h - 2 * LINE_H);
        else if (b == 0x08) back();
        return;
    }
    if (b == 27) { ks_cpy(input, cur_url, URL_MAX); ilen = (uint32_t)strlen(input); editing = 0; return; }
    if (b == '\n') { submit(); return; }
    if (b != 0x08 && (b < 32 || b == 127)) return;
    if (sel_all) { ilen = 0; input[0] = 0; sel_all = 0; if (b == 0x08) return; }
    if (b == 0x08) {
        if (ilen) { do { ilen--; } while (ilen && ((uint8_t)input[ilen] & 0xC0) == 0x80); }
    } else if (ilen + 4 < URL_MAX || ((b & 0xC0) == 0x80 && ilen + 1 < URL_MAX)) input[ilen++] = (char)b;
    input[ilen] = 0;
}
