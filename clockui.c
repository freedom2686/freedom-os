/* Вікно "Дата й час": поточний час, синхронізація і вибір часового поясу. */
#include "clock.h"
#include "gfx.h"
#include "ui.h"
#include "net.h"
#include "klib.h"

#define SYNC_Y 128
#define OPT_Y  170
#define ZONE_Y 254
#define ZONE_H 26
#define COL_W  ((CLOCK_WIN_W - 48 - 8) / 2)

static void two(char *d, int v, uint32_t max) { if (v < 10) ks_cat(d, "0", max); ks_catu(d, (uint32_t)v, max); }

static void option(int x, int y, const char *s, int on) {
    ui_card(x, y, 18, 18, 5, on ? UI_ACCENT : 0xFFFFFF, on ? UI_ACCENT : UI_LINE);
    if (on) for (int i = 0; i < 4; i++) { gfx_rect(x + 4 + i, y + 8 + i, 2, 3, 0xFFFFFF); gfx_rect(x + 7 + i * 2, y + 10 - i * 2, 2, 3, 0xFFFFFF); }
    ui_text(x + 28, ui_mid(y, 18, 14), s, 14, 0, UI_INK);
}

void clockui_draw(int cx, int cy, int cw, int ch) {
    static const char *const day[] = { "неділя", "понеділок", "вівторок", "середа", "четвер", "п'ятниця", "субота" };
    static const char *const month[] = { "січня", "лютого", "березня", "квітня", "травня", "червня", "липня", "серпня", "вересня", "жовтня", "листопада", "грудня" };
    gfx_rect(cx, cy, cw, ch, 0xFFFFFF);
    uint32_t now = clock_now_unix();
    struct civil c;
    civil_from_unix(clock_local(), &c);
    char s[128];

    s[0] = 0;
    two(s, c.hour, sizeof s); ks_cat(s, ":", sizeof s); two(s, c.min, sizeof s); ks_cat(s, ":", sizeof s); two(s, c.sec, sizeof s);
    ui_text(cx + 24, cy + 48, now ? s : "--:--:--", 40, 1, UI_INK);

    ks_cpy(s, day[c.wday], sizeof s); ks_cat(s, ", ", sizeof s); ks_catu(s, (uint32_t)c.day, sizeof s); ks_cat(s, " ", sizeof s);
    ks_cat(s, month[c.mon - 1], sizeof s); ks_cat(s, " ", sizeof s); ks_catu(s, (uint32_t)c.year, sizeof s);
    ui_text(cx + 24, cy + 74, now ? s : "час невідомий", 15, 0, UI_INK);

    int off = zone_offset(clock_zone(), now), a = off < 0 ? -off : off;
    ks_cpy(s, "UTC", sizeof s); ks_cat(s, off < 0 ? "−" : "+", sizeof s); ks_catu(s, (uint32_t)(a / 60), sizeof s);
    if (a % 60) { ks_cat(s, ":", sizeof s); two(s, a % 60, sizeof s); }
    if (zone_is_dst(clock_zone(), now)) ks_cat(s, ", літній час", sizeof s);
    ui_text(cx + 24, cy + 96, s, 14, 0, UI_DIM);

    uint32_t col = UI_DIM;
    if (clock_busy()) ks_cpy(s, "Синхронізую...", sizeof s);
    else if (clock_error()) { ks_cpy(s, "Не вдалося: ", sizeof s); ks_cat(s, clock_error() == NET_ENOIF ? "немає мережі" : "сервер часу не відповідає", sizeof s); col = UI_RED; }
    else if (clock_source() == CS_NTP) { ks_cpy(s, "Синхронізовано з ", sizeof s); ks_cat(s, clock_server(), sizeof s); col = UI_GREEN; }
    else ks_cpy(s, clock_source() == CS_RTC ? "Час узято з годинника плати (RTC)" : "Годинник плати не відповідає", sizeof s);
    ui_text_fit(cx + 24, cy + 116, cw - 48, s, 14, 0, col);

    ui_button(cx + 24, cy + SYNC_Y, COL_W, 30, "Синхронізувати з інтернетом", UB_ACCENT, !clock_busy());
    ui_button(cx + 32 + COL_W, cy + SYNC_Y, COL_W, 30, "Взяти з RTC", UB_PLAIN, 1);
    option(cx + 24, cy + OPT_Y, "Оновлювати з інтернету щогодини", clock_auto());
    option(cx + 24, cy + OPT_Y + 28, "RTC зберігає місцевий час (як у Windows)", clock_rtc_local());

    ui_text(cx + 24, cy + ZONE_Y - 12, "Часовий пояс", 16, 1, UI_INK);
    for (int i = 0; i < ZONES; i++)
        ui_button(cx + 24 + i / 8 * (COL_W + 8), cy + ZONE_Y + i % 8 * (ZONE_H + 4), COL_W, ZONE_H, zones[i].name, i == clock_zone() ? UB_ACCENT : UB_PLAIN, 1);
}

static int in_box(int x, int y, int bx, int by, int w, int h) { return x >= bx && x < bx + w && y >= by && y < by + h; }
void clockui_press(int x, int y) {
    if (in_box(x, y, 24, SYNC_Y, COL_W, 30) && !clock_busy()) clock_request_sync();
    if (in_box(x, y, 32 + COL_W, SYNC_Y, COL_W, 30)) clock_from_rtc();
    if (in_box(x, y, 24, OPT_Y, 380, 20)) clock_set_auto(!clock_auto());
    if (in_box(x, y, 24, OPT_Y + 28, 380, 20)) clock_set_rtc_local(!clock_rtc_local());
    for (int i = 0; i < ZONES; i++)
        if (in_box(x, y, 24 + i / 8 * (COL_W + 8), ZONE_Y + i % 8 * (ZONE_H + 4), COL_W, ZONE_H)) clock_set_zone(i);
}
