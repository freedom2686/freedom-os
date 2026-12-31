/* Вікно "Диски" (див. diskui.h). Самі дії - у disk.c; тут лише вибір, підтвердження і показ. */
#include "diskui.h"
#include "disk.h"
#include "ui.h"
#include "gfx.h"
#include "klib.h"

enum { MODE_VIEW, MODE_CREATE, MODE_FORMAT, MODE_DELETE, MODE_TABLE };
static int cur, sel, mode, choice, scroll, bad, last_w = DISK_WIN_W, last_h = DISK_WIN_H;      /* cur - диск; sel - рядок; choice - варіант у формі */
static char input[40], msg[160];

/* Рядки: розділи за порядком на диску, між ними - вільні ділянки */
struct row { struct dview *v; uint64_t start, count; int inner; };
#define ROWS (PART_MAX * 2)
static struct row rows[ROWS]; static int nrows;
static struct disk *collect(void) {
    struct disk *d = disk_get(cur);
    nrows = 0;
    if (!d) return 0;
    for (int i = 0; i < d->nv && nrows < ROWS; i++) { struct dview *v = &d->v[i]; rows[nrows++] = (struct row){ v, v->b.start, v->b.count, d->t.kind == PT_MBR && v->num > 4 }; }
    uint64_t a, n;
    for (int i = 0; d->t.kind && nrows < ROWS && part_gap(&d->t, i, &a, &n); i++) {
        int k = nrows++;
        for (; k > 0 && rows[k - 1].start > a; k--) rows[k] = rows[k - 1];
        rows[k] = (struct row){ 0, a, n, 0 };
    }
    if (sel >= nrows) sel = nrows - 1;
    if (sel < 0 && nrows) sel = 0;
    return d;
}

void size_text(uint64_t b, char *o, uint32_t max) {
    static const char *const u[] = { " Б", " КБ", " МБ", " ГБ", " ТБ" };
    int k = 0; uint64_t v = b * 10;
    while (v >= 10240 && k < 4) { v = (v + 512) / 1024; k++; }
    o[0] = 0; ks_catu(o, (uint32_t)(v / 10), max);
    if (k && v < 1000 && v % 10) { ks_cat(o, ",", max); ks_catu(o, (uint32_t)(v % 10), max); }
    ks_cat(o, u[k], max);
}
const char *err_uk(int e) {
    switch (e) {
    case FS_ENOENT: return "Не знайдено";
    case FS_EEXIST: return "Вже існує";
    case FS_ENOTDIR: return "Це не папка";
    case FS_EISDIR: return "Це папка";
    case FS_ENOSPC: return "Немає місця";
    case FS_EINVAL: return "Некоректне ім'я або місце призначення";
    case FS_ENOTEMPTY: return "Папка не порожня";
    case FS_EBUSY: return "Зайнято: зачекайте на кінець копіювання";
    case FS_EPERM: return "Тільки для читання (/bin)";
    case FS_EIO: return "Помилка читання або запису диска";
    case FS_EROFS: return "Лише для читання";
    case FS_ENOTSUP: return "Не підтримується: посилання, шифрування або хмарний файл";
    case FS_ECORRUPT: return "Файлову систему пошкоджено";
    case FS_ETOOBIG: return "Файл завеликий";
    case FS_ENOMEM: return "Не вистачає пам'яті";
    case FS_EINTR: return "Скасовано";
    case PE_FULL - 100: return "У таблиці MBR уже чотири розділи - більше не можна";
    case PE_NOSPACE - 100: return "Стільки вільного місця немає";
    case PE_BUSY - 100: return "Спершу видаліть логічні розділи всередині";
    case PE_NOTABLE - 100: return "На диску немає справної таблиці розділів";
    case PE_IO - 100: return "Помилка читання або запису диска";
    default: return "Помилка";
    }
}

static uint32_t color_of(const struct row *r) {
    if (!r->v) return 0xE2E8F0;
    if (r->v->state == DV_FREEDOM) return 0x7C3AED;
    if (r->v->state == DV_BAD) return 0xDC2626;
    if (r->v->state != DV_MOUNTED) return 0x94A3B8;
    return r->v->vol.ro ? 0x0891B2 : 0x2563EB;
}
static void open_form(int m, int c) { mode = m; choice = c; input[0] = 0; msg[0] = 0; }
void diskui_open(void) { cur = sel = scroll = 0; open_form(MODE_VIEW, 0); }
int diskui_typing(void) { return mode == MODE_CREATE || mode == MODE_FORMAT; }

/* ---- розмітка ---- */
#define PAD   16
#define TAB_W 212
#define TAB_H 54
#define MAP_Y (PAD + TAB_H + 14)
#define MAP_H 46
#define LIST_Y (MAP_Y + MAP_H + 14)
#define ROW_H 30
#define PANEL 108
static int visible_rows(void) { int n = (last_h - LIST_Y - PANEL) / ROW_H; return n < 1 ? 1 : n; }
/* Ширина ділянок карти: за розміром, але кожну має бути видно */
static void map_box(int i, int width, int *x, int *w) {
    uint64_t sum = 0; int fixed = 0, at = 0;
    for (int k = 0; k < nrows; k++) if (!(rows[k].v && rows[k].v->state == DV_NONE)) { sum += rows[k].count; fixed += 22; }
    *x = *w = 0;
    if (!sum) return;
    for (int k = 0; k <= i; k++) {
        int hide = rows[k].v && rows[k].v->state == DV_NONE, ww = hide ? 0 : 22 + (int)(rows[k].count * 1000 / sum * (uint64_t)(width > fixed ? width - fixed : 0) / 1000);
        if (k == i) { *x = at; *w = ww; }
        at += ww;
    }
}
struct but { int x, w, id, kind; const char *t; };
enum { B_OPEN = 1, B_CREATE, B_FORMAT, B_DELETE, B_TABLE, B_OK, B_CANCEL, B_CH0, B_CH1 };
static int buttons(struct disk *d, struct but *b) {      /* кнопки нижньої панелі залежно від вибраного */
    const struct row *r = sel >= 0 && sel < nrows ? &rows[sel] : 0;
    int n = 0, x = PAD;
#define ADD(ww, i, k, tt) do { b[n].x = x; b[n].w = ww; b[n].id = i; b[n].kind = k; b[n++].t = tt; x += ww + 8; } while (0)
    if (mode == MODE_VIEW) {
        if (r && r->v && r->v->state == DV_MOUNTED) ADD(96, B_OPEN, UB_ACCENT, "Відкрити");
        if (r && !r->v) ADD(150, B_CREATE, UB_ACCENT, "Створити розділ");
        if ((r && r->v && r->v->state != DV_NONE) || (!d->t.kind && !d->io_error)) ADD(130, B_FORMAT, UB_PLAIN, "Форматувати");
        if (r && r->v && r->v->num) ADD(100, B_DELETE, UB_PLAIN, "Видалити");
        x = last_w - PAD - 168; ADD(168, B_TABLE, UB_PLAIN, "Нова таблиця розділів");
        return n;
    }
    if (mode == MODE_CREATE || mode == MODE_FORMAT) { ADD(92, B_CH0, choice ? UB_PLAIN : UB_ACCENT, "FAT32"); ADD(118, B_CH1, choice ? UB_ACCENT : UB_PLAIN, "Freedom OS"); }
    if (mode == MODE_TABLE) { ADD(72, B_CH0, choice ? UB_PLAIN : UB_ACCENT, "GPT"); ADD(72, B_CH1, choice ? UB_ACCENT : UB_PLAIN, "MBR"); }
    x = last_w - PAD - 220;
    ADD(112, B_OK, mode == MODE_CREATE ? UB_ACCENT : UB_DANGER, mode == MODE_CREATE ? "Створити" : mode == MODE_DELETE ? "Видалити" : "Стерти");
    ADD(100, B_CANCEL, UB_PLAIN, "Скасувати");
    return n;
#undef ADD
}

void diskui_draw(int cx, int cy, int cw, int ch) {
    char s[200], z[32]; struct but b[8]; uint64_t a, f;
    last_w = cw; last_h = ch;
    gfx_rect(cx, cy, cw, ch, 0xFFFFFF);
    struct disk *d = collect();
    if (!d) { ui_text(cx + PAD, cy + 40, "Дисків не знайдено. Підтримуються диски IDE (ATA).", 15, 0, UI_DIM); return; }
    for (int i = 0; disk_get(i); i++) {
        const struct disk *q = disk_get(i); int x = cx + PAD + i * (TAB_W + 8);
        if (x + 40 > cx + cw) break;
        ui_card(x, cy + PAD, TAB_W, TAB_H, 10, i == cur ? 0xEFF6FF : 0xFFFFFF, i == cur ? UI_ACCENT : UI_LINE);
        int tx = ui_text(x + 12, cy + PAD + 22, q->name, 15, 1, UI_INK);
        ui_text_fit(tx + 8, cy + PAD + 22, x + TAB_W - 10 - tx - 8, q->model, 13, 0, UI_DIM);
        size_text(q->dev.sectors * 512, s, sizeof s);
        ks_cat(s, q->io_error ? " · не читається" : q->t.kind == PT_GPT ? " · GPT" : q->t.kind == PT_MBR ? " · MBR" : q->nv ? " · без розділів" : " · порожній", sizeof s);
        ui_text(x + 12, cy + PAD + 42, s, 13, 0, UI_DIM);
    }
    /* карта */
    int mw = cw - 2 * PAD;
    ui_card(cx + PAD, cy + MAP_Y, mw, MAP_H, 9, 0xF1F5F9, UI_LINE);
    for (int i = 0; i < nrows; i++) {
        int x, w;
        map_box(i, mw - 4, &x, &w);
        if (w < 3) continue;
        x += cx + PAD + 2;
        ui_round(x + 1, cy + MAP_Y + 3, w - 2, MAP_H - 6, 6, 0xFF000000u | color_of(&rows[i]));
        if (i == sel) { ui_round(x + 1, cy + MAP_Y + MAP_H - 7, w - 2, 4, 2, 0xFF0F172A); }
        if (w > 44) ui_text_fit(x + 9, ui_mid(cy + MAP_Y, MAP_H, 13), w - 16, rows[i].v ? rows[i].v->name : "вільно", 13, 1, rows[i].v ? 0xFFFFFF : UI_DIM);
    }
    /* список */
    int vis = visible_rows();
    if (scroll > nrows - vis) scroll = nrows - vis;
    if (scroll < 0) scroll = 0;
    if (!nrows) ui_text(cx + PAD, cy + LIST_Y + 20, d->io_error ? "Диск не читається." : "Диск порожній. Створіть таблицю розділів або відформатуйте його цілком.", 14, 0, UI_DIM);
    for (int i = scroll; i < nrows && i < scroll + vis; i++) {
        const struct row *r = &rows[i]; int y = cy + LIST_Y + (i - scroll) * ROW_H, base = ui_mid(y, ROW_H, 14), x = cx + PAD + (r->inner ? 16 : 0);
        if (i == sel) ui_round(cx + PAD - 6, y + 1, cw - 2 * PAD + 12, ROW_H - 2, 8, 0xFFDBEAFE);
        ui_round(x + 2, y + ROW_H / 2 - 5, 10, 10, 5, 0xFF000000u | color_of(r));
        ui_text(x + 20, base, r->v ? r->v->name : "—", 14, 1, UI_INK);
        s[0] = 0;
        if (!r->v) ks_cat(s, "Вільне місце", sizeof s);
        else {
            ks_cat(s, r->v->state == DV_NONE ? "Розширений розділ" : r->v->what ? r->v->what : "Невідомо", sizeof s);
            if (r->v->state == DV_MOUNTED && r->v->vol.label[0]) { ks_cat(s, " «", sizeof s); ks_cat(s, r->v->vol.label, sizeof s); ks_cat(s, "»", sizeof s); }
            if (r->v->state == DV_MOUNTED && r->v->vol.ro) ks_cat(s, ", лише читання", sizeof s);
            if (r->v->state == DV_BAD) ks_cat(s, ", пошкоджено", sizeof s);
            if (r->v->state == DV_FREEDOM) ks_cat(s, disk_busy_with(d, r->v->num) ? ": ваші файли, зберігаються самі" : ": не використовується", sizeof s);
        }
        size_text(r->count * 512, z, sizeof z);
        int right = cx + cw - PAD - 4;
        ui_text(right - ui_text_w(z, 14, 0), base, z, 14, 0, UI_INK);
        right -= 90;
        if (r->v && r->v->state == DV_MOUNTED) {
            char p[24] = "/mnt/";
            ks_cat(p, r->v->name, sizeof p);
            if (!vfs_space(p, &a, &f)) { char q[48] = "вільно "; size_text(f, z, sizeof z); ks_cat(q, z, sizeof q); int w = ui_text_w(q, 13, 0); ui_text(right - w, base, q, 13, 0, UI_DIM); right -= w + 14; }
        }
        ui_text_fit(cx + PAD + 78, base, right - cx - PAD - 78, s, 14, 0, r->v ? UI_INK : UI_DIM);
    }
    if (nrows > vis) { int H = vis * ROW_H, h = H * vis / nrows; ui_round(cx + cw - 7, cy + LIST_Y + (H - h) * scroll / (nrows - vis), 5, h, 2, 0xFFC3CCDA); }
    /* нижня панель */
    int py = cy + ch - PANEL;
    gfx_rect(cx, py, cw, PANEL, UI_PANEL); gfx_rect(cx, py, cw, 1, UI_LINE);
    const struct row *r = sel >= 0 && sel < nrows ? &rows[sel] : 0; const char *name = r && r->v ? r->v->name : d->name;
    uint32_t c = UI_DIM; s[0] = 0;
    if (mode == MODE_VIEW) {
        if (msg[0]) { ks_cpy(s, msg, sizeof s); c = bad ? UI_RED : UI_GREEN; }
        else if (d->t.damaged) ks_cpy(s, d->t.damaged == 1 ? "Головна копія таблиці GPT зіпсована, працює запасна. Будь-яка зміна її відновить." : "Немає запасної копії таблиці GPT. Будь-яка зміна її відновить.", sizeof s);
        else if (r && r->v && r->v->state == DV_MOUNTED && r->v->vol.unclean) ks_cpy(s, "Минулого разу цей розділ від'єднали некоректно: перевірте його у Windows.", sizeof s);
        else if (r && r->v && r->v->state == DV_UNKNOWN) ks_cpy(s, "Цю файлову систему прочитати не можна. Підтримуються FAT32 і NTFS.", sizeof s);
        else ks_cpy(s, "FAT32 - читання й запис, NTFS - лише читання. Файли розділів видно у «Файлах».", sizeof s);
    } else if (mode == MODE_CREATE) { ks_cpy(s, "Новий розділ. Розмір у мегабайтах (порожньо - усе вільне місце тут):", sizeof s); c = UI_INK; }
    else {
        c = UI_RED;
        if (mode == MODE_TABLE) { ks_cpy(s, "УСІ розділи й файли на диску ", sizeof s); ks_cat(s, d->name, sizeof s); ks_cat(s, " буде стерто.", sizeof s); }
        else { ks_cpy(s, "Усі файли на ", sizeof s); ks_cat(s, name, sizeof s); ks_cat(s, mode == MODE_DELETE ? " буде втрачено разом із розділом." : " буде стерто. Назва (не обов'язково):", sizeof s); }
        if (disk_busy_with(d, mode == MODE_TABLE ? -1 : r && r->v ? r->v->num : 0)) ks_cat(s, mode == MODE_FORMAT ? "" : " Файли Freedom OS лишаться тільки в пам'яті!", sizeof s);
    }
    ui_text_fit(cx + PAD, py + 27, cw - 2 * PAD, s, 14, 0, c);
    int n = buttons(d, b);
    for (int i = 0; i < n; i++) ui_button(cx + b[i].x, py + 56, b[i].w, 32, b[i].t, b[i].kind, 1);
    if (diskui_typing()) ui_input(cx + PAD + 232, py + 57, cw - PAD - 220 - (PAD + 232) - 12, 30, input, ui_caret);
}

static void result(int r, const char *ok) { bad = r < 0; ks_cpy(msg, r < 0 ? err_uk(r) : ok, sizeof msg); mode = MODE_VIEW; }
static void confirm(void) {
    struct disk *d = collect(); const struct row *r = d && sel >= 0 && sel < nrows ? &rows[sel] : 0; int e, what = choice ? PK_FREEDOM : PK_FAT32;
    if (!d) return;
    if (mode == MODE_TABLE) { sel = 0; e = disk_table(d, choice ? PT_MBR : PT_GPT); result(e, "Таблицю створено. Тепер виберіть вільне місце і створіть розділ."); return; }
    if (mode == MODE_DELETE && r && r->v) { e = disk_del(d, r->v->num); result(e, "Розділ видалено."); return; }
    if (mode == MODE_FORMAT) { e = disk_mkfs(d, r && r->v ? r->v->num : 0, what, input); result(e, choice ? "Готово. Ваші файли тепер зберігаються тут." : "Відформатовано."); return; }
    if (mode == MODE_CREATE && r && !r->v) {
        uint64_t mb = 0, most = r->count / 2048;
        for (const char *p = input; *p; p++) mb = mb * 10 + (uint64_t)(*p - '0');
        if (mb > most) { bad = 1; char z[32]; ks_cpy(msg, "", sizeof msg); size_text(most << 20, z, sizeof z); ks_cat(msg, "Тут вільно лише ", sizeof msg); ks_cat(msg, z, sizeof msg); mode = MODE_VIEW; return; }
        e = disk_add(d, what, r->start, mb ? mb : most, choice ? "Freedom OS" : "Data");
        if (e > 0) {
            int num = e;
            e = disk_mkfs(d, num, what, "");              /* новий розділ одразу готовий до роботи */
            collect();
            for (int i = 0; i < nrows; i++) if (rows[i].v && rows[i].v->num == num) sel = i;
        }
        result(e, choice ? "Розділ створено. Ваші файли тепер зберігаються тут." : "Розділ створено й відформатовано.");
    }
}

const char *diskui_press(int x, int y) {
    static char path[24]; struct but b[8];
    struct disk *d = collect();
    if (!d) return 0;
    int py = last_h - PANEL;
    if (y >= py) {
        int n = buttons(d, b);
        for (int i = 0; i < n; i++) if (x >= b[i].x && x < b[i].x + b[i].w && y >= py + 56 && y < py + 88) switch (b[i].id) {
            case B_OPEN: ks_cpy(path, "/mnt/", sizeof path); ks_cat(path, rows[sel].v->name, sizeof path); return path;
            case B_CREATE: open_form(MODE_CREATE, 0); return 0;
            case B_FORMAT: open_form(MODE_FORMAT, 0); return 0;
            case B_DELETE: open_form(MODE_DELETE, 0); return 0;
            case B_TABLE: open_form(MODE_TABLE, 0); return 0;
            case B_CH0: choice = 0; return 0;
            case B_CH1: choice = 1; return 0;
            case B_OK: confirm(); return 0;
            default: open_form(MODE_VIEW, 0); return 0;
        }
        return 0;
    }
    if (mode != MODE_VIEW) return 0;                          /* спершу відповісти на запитання внизу */
    msg[0] = 0;
    if (y >= PAD && y < PAD + TAB_H) { int i = (x - PAD) / (TAB_W + 8); if (x >= PAD && disk_get(i)) { cur = i; sel = scroll = 0; } }
    if (y >= MAP_Y && y < MAP_Y + MAP_H) for (int i = 0; i < nrows; i++) { int bx, w; map_box(i, last_w - 2 * PAD - 4, &bx, &w); if (x >= PAD + 2 + bx && x < PAD + 2 + bx + w) sel = i; }
    if (y >= LIST_Y && y < LIST_Y + visible_rows() * ROW_H) { int i = (y - LIST_Y) / ROW_H + scroll; if (i < nrows) sel = i; }
    return 0;
}
void diskui_key(uint8_t b) {
    uint32_t n = (uint32_t)strlen(input);
    if (b == 27) { open_form(MODE_VIEW, 0); return; }
    if (b == '\n') { if (mode == MODE_CREATE) confirm(); return; }      /* стирання - лише мишею: Enter легко натиснути випадково */
    if (!diskui_typing()) return;
    if (b == 8) { if (n) { do { n--; } while (n && ((uint8_t)input[n] & 0xC0) == 0x80); input[n] = 0; } return; }
    if (b < 32 || b == 127 || n + 2 > (mode == MODE_CREATE ? 9u : 24u) || (mode == MODE_CREATE && (b < '0' || b > '9'))) return;
    input[n] = (char)b; input[n + 1] = 0;
}
void diskui_wheel(int dz) { scroll += dz; }
