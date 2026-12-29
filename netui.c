/* Вікно "Мережа": стан кабельного з'єднання, вибір мережі Wi-Fi і введення пароля. */
#include "browser.h"
#include "gfx.h"
#include "net.h"
#include "wifi.h"
#include "pci.h"
#include "klib.h"
#include "sched.h"
#include "ui.h"

#define ROW_H 24
static int sel = -1, asking = 0, shown_state = -1;
static uint32_t plen = 0;
static char pass[64], want[33], note[96];
static int list_y, rows, last_cw, form_y, wifi_btn_y;           /* де намальовано елементи (відносно вмісту) */

static void btn(int x, int y, int w, const char *t, int kind, int on) { ui_button(x, y, w, 28, t, kind, on); }
static int tx(int x, int y, const char *s, uint32_t c) { return ui_text(x, y + 13, s, 14, 0, c); }      /* y - верх рядка */
static int hit(int x, int y, int bx, int by, int w) { return by > 0 && x >= bx && x < bx + w && y >= by && y < by + 28; }

static void iface_text(const struct netif *n, char *a, char *b, uint32_t max) {
    char t[16];
    a[0] = b[0] = 0;
    if (!n->link_up) { ks_cpy(a, "не під'єднано", max); return; }
    if (!n->ip) { ks_cpy(a, "отримую адресу (DHCP)...", max); return; }
    ks_cpy(a, "під'єднано, адреса ", max); ip_str(n->ip, t); ks_cat(a, t, max);
    ks_cpy(b, "шлюз ", max); ip_str(n->gw, t); ks_cat(b, t, max);
    ks_cat(b, "   DNS ", max); ip_str(n->dns, t); ks_cat(b, t, max);
}
static const char *state_uk(int s) {
    static const char *const n[] = { "вимкнено", "не під'єднано", "шукаю мережі...", "обчислюю ключ...", "автентифікація...", "під'єднуюсь...", "обмін ключами...", "під'єднано" };
    return n[s];
}
static const char *error_uk(int e) {
    switch (e) {
    case WE_PASSWORD: return "Пароль має містити від 8 до 63 символів";
    case WE_TIMEOUT: return "Точка доступу не відповідає";
    case WE_REJECTED: return "Точка доступу відмовила";
    case WE_LOST: return "З'єднання втрачено";
    case WE_NOTFOUND: return "Мережу не знайдено";
    case WE_UNSUPPORTED: return "Такий захист не підтримується (лише WPA2 або відкрита мережа)";
    case WE_BADPASS: return "Невірний пароль";
    default: return "";
    }
}

void netui_open(void) { sel = -1; asking = 0; note[0] = 0; }

void netui_draw(int cx, int cy, int cw, int ch) {
    char a[96], b[96];
    int y = cy + 14, x = cx + 16;
    const uint32_t ink = UI_INK, dim = UI_DIM;
    last_cw = cw;
    gfx_rect(cx, cy, cw, ch, 0xFFFFFF);
    ui_text(x, y + 13, "Кабель (Ethernet)", 16, 1, ink);
    struct netif *e = net_if(IF_ETH);
    if (e) {
        iface_text(e, a, b, sizeof a);
        tx(x, y + 24, e->model, dim);
        tx(x, y + 45, a, e->ip ? UI_GREEN : ink);
        tx(x, y + 66, b, ink);
        btn(cx + cw - 146, cy + 10, 130, "Оновити адресу", UB_PLAIN, 1);
    } else tx(x, y + 24, "Підтримуваної карти немає (потрібна Intel e1000 або RTL8139)", dim);
    y += 112;
    gfx_rect(x, y - 14, cw - 32, 1, UI_LINE);

    ui_text(x, y + 13, "Wi-Fi", 16, 1, ink);
    int cards = 0;
    for (int i = 0; i < pci_count(); i++) if (pci_is_wifi(pci_get(i))) cards++;
    const struct wifi_radio *r = wifi_radio();
    wifi_btn_y = y - cy + 52; list_y = 0; rows = 0; form_y = 0;
    if (!r) {
        tx(x, y + 24, cards ? "Карту Wi-Fi знайдено, але драйвера для неї ще немає" : "Карти Wi-Fi не знайдено", ink);
        btn(x, cy + wifi_btn_y, 190, "Увімкнути симулятор", UB_ACCENT, 1);
        tx(x, y + 92, "Симулятор - вигадана точка доступу для перевірки коду Wi-Fi.", dim);
        return;
    }
    if (r->simulated) tx(x + 56, y + 1, "СИМУЛЯТОР, це не справжній Wi-Fi", 0xB45309);
    int st = wifi_state();
    a[0] = 0;
    if (st > WS_SCAN) { ks_cat(a, wifi_ssid(), sizeof a); ks_cat(a, ": ", sizeof a); }
    ks_cat(a, state_uk(st), sizeof a);
    struct netif *w = net_if(IF_WLAN);
    if (st == WS_UP && w && w->ip) { char t[16]; ip_str(w->ip, t); ks_cat(a, ", адреса ", sizeof a); ks_cat(a, t, sizeof a); }
    tx(x, y + 24, a, st == WS_UP ? UI_GREEN : ink);
    btn(x, cy + wifi_btn_y, 104, "Сканувати", UB_PLAIN, st == WS_IDLE);
    btn(x + 112, cy + wifi_btn_y, 118, "Від'єднати", UB_PLAIN, st > WS_SCAN);
    if (r->simulated) btn(x + 238, cy + wifi_btn_y, 104, "Вимкнути", UB_DANGER, 1);
    y = cy + wifi_btn_y + 36;
    const char *msg = note[0] ? note : error_uk(wifi_error());
    tx(x, y, msg, UI_RED);
    y += 22;
    list_y = y - cy;
    rows = wifi_bss_count();
    for (int i = 0; i < rows; i++, y += ROW_H) {
        const struct wifi_bss *n = wifi_bss_get(i);
        uint32_t fg = i == sel ? 0xFFFFFF : ink;
        if (i == sel) ui_round(cx + 8, y, cw - 16, ROW_H, 7, 0xFF000000u | UI_ACCENT);
        tx(x, y + 2, n->ssid, fg);
        tx(cx + cw - 200, y + 2, n->sec == SEC_OPEN ? "відкрита" : n->sec == SEC_WPA2 ? "WPA2" : "інший захист", fg);
        a[0] = 0; ks_catu(a, (uint32_t)n->signal, sizeof a); ks_cat(a, "%", sizeof a);
        tx(cx + cw - 60, y + 2, a, fg);
    }
    if (asking) {
        form_y = y - cy + 10;
        int fx = tx(x, cy + form_y + 4, "Пароль:", ink) + 8;
        ui_input(fx, cy + form_y, 260, 28, pass, ui_caret);
        btn(fx + 268, cy + form_y, 100, "З'єднати", UB_ACCENT, 1);
    }
}

static void do_connect(void) {
    int e = wifi_connect(want, pass);
    ks_cpy(note, e ? error_uk(e) : "", sizeof note);
    if (!e) { asking = 0; plen = 0; memset(pass, 0, sizeof pass); }
}
void netui_press(int x, int y) {
    int right = ui_text_w("Пароль:", 14, 0) + 16 + 8;
    note[0] = 0;
    if (hit(x, y, last_cw - 146, 10, 130)) { if (net_if(IF_ETH)) net_dhcp(IF_ETH); return; }
    if (!wifi_radio()) {
        if (hit(x, y, 16, wifi_btn_y, 190)) {
            if (wifi_sim_start()) ks_cpy(note, "Не вистачає пам'яті", sizeof note);
            else wifi_scan();
        }
        return;
    }
    if (hit(x, y, 16, wifi_btn_y, 104)) { sel = -1; asking = 0; wifi_scan(); return; }
    if (hit(x, y, 16 + 112, wifi_btn_y, 118)) { wifi_disconnect(); return; }
    if (hit(x, y, 16 + 238, wifi_btn_y, 104)) { if (wifi_sim_running()) { wifi_sim_stop(); sel = -1; asking = 0; } return; }
    if (asking && hit(x, y, right + 268, form_y, 100)) { do_connect(); return; }
    int k = (y - list_y) / ROW_H;
    if (y < list_y || k >= rows) return;
    const struct wifi_bss *n = wifi_bss_get(k);
    if (!n) return;
    sel = k; asking = 0; plen = 0; pass[0] = 0;
    ks_cpy(want, n->ssid, sizeof want);
    if (n->sec == SEC_WPA2) asking = 1; else do_connect();
}
void netui_key(uint8_t b) {
    if (!asking) return;
    if (b == 27) asking = 0;
    else if (b == '\n') do_connect();
    else if (b == 0x08) { if (plen) pass[--plen] = 0; }
    else if (b >= 32 && b < 127 && plen < 63) { pass[plen++] = (char)b; pass[plen] = 0; }
}
int netui_tick(void) {
    int s = wifi_state() * 16 + wifi_bss_count(), d = s != shown_state;
    shown_state = s;
    return d;
}
