/* Вікно браузера: адресний рядок, історія, прокрутка, малювання. Саму сторінку (мережа, розбір, стилі, скрипти,
 * розкладка) веде окрема задача "browser" через page.c. Дві задачі обмінюються лише готовими кадрами (struct view),
 * чергою подій і кількома прапорцями, тож стільниця не завмирає, що б сторінка не робила. */
#include "browser.h"
#include "gfx.h"
#include "page.h"
#include "html.h"
#include "http.h"
#include "net.h"
#include "tls.h"
#include "rtc.h"
#include "klib.h"
#include "mem.h"
#include "sched.h"

#define BAR_H BROWSER_BAR_H
#define STAT_H 20
#define SB_W 14
#define HIST 32
#define SEARCH "http://frogfind.com/?q="
#define READER "http://frogfind.com/read?a="
#define STACK (2u * 1024 * 1024)         /* розкладка й скрипти рекурсивні */
#define STACK_LAYOUT (900u * 1024)       /* стільки лишаємо розкладці під скриптом, що її викликав */
#define SCRIPT_TICKS 1000                /* скільки один скрипт може працювати, не віддаючи керування (10 с) */

/* ---- обмін між задачами (зміни - під irq_save) ---- */
static char req_url[URL_MAX];
static volatile uint32_t req_gen = 0, done_gen = 0;
static struct http_progress prog;
static struct view *ready;                /* новий кадр для вікна */
static char ready_url[URL_MAX];
static volatile int ready_fresh, busy, halt, page_edit, js_on = 1, js_errors;     /* ready_fresh: кадр уже нової сторінки */
static volatile int want_w = 792, want_h = 540, cur_scroll;
static volatile int ask, ask_y;           /* команда сторінки вікну (WC_*); одна за раз */
static char ask_arg[URL_MAX];
static int task_id = -1;
enum { EV_CLICK, EV_HOVER, EV_KEY, EV_SCROLL };
static struct { int kind, x, y; char key[12]; } evq[32];
static volatile uint32_t ev_w = 0, ev_r = 0;

/* ---- стан вікна (лише задача gui) ---- */
static struct view *view;
static int scroll = 0, view_w = 0, view_h = 0, hover = -1, sb_drag = 0, sb_off = 0;
static char cur_url[URL_MAX], input[URL_MAX], alert[400];
static uint32_t ilen = 0;
static int editing = 0, sel_all = 0;
static char *hist[HIST];
static int nhist = 0;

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
#define PAGE_CSS "<style>body{margin:24px 32px;color:#1f2937}h1{color:#2d6cdf;margin:0 0 12px}h3{margin:18px 0 6px}ul{margin:0;padding-left:24px}li{margin:3px 0}.n{color:#6b7280}pre{background:#f3f4f6;padding:8px;white-space:pre-wrap}</style>"

static void home_page(char *o) {
    char ip[16];
    struct netif *n = net_active();
    ks_cpy(o, "<title>Початкова сторінка</title>" PAGE_CSS "<h1>Браузер Freedom OS</h1><p>", SMALL);
    if (n) { ip_str(n->ip, ip); ks_cat(o, "Мережа: ", SMALL); ks_cat(o, n->name, SMALL); ks_cat(o, ", адреса ", SMALL); ks_cat(o, ip, SMALL); }
    else ks_cat(o, "<b>Мережі немає.</b> Відкрийте «Мережа» в меню.", SMALL);
    ks_cat(o, "<p>Введіть адресу сайту або слова для пошуку і натисніть Enter."
              "<h3>Спробуйте</h3><ul>"
              "<li><a href='https://example.com/'>example.com</a> - найпростіша сторінка"
              "<li><a href='http://info.cern.ch/'>info.cern.ch</a> - перший вебсайт у світі"
              "<li><a href='https://www.debian.org/'>debian.org</a> - стилі й картинки"
              "<li><a href='http://frogfind.com/'>frogfind.com</a> - пошук для старих браузерів"
              "</ul><h3>Що вміє</h3><ul>"
              "<li>HTML і CSS: кольори, рамки, float, flex, grid, таблиці, медіазапити"
              "<li>картинки PNG, JPEG, GIF (з анімацією) і BMP"
              "<li>JavaScript: зміна сторінки, події, таймери, fetch; вимикається кнопкою JS"
              "<li>форми, що надсилаються методом GET; http:// і https:// (TLS 1.2)"
              "</ul><p class=n>Відео, звуку, SVG, WebP, cookies та веб-шрифтів немає, тому складні сайти виглядатимуть спрощено. "
              "Помилки скриптів сторінки - на <a href='about:log'>about:log</a>. Пошукові запити йдуть на сторонній сервіс FrogFind.", SMALL);
}
static void error_page(char *o, int e, const char *url) {
    ks_cpy(o, "<title>Помилка</title>" PAGE_CSS "<h1>Не вдалося відкрити сторінку</h1><p>", SMALL);
    ks_cat(o, err_uk(e), SMALL); ks_cat(o, "<p class=n>", SMALL); cat_esc(o, url);
    if (e == TLS_EUNTRUSTED || e == TLS_ECERT || e == TLS_EHOSTNAME) {
        ks_cat(o, "<p><a href='" READER, SMALL); cat_query(o, url, SMALL);
        ks_cat(o, "'>Спробувати відкрити текстову версію через FrogFind</a><p>Увага: FrogFind - сторонній сервіс, "
                  "він побачить цю адресу і вміст сторінки. Через нього з'єднання з реальним сайтом уже не захищене цим браузером.", SMALL);
    }
}

/* ================= задача сторінки ================= */
static struct web *web;
static uint32_t gen, t0;                                /* яку сторінку ведемо; коли почалась поточна дія */
static char plog[8192];                                 /* журнал скриптів сторінки (about:log) */

static int h_stop(void *u) { (void)u; return gen != req_gen || sched_now() - t0 > SCRIPT_TICKS; }
static uint32_t h_ms(void *u) { (void)u; return sched_now() * 10; }
static uint32_t h_unix(void *u) { (void)u; return rtc_now_unix(); }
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
static int h_get(void *u, const char *url, struct http_resp *r) {
    (void)u;
    if (gen != req_gen || halt) return NET_EABORT;
    int e = http_get(url, r, &prog);
    t0 = sched_now();                                   /* час мережі скрипту не рахуємо */
    return e;
}
static const struct web_host host = { 0, h_get, h_stop, h_ms, h_unix, h_log, http_strerror, h_scroll };

static void publish(struct view *v, int fresh, const char *url) {
    uint32_t f = irq_save();
    struct view *old = ready;
    if (gen != req_gen) { old = v; v = 0; }             /* вже просять іншу сторінку */
    else { ready = v; if (fresh) { ready_fresh = 1; ks_cpy(ready_url, url, URL_MAX); done_gen = gen; } }
    irq_restore(f);
    view_free(old);
}
static struct web *load(const char *url) {              /* завантажити адресу (або скласти службову сторінку) */
    static struct http_resp r;
    struct web *w = 0;
    char *o = kmalloc(SMALL);
    if (!o) return 0;
    int own = 1, js = js_on;
    o[0] = 0;
    memset(&r, 0, sizeof r);
    ks_cpy(r.url, url, URL_MAX);
    if (ks_eq(url, "about:log")) {
        ks_cpy(o, "<title>Журнал скриптів</title>" PAGE_CSS "<h1>Журнал скриптів попередньої сторінки</h1><p class=n>! - помилка, ? - попередження<pre>", SMALL);
        cat_esc(o, plog[0] ? plog : "порожньо");
    } else if (ks_ieqn(url, "about:", 6)) home_page(o);
    else {
        plog[0] = 0;
        int e = http_get(url, &r, &prog);
        if (e) error_page(o, e, r.url);
        else {
            int html = !r.type[0] || ks_ieqn(r.type, "text/html", 9) || ks_ieqn(r.type, "application/xhtml", 17), img = ks_ieqn(r.type, "image/", 6);
            if (!r.len) {
                ks_cpy(o, "<title>Порожня відповідь</title>" PAGE_CSS "<h1>Порожня відповідь</h1><p>Код ", SMALL);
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
                ks_cpy(o, "<title>Файл</title>" PAGE_CSS "<h1>Цей файл показати не можна</h1><p>Тип: ", SMALL);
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
static void events(void) {
    while (ev_r != ev_w && gen == req_gen) {
        uint32_t i = ev_r % 32;
        int k = evq[i].kind, x = evq[i].x, y = evq[i].y; char key[12];
        memcpy(key, evq[i].key, sizeof key);
        ev_r++;
        t0 = sched_now();
        if (k == EV_CLICK) web_click(web, x, y);
        else if (k == EV_HOVER) web_hover(web, x, y);
        else if (k == EV_KEY) web_key(web, key);
        else web_event(web, "scroll");
    }
}
static void commands(void) {                            /* передати вікну, чого хоче сторінка */
    static char a[URL_MAX];
    int y;
    while (!ask) {
        int k = web_command(web, a, sizeof a, &y);
        if (!k) return;
        uint32_t f = irq_save();
        memcpy(ask_arg, a, sizeof a); ask_y = y; ask = k;
        irq_restore(f);
    }
}
static void loader(void *arg) {
    static char url[URL_MAX];
    int more = 0, wait = -1;
    uint32_t drawn = 0, next = 0, cost = 0;            /* cost - скільки тривала остання розкладка */
    (void)arg;
    gen = done_gen;
    for (;;) {
        if (gen != req_gen) {                           /* нова адреса */
            uint32_t f = irq_save();
            gen = req_gen;
            memcpy(url, req_url, URL_MAX);
            prog.abort = 0; prog.stage = 0; prog.bytes = 0; prog.keep = 1; halt = 0; js_errors = 0;
            irq_restore(f);
            web_close(web);
            web = load(url);
            f = irq_save(); ev_r = ev_w; page_edit = 0; ask = 0; irq_restore(f);
            if (gen != req_gen) continue;
            if (!web) { publish(0, 1, url); busy = 0; continue; }
            more = busy = 1; wait = 0; drawn = 0; next = sched_now();
        }
        if (!web) { task_sleep(5); continue; }
        web_resize(web, want_w, want_h);
        events();
        t0 = sched_now();
        if (wait >= 0 && (int32_t)(sched_now() - next) >= 0) { wait = web_timers(web); next = sched_now() + (uint32_t)(wait > 0 ? (wait + 9) / 10 : 1); }
        commands();
        t0 = sched_now();
        if (!halt) more = web_step(web); else more = 0;
        if (more && wait < 0) wait = 0;                 /* скрипт міг завести таймер */
        busy = more;
        /* Поки сторінка вантажиться, показуємо проміжний стан не частіше ніж 4 рази на секунду, далі - одразу */
        if (gen == req_gen && (!more || sched_now() - drawn > 25 + cost * 4)) {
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
    if (kind == EV_HOVER && ev_w != ev_r && evq[(ev_w - 1) % 32].kind == EV_HOVER) ev_w--;      /* рухи миші зливаємо в один */
    if (ev_w - ev_r < 32) {
        uint32_t i = ev_w % 32;
        evq[i].kind = kind; evq[i].x = x; evq[i].y = y; ks_cpy(evq[i].key, key, sizeof evq[i].key);
        ev_w++;
    }
    irq_restore(f);
    if (task_id > 0) sched_wake(task_id, 0);
}
static void request(const char *url) {
    uint32_t f = irq_save();
    ks_cpy(req_url, url, URL_MAX);
    req_gen++; prog.abort = 1;
    irq_restore(f);
    ks_cpy(input, url, URL_MAX); ilen = (uint32_t)strlen(input);
    editing = 0; alert[0] = 0;
}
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
    if (space || !dot) { ks_cpy(u, SEARCH, URL_MAX); cat_query(u, s, URL_MAX); }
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
            scroll = cur_scroll = 0;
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
        if (k == WC_NAV) go(a);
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
static void btn(int x, int y, int w, const char *t, int on) {
    gfx_rect(x, y, w, 24, on ? 0x3D5A80 : 0x9AA3B5);
    gfx_text(x + (w - gfx_text_w(t)) / 2, y + 4, t, 0xFFFFFF, -1);
}
#define X_BACK 6
#define X_LOAD 74
#define X_HOME 166
#define X_URL  240
static int go_x(int cw) { return cw - 80; }
static int js_x(int cw) { return cw - 116; }

static void text_part(int x, int y, const char *s, uint32_t n, uint32_t c, int size, int bold) {
    char b[128];
    while (n) {
        uint32_t k = n < sizeof b - 1 ? n : sizeof b - 1;
        while (k < n && k > 1 && ((uint8_t)s[k] & 0xC0) == 0x80) k--;      /* не різати символ UTF-8 */
        memcpy(b, s, k); b[k] = 0;
        if (size > 1) { gfx_text_scaled(x, y, b, c, size); if (bold) gfx_text_scaled(x + 1, y, b, c, size); x += gfx_text_w(b) * size; }
        else { if (bold) gfx_text(x + 1, y, b, c, -1); x = gfx_text(x, y, b, c, -1); }
        s += k; n -= k;
    }
}
static int imax(int a, int b) { return a > b ? a : b; }
static int imin(int a, int b) { return a < b ? a : b; }

static void draw_page(int cx, int cy) {
    int oy = cy - scroll, x1 = cx + view_w, y1 = cy + view_h, cl = 0;
    uint32_t now = sched_now();
    for (uint32_t i = 0; i < view->n; i++) {
        const struct ditem *q = &view->it[i];
        int x = cx + q->x, y = oy + q->y;
        if (y >= y1 || y + q->h + 4 <= cy || x >= x1 || x + q->w + 4 <= cx) continue;
        if (q->cx0 > -1000000) {                          /* overflow: hidden */
            int a = imax(cx, cx + q->cx0), b = imax(cy, oy + q->cy0), c = imin(x1, cx + q->cx1), d = imin(y1, oy + q->cy1);
            if (a >= c || b >= d) continue;
            gfx_clip(a, b, c - a, d - b); cl = 1;
        } else if (cl) { gfx_clip(cx, cy, view_w, view_h); cl = 0; }
        if (q->kind == IT_BOX) {
            if (q->bg >> 24) gfx_fill(x, y, q->w, q->h, q->bg);
            const uint8_t *w = q->u.b.w; const uint32_t *c = q->u.b.c;
            if (w[0]) gfx_fill(x, y, q->w, w[0], c[0]);
            if (w[2]) gfx_fill(x, y + q->h - w[2], q->w, w[2], c[2]);
            if (w[3]) gfx_fill(x, y + w[0], w[3], q->h - w[0] - w[2], c[3]);
            if (w[1]) gfx_fill(x + q->w - w[1], y + w[0], w[1], q->h - w[0] - w[2], c[1]);
        } else if (q->kind == IT_TEXT) {
            if (q->bg >> 24) gfx_fill(x - 1, y - 1, q->w + 2, q->h + 2, q->bg);
            if (!(q->color >> 24)) continue;
            uint32_t c = (q->link >= 0 && q->link == hover ? 0xC2410C : q->color) & 0xFFFFFF;
            text_part(x, y, view->text + q->u.t.off, q->u.t.len, c, q->scale, q->bold);
            if (q->deco & 1) gfx_rect(x, y + 16 * q->scale - 1, q->w, 1, c);
            if (q->deco & 2) gfx_rect(x, y + 8 * q->scale, q->w, q->scale, c);
        } else if (q->kind == IT_IMG) { const struct bitmap *b = anim_at(q->u.i.a, now); gfx_blit(x, y, b->w, b->h, b->px); }
        else {                                            /* фонова картинка: повторити в межах елемента */
            const struct bitmap *b = anim_at(q->u.i.a, now);
            int a = imax(cx, x), t = imax(cy, y), c = imin(x1, x + q->w), d = imin(y1, y + q->h), sx = x + q->u.i.ox, sy = y + q->u.i.oy;
            if (q->cx0 > -1000000) { a = imax(a, cx + q->cx0); t = imax(t, oy + q->cy0); c = imin(c, cx + q->cx1); d = imin(d, oy + q->cy1); }
            if (a >= c || t >= d) continue;
            gfx_clip(a, t, c - a, d - t); cl = 1;
            if (q->u.i.rx) { while (sx > a) sx -= b->w; while (sx + b->w <= a) sx += b->w; }
            if (q->u.i.ry) { while (sy > t) sy -= b->h; while (sy + b->h <= t) sy += b->h; }
            for (int yy = sy; yy < d; yy += b->h) { for (int xx = sx; xx < c; xx += b->w) { gfx_blit(xx, yy, b->w, b->h, b->px); if (!q->u.i.rx) break; } if (!q->u.i.ry) break; }
        }
    }
}
static void sb_geometry(int *y, int *h) {              /* повзунок відносно верху сторінки */
    int total = view ? view->h : 0;
    *h = total > view_h ? (int)((int64_t)view_h * view_h / total) : view_h;
    if (*h < 24) *h = 24;
    if (*h > view_h) *h = view_h;
    int m = max_scroll();
    *y = m ? (int)((int64_t)(view_h - *h) * scroll / m) : 0;
}
static void draw_alert(int cx, int cy) {               /* повідомлення alert() */
    int w = imin(view_w - 40, 440), cols = (w - 32) / 8, x = cx + (view_w - w) / 2, y = cy + 40, rows = 0;
    const char *s = alert;
    char line[128]; int k = 0, c = 0;
    if (cols > 60) cols = 60;
    for (const char *p = alert; *p; p++) { if ((*p & 0xC0) != 0x80) c++; if (*p == '\n' || c >= cols) { rows++; c = 0; } }
    rows = imin(rows + 1, 14);
    gfx_rect(x + 4, y + 4, w, rows * 18 + 70, 0x9CA3AF);
    gfx_rect(x, y, w, rows * 18 + 70, 0xFFFFFF); gfx_frame(x, y, w, rows * 18 + 70, 0x3D5A80);
    y += 14; c = 0;
    for (int r = 0; r < rows;) {
        if (!*s || *s == '\n' || (c >= cols && (*s & 0xC0) != 0x80) || k + 1 >= (int)sizeof line) { line[k] = 0; gfx_text(x + 16, y, line, 0x111111, -1); y += 18; r++; k = c = 0; if (!*s) break; if (*s == '\n') s++; continue; }
        if ((*s & 0xC0) != 0x80) c++;
        line[k++] = *s++;
    }
    btn(x + w / 2 - 30, y + 14, 60, "OK", 1);
}

void browser_draw(int cx, int cy, int cw, int ch) {
    view_w = cw - SB_W; view_h = ch - BAR_H - STAT_H;
    if (view_h < 16) view_h = 16;
    want_w = view_w; want_h = view_h;
    gfx_rect(cx, cy, cw, BAR_H, 0xDDDDDD);
    btn(cx + X_BACK, cy + 5, 62, "Назад", nhist > 0);
    btn(cx + X_LOAD, cy + 5, 86, loading() || busy ? "Стоп" : "Оновити", 1);
    btn(cx + X_HOME, cy + 5, 68, "Додому", 1);
    btn(cx + js_x(cw), cy + 5, 30, "JS", js_on);
    btn(cx + go_x(cw), cy + 5, 74, "Перейти", 1);

    int ux = cx + X_URL, uw = js_x(cw) - X_URL - 6;
    gfx_rect(ux, cy + 5, uw, 24, 0xFFFFFF);
    gfx_frame(ux, cy + 5, uw, 24, editing ? 0x3A86FF : 0x888888);
    gfx_clip(ux + 2, cy + 5, uw - 4, 24);
    int tw = gfx_text_w(input), tx = ux + 6;
    if (editing && tw > uw - 24) tx -= tw - (uw - 24);          /* видно кінець, де курсор */
    if (editing && sel_all && ilen) gfx_rect(tx, cy + 8, tw, 18, 0xBBD3FF);
    if (!ilen && !editing) gfx_text(tx, cy + 9, "Адреса або пошук", 0x999999, -1);
    int ex = gfx_text(tx, cy + 9, input, 0x111111, -1);
    if (editing && ((sched_now() / 50) & 1)) gfx_rect(ex, cy + 9, 2, 16, 0x111111);

    int py = cy + BAR_H;
    gfx_clip(cx, py, view_w, view_h);
    gfx_rect(cx, py, view_w, view_h, view ? view->bg & 0xFFFFFF : 0xFFFFFF);
    if (view) draw_page(cx, py);
    gfx_clip(cx, py, view_w, view_h);
    if (alert[0]) draw_alert(cx, py);
    gfx_clip(cx, cy, cw, ch);
    gfx_rect(cx + view_w, py, SB_W, view_h, 0xE5E7EB);
    if (max_scroll()) { int y, h; sb_geometry(&y, &h); gfx_rect(cx + view_w + 2, py + y, SB_W - 4, h, sb_drag ? 0x3A86FF : 0x9AA3B5); }

    int sy = cy + ch - STAT_H;
    char s[200];
    gfx_rect(cx, sy, cw, STAT_H, 0xE9E9E9);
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
    gfx_text(cx + 8, sy + 2, s, 0x444444, -1);
}

/* ================= миша і клавіатура ================= */
static int link_at(int x, int y) {                     /* координати вмісту вікна */
    if (!view || y < BAR_H || y >= BAR_H + view_h || x < 0 || x >= view_w) return -1;
    y += scroll - BAR_H;
    for (uint32_t i = view->n; i--;) {
        const struct ditem *q = &view->it[i];
        if (x < q->x || x >= q->x + q->w || y < q->y || y >= q->y + q->h || x < q->cx0 || x >= q->cx1 || y < q->cy0 || y >= q->cy1) continue;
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
        if (x >= X_BACK && x < X_BACK + 62) back();
        else if (x >= X_LOAD && x < X_LOAD + 86) { if (loading() || busy) stop(); else request(cur_url); }
        else if (x >= X_HOME && x < X_HOME + 68) go("about:home");
        else if (x >= go_x(cw)) submit();
        else if (x >= js_x(cw)) { js_on = !js_on; if (!loading()) request(cur_url); }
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
    if (!loading()) push(EV_CLICK, x, y - BAR_H + scroll, "");
}
int browser_move(int x, int y, int down) {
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
    if (!editing) {                                     /* сторінці: у поле вводу чи обробникам клавіш */
        static const char *const nm[] = { 0, "ArrowUp", "ArrowDown", "PageUp", "PageDown", "Home", "End" };
        const char *k = b >= GK_UP && b <= GK_END ? nm[b] : b == 0x08 ? "Backspace" : b == '\n' ? "Enter" : b == 27 ? "Escape" : 0;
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
