/* Браузер: адресний рядок, посилання, історія, прокрутка. Сторінку завантажує і розбирає окрема задача
 * "browser", а вікно (задача gui) лише забирає готовий результат - тож стільниця не завмирає. */
#include "browser.h"
#include "gfx.h"
#include "html.h"
#include "http.h"
#include "net.h"
#include "tls.h"
#include "klib.h"
#include "mem.h"
#include "sched.h"

#define BAR_H BROWSER_BAR_H
#define STAT_H 20
#define SB_W 14
#define PAD 12
#define HIST 32
#define SEARCH "http://frogfind.com/?q="
#define READER "http://frogfind.com/read?a="

/* ---- обмін із задачею-завантажувачем (зміни - під irq_save) ---- */
static char req_url[URL_MAX];
static volatile uint32_t req_gen = 0, done_gen = 0;
static struct http_progress prog;
static struct page *ready;
static char ready_url[URL_MAX];
static int task_id = -1;

/* ---- стан вікна (лише задача gui) ---- */
static struct page *page;
static struct layout lay;
static int lay_w = -1, scroll = 0, view_w = 0, view_h = 0, hover = -1, sb_drag = 0, sb_off = 0;
static char cur_url[URL_MAX], input[URL_MAX];
static uint32_t ilen = 0;
static int editing = 0, sel_all = 0;
static char *hist[HIST];
static int nhist = 0;

/* ================= службові сторінки ================= */
#define SMALL 4096
static void cat_esc(char *o, const char *s) {          /* текст у HTML: екранувати спецсимволи */
    char c[2] = { 0, 0 };
    for (; *s; s++) {
        if (*s == '<') ks_cat(o, "&lt;", SMALL);
        else if (*s == '&') ks_cat(o, "&amp;", SMALL);
        else if (*s == '"') ks_cat(o, "&quot;", SMALL);
        else { c[0] = *s; ks_cat(o, c, SMALL); }
    }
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
static struct page *small_page(const char *html) { return html_parse((const uint8_t *)html, (uint32_t)strlen(html), "utf-8", 0); }

static struct page *home_page(char *o) {
    char ip[16];
    struct netif *n = net_active();
    ks_cpy(o, "<title>Початкова сторінка</title><h1>Браузер Freedom OS</h1><p>", SMALL);
    if (n) { ip_str(n->ip, ip); ks_cat(o, "Мережа: ", SMALL); ks_cat(o, n->name, SMALL); ks_cat(o, ", адреса ", SMALL); ks_cat(o, ip, SMALL); }
    else ks_cat(o, "<b>Мережі немає.</b> Відкрийте «Мережа» в меню.", SMALL);
    ks_cat(o, "<p>Введіть адресу сайту або слова для пошуку і натисніть Enter."
              "<h3>Спробуйте</h3><ul>"
              "<li><a href='https://example.com/'>example.com</a> - найпростіша сторінка"
              "<li><a href='http://info.cern.ch/'>info.cern.ch</a> - перший вебсайт у світі"
              "<li><a href='https://en.wikipedia.org/wiki/Operating_system'>Wikipedia: Operating system</a>"
              "<li><a href='http://frogfind.com/'>frogfind.com</a> - пошук для старих браузерів"
              "</ul><h3>Що вміє прототип</h3><ul>"
              "<li>текст, заголовки, списки, посилання, UTF-8 і windows-1251"
              "<li>http:// і https:// (TLS 1.2, ECDHE+AES-GCM; корінь довіри - невеликий вбудований список)"
              "<li>картинок, стилів, форм і JavaScript поки немає"
              "</ul><p>Деякі сайти (особливо за великими CDN) можуть відмовляти в з'єднанні - цей браузер ще не "
              "вміє в усе, що вміють справжні. Пошукові запити йдуть на сторонній сервіс FrogFind.", SMALL);
    return small_page(o);
}
static struct page *error_page(char *o, int e, const char *url) {
    ks_cpy(o, "<title>Помилка</title><h1>Не вдалося відкрити сторінку</h1><p>", SMALL);
    ks_cat(o, err_uk(e), SMALL); ks_cat(o, "<p>", SMALL); cat_esc(o, url);
    if (e == TLS_EUNTRUSTED || e == TLS_ECERT || e == TLS_EHOSTNAME) {
        ks_cat(o, "<p><a href='" READER, SMALL); cat_query(o, url, SMALL);
        ks_cat(o, "'>Спробувати відкрити текстову версію через FrogFind</a><p>Увага: FrogFind - сторонній сервіс, "
                  "він побачить цю адресу і вміст сторінки. Через нього з'єднання з реальним сайтом уже не захищене цим браузером.", SMALL);
    }
    return small_page(o);
}

/* ================= задача-завантажувач ================= */
static struct page *load(const char *url, char *final) {
    static struct http_resp r;
    struct page *p;
    char *o = kmalloc(SMALL);
    ks_cpy(final, url, URL_MAX);
    if (!o) return 0;
    if (ks_ieqn(url, "about:", 6)) p = home_page(o);
    else {
        int e = http_get(url, &r, &prog);
        ks_cpy(final, r.url, URL_MAX);
        if (e) p = error_page(o, e, r.url);
        else {
            int html = !r.type[0] || ks_ieqn(r.type, "text/html", 9) || ks_ieqn(r.type, "application/xhtml", 17);
            if (!r.len) {
                ks_cpy(o, "<title>Порожня відповідь</title><h1>Порожня відповідь</h1><p>Код ", SMALL);
                ks_catu(o, (uint32_t)r.status, SMALL); ks_cat(o, " ", SMALL); cat_esc(o, r.reason);
                p = small_page(o);
            } else if (html || ks_ieqn(r.type, "text/", 5) || ks_ieqn(r.type, "application/json", 16)) p = html_parse(r.body, r.len, r.charset, !html);
            else {
                ks_cpy(o, "<title>Файл</title><h1>Цей файл показати не можна</h1><p>Тип: ", SMALL);
                cat_esc(o, r.type); ks_cat(o, "<p>Зберегти його можна в терміналі: get адреса ім'я", SMALL);
                p = small_page(o);
            }
            if (p && r.truncated) p->oom = 1;
            http_free(&r);
        }
    }
    kfree(o);
    return p;
}
static void loader(void *arg) {
    static char url[URL_MAX], final[URL_MAX];
    uint32_t gen = done_gen;
    (void)arg;
    for (;;) {
        if (gen == req_gen) { task_sleep(3); continue; }
        uint32_t f = irq_save();
        gen = req_gen;
        memcpy(url, req_url, URL_MAX);
        prog.abort = 0; prog.stage = 0; prog.bytes = 0;
        irq_restore(f);
        struct page *p = load(url, final), *drop = p;
        f = irq_save();
        if (gen == req_gen) { drop = ready; ready = p; memcpy(ready_url, final, URL_MAX); done_gen = gen; }     /* інакше вже просять іншу */
        irq_restore(f);
        page_free(drop);
    }
}

/* ================= навігація ================= */
static int loading(void) { return done_gen != req_gen; }
static void request(const char *url) {
    uint32_t f = irq_save();
    ks_cpy(req_url, url, URL_MAX);
    req_gen++; prog.abort = 1;
    irq_restore(f);
    ks_cpy(input, url, URL_MAX); ilen = (uint32_t)strlen(input);
    editing = 0;
}
static void stop(void) {
    uint32_t f = irq_save();
    if (loading()) { prog.abort = 1; req_gen++; done_gen = req_gen; }     /* результат уже не потрібен */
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
static void follow(int link) {
    static char u[URL_MAX];
    const char *ref = page->lpool + page->links[link];
    if (ref[0] == '#') { if (!ref[1] || ks_eq(ref, "#top")) scroll = 0; return; }     /* якорі в межах сторінки ще не вміємо */
    if (!url_join(cur_url, ref, u)) go(u);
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
        task_id = task_create("browser", loader, 0);
        if (task_id < 0) return -1;
    }
    if (!page && !loading()) { cur_url[0] = 0; request("about:home"); }
    editing = 1; sel_all = 1;
    return 0;
}
const char *browser_title(void) { return page && page->title[0] ? page->title : 0; }

static int max_scroll(void) { int m = lay.height + 2 * PAD - view_h; return m > 0 ? m : 0; }
static void scroll_to(int y) { int m = max_scroll(); scroll = y > m ? m : y; if (scroll < 0) scroll = 0; }

int browser_tick(void) {
    static uint32_t last_bytes, last_stage;
    static int last_loading;
    int dirty = loading() != last_loading;
    if (ready) {
        uint32_t f = irq_save();
        struct page *old = page;
        page = ready; ready = 0;
        memcpy(cur_url, ready_url, URL_MAX);
        irq_restore(f);
        page_free(old);
        lay_w = -1; scroll = 0; hover = -1;
        if (!editing || sel_all) { ks_cpy(input, ks_eq(cur_url, "about:home") ? "" : cur_url, URL_MAX); ilen = (uint32_t)strlen(input); }
        dirty = 1;
    }
    if (loading() && (prog.bytes != last_bytes || (uint32_t)prog.stage != last_stage)) dirty = 1;
    last_bytes = prog.bytes; last_stage = (uint32_t)prog.stage; last_loading = loading();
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

static void text_part(int x, int y, const char *s, uint32_t n, uint32_t c, int size, int bold) {
    char b[128];
    while (n) {
        uint32_t k = n < sizeof b - 1 ? n : sizeof b - 1;
        while (k < n && k > 1 && ((uint8_t)s[k] & 0xC0) == 0x80) k--;      /* не різати символ UTF-8 */
        memcpy(b, s, k); b[k] = 0;
        if (size > 1) { gfx_text_scaled(x, y, b, c, size); x += gfx_text_w(b) * size; }
        else { if (bold) gfx_text(x + 1, y, b, c, -1); x = gfx_text(x, y, b, c, -1); }
        s += k; n -= k;
    }
}

static void draw_page(int cx, int cy) {
    uint32_t lo = 0, hi = lay.n;
    int top = scroll - PAD;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (lay.f[m].y + 2 * LINE_H <= top) lo = m + 1; else hi = m; }
    for (uint32_t i = lo; i < lay.n; i++) {
        const struct frag *q = &lay.f[i];
        const struct hrun *r = &page->runs[q->run];
        int y = cy + q->y - top, x = cx + PAD + q->x;
        if (q->y - top >= view_h) break;
        if (r->flags & HF_RULE) { gfx_rect(x, y + LINE_H / 2, q->w, 1, 0xAAAAAA); continue; }
        uint32_t c = r->link >= 0 ? (r->link == hover ? 0xC2410C : 0x1A4FBF) : (r->flags & HF_DIM) ? 0x6B7280 : 0x111111;
        if (r->flags & HF_PRE) gfx_rect(x - 2, y, q->w + 4, LINE_H, 0xF0F0F0);
        text_part(x, y, page->text + q->off, q->len, c, r->size, r->flags & HF_BOLD);
        if (r->link >= 0) gfx_rect(x, y + 16 * r->size - 1, q->w, 1, c);
    }
}
static void sb_geometry(int *y, int *h) {              /* повзунок відносно верху сторінки */
    int total = lay.height + 2 * PAD;
    *h = total > view_h ? view_h * view_h / total : view_h;
    if (*h < 24) *h = 24;
    if (*h > view_h) *h = view_h;
    int m = max_scroll();
    *y = m ? (int)((uint32_t)(view_h - *h) * (uint32_t)(scroll >> 4) / (uint32_t)((m >> 4) + 1)) : 0;
}

void browser_draw(int cx, int cy, int cw, int ch) {
    view_w = cw - SB_W; view_h = ch - BAR_H - STAT_H;
    if (view_h < 16) view_h = 16;
    gfx_rect(cx, cy, cw, BAR_H, 0xDDDDDD);
    btn(cx + X_BACK, cy + 5, 62, "Назад", nhist > 0);
    btn(cx + X_LOAD, cy + 5, 86, loading() ? "Стоп" : "Оновити", 1);
    btn(cx + X_HOME, cy + 5, 68, "Додому", 1);
    btn(cx + go_x(cw), cy + 5, 74, "Перейти", 1);

    int ux = cx + X_URL, uw = go_x(cw) - X_URL - 6;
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
    gfx_rect(cx, py, view_w, view_h, 0xFFFFFF);
    if (page) {
        if (lay_w != view_w) { page_layout(page, view_w - 2 * PAD, &lay); lay_w = view_w; }
        scroll_to(scroll);
        draw_page(cx, py);
    }
    gfx_clip(cx, cy, cw, ch);
    gfx_rect(cx + view_w, py, SB_W, view_h, 0xE5E7EB);
    if (page && max_scroll()) { int y, h; sb_geometry(&y, &h); gfx_rect(cx + view_w + 2, py + y, SB_W - 4, h, sb_drag ? 0x3A86FF : 0x9AA3B5); }

    int sy = cy + ch - STAT_H;
    char s[160];
    gfx_rect(cx, sy, cw, STAT_H, 0xE9E9E9);
    s[0] = 0;
    if (loading()) {
        int st = prog.stage;
        ks_cat(s, st <= 1 ? "Шукаю сервер..." : st == 2 ? "З'єднуюсь..." : "Завантажую... ", sizeof s);
        if (st == 3) { ks_catu(s, prog.bytes / 1024, sizeof s); ks_cat(s, " КБ", sizeof s); }
    } else if (hover >= 0 && page) ks_cat(s, page->lpool + page->links[hover], sizeof s);
    else if (page && page->oom) ks_cat(s, "Сторінку показано не повністю", sizeof s);
    else if (page && ks_eq(page->title, "Помилка")) ks_cat(s, "Готово", sizeof s);    /* сторінка помилки - про (не)захищеність мовчимо */
    else if (ks_ieqn(cur_url, "http:", 5)) ks_cat(s, "Готово. З'єднання не захищене (HTTP)", sizeof s);
    else if (ks_ieqn(cur_url, "https:", 6)) ks_cat(s, "Готово. З'єднання захищене (TLS)", sizeof s);
    else ks_cat(s, "Готово", sizeof s);
    gfx_clip(cx, sy, cw - 20, STAT_H);
    gfx_text(cx + 8, sy + 2, s, 0x444444, -1);
}

/* ================= миша і клавіатура ================= */
static int link_at(int x, int y) {                     /* координати вмісту вікна */
    if (!page || y < BAR_H || y >= BAR_H + view_h || x >= view_w) return -1;
    if (lay_w != view_w) return -1;                    /* нову сторінку ще не малювали: розкладка від старої */
    int py = y - BAR_H + scroll - PAD, px = x - PAD;
    for (uint32_t i = 0; i < lay.n && lay.f[i].y <= py; i++) {
        const struct frag *q = &lay.f[i];
        const struct hrun *r = &page->runs[q->run];
        if (r->link >= 0 && py < q->y + LINE_H * r->size && px >= q->x && px < q->x + q->w) return r->link;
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
    scroll_to((int)((uint32_t)p * (uint32_t)((max_scroll() >> 4) + 1) / (uint32_t)range) << 4);
}
void browser_press(int x, int y) {
    int cw = view_w + SB_W;
    if (y < BAR_H) {
        if (x >= X_BACK && x < X_BACK + 62) back();
        else if (x >= X_LOAD && x < X_LOAD + 86) { if (loading()) stop(); else request(cur_url); }
        else if (x >= X_HOME && x < X_HOME + 68) go("about:home");
        else if (x >= go_x(cw)) submit();
        else if (x >= X_URL) { sel_all = !editing; editing = 1; }
        return;
    }
    editing = 0;
    if (y >= BAR_H + view_h || !page) return;
    if (x >= view_w) {
        int sy, h;
        sb_geometry(&sy, &h);
        int p = y - BAR_H;
        sb_off = p >= sy && p < sy + h ? p - sy : h / 2;
        sb_drag = 1;
        sb_move(y);
        return;
    }
    int l = link_at(x, y);
    if (l >= 0) follow(l);
}
int browser_move(int x, int y, int down) {
    int s0 = scroll, h0 = hover, d0 = sb_drag;
    if (sb_drag) sb_move(y);                 /* і коли кнопку вже відпущено: врахувати останню позицію */
    if (!down) sb_drag = 0;
    hover = sb_drag ? -1 : link_at(x, y);
    return scroll != s0 || hover != h0 || sb_drag != d0;
}
void browser_wheel(int dz) { scroll_to(scroll + dz * 3 * LINE_H); }

void browser_key(uint8_t b) {
    if (b == GK_F5) { if (!loading()) request(cur_url); return; }
    if (b == GK_PGUP || b == GK_PGDN) { scroll_to(scroll + (b == GK_PGDN ? 1 : -1) * (view_h - 2 * LINE_H)); return; }
    if (b == GK_UP || b == GK_DOWN) { scroll_to(scroll + (b == GK_DOWN ? 2 : -2) * LINE_H); return; }
    if (b == GK_HOME) { scroll = 0; return; }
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
