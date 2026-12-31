/* Збереження файлової системи на диск без драйвера "справжньої" ФС.
 *
 * Надійність: два слоти (A/B). Новий знімок завжди пишеться у НЕАКТИВНИЙ слот, і лише після
 * цього записується його суперблок (номер версії + CRC32). Якщо живлення зникне посеред запису,
 * суперблок нового слота не спрацює (або CRC не зійдеться), а попередній слот лишається цілим -
 * при завантаженні береться найновіший ПЕРЕВІРЕНИЙ слот.
 *
 * Швидкість: пам'ятаємо відбитки шматків по 64 КБ, що вже лежать у кожному слоті, і пишемо лише змінені. */
#include "persist.h"
#include "fs.h"
#include "mem.h"
#include "klib.h"

#define SB_MAGIC   0x4D445246u           /* "FRDM" */
#define SB_VERSION 1u
#define SB_BIG     2u
#define CHUNK      65536u

struct superblock {
    uint32_t magic, version, seq, length, crc, start;        /* start - перший сектор даних (версія 2) */
    uint8_t pad[512 - 24];
};

static const struct blockdev *bd;
static int ready = 0, active = 0;
static uint32_t seq = 0, slot_size, slot_first;              /* розмітка, якою пишемо */
static uint64_t *marks[2]; static uint32_t nmarks;           /* відбитки шматків кожного слота; 0 = невідомо */

static uint32_t crc32(const uint8_t *p, uint32_t n) {
    static uint32_t t[256];
    if (!t[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c >> 1) ^ ((c & 1) ? 0xEDB88320u : 0); t[i] = c; }
    uint32_t c = 0xFFFFFFFFu;
    while (n--) c = (c >> 8) ^ t[(c ^ *p++) & 255];
    return ~c;
}

static uint64_t mark(const uint8_t *p, uint32_t n) {             /* n кратне 512; ніколи не 0 */
    uint64_t h = 0x9E3779B97F4A7C15ull ^ n;
    for (uint32_t i = 0; i < n; i += 8) { uint64_t v; memcpy(&v, p + i, 8); h = (h ^ v) * 0xFF51AFD7ED558CCDull; h ^= h >> 32; }
    return h | 1;
}
static uint32_t slot_lba(int s) { return slot_first + (uint32_t)s * slot_size; }
uint32_t persist_capacity(void) { return slot_size; }

int persist_attach(const struct blockdev *dev) {
    if (!dev) return PST_ENODEV;
    if (dev->sectors < PERSIST_MIN_SECTORS) return PST_ESIZE;
    bd = dev; ready = 0;
    int big = dev->sectors >= PERSIST_BIG_SECTORS;
    slot_first = big ? PERSIST_MIN_SECTORS : PERSIST_DATA_START;
    slot_size = big ? (dev->sectors - PERSIST_MIN_SECTORS) / 2 : PERSIST_SLOT_SECTORS;
    if (slot_size > (0xF0000000u >> 9)) slot_size = 0xF0000000u >> 9;
    slot_size &= ~(CHUNK / 512 - 1);
    nmarks = slot_size / (CHUNK / 512);
    for (int s = 0; s < 2; s++) { kfree(marks[s]); marks[s] = kmalloc(nmarks * 8); if (marks[s]) memset(marks[s], 0, nmarks * 8); }
    return PST_OK;
}

void persist_detach(void) { bd = 0; ready = 0; }

static int hdr_valid(const struct superblock *sb) {
    if (sb->magic != SB_MAGIC || sb->length < 4) return 0;
    if (sb->version == SB_VERSION) return sb->length <= PERSIST_SLOT_SECTORS * 512u;
    uint32_t n = sb->length / 512 + 1;
    return sb->version == SB_BIG && sb->length <= 0xF0000000u && sb->start >= PERSIST_DATA_START && sb->start < bd->sectors && n <= bd->sectors - sb->start + 1;
}

static int try_slot(int s, const struct superblock *sb) {
    uint32_t nsect = (sb->length + 511) / 512;
    uint8_t *buf = kmalloc(nsect * 512);
    if (!buf) return PST_ENOMEM;
    int r = PST_OK;
    uint32_t lba = sb->version == SB_BIG ? sb->start : PERSIST_DATA_START + (uint32_t)s * PERSIST_SLOT_SECTORS;
    memset(buf + (nsect - 1) * 512, 0, 512);
    if (bd->read(lba, nsect, buf) != 0) r = PST_EIO;
    else if (crc32(buf, sb->length) != sb->crc) r = PST_ENOFMT;       /* знімок пошкоджено/недописано */
    else if (fs_restore(buf, sb->length) != 0) r = PST_ENOFMT;
    if (r == PST_OK && lba == slot_lba(s) && marks[s])                 /* ці шматки вже на місці */
        for (uint32_t i = 0; i < nsect / (CHUNK / 512); i++) marks[s][i] = mark(buf + i * CHUNK, CHUNK);
    kfree(buf);
    return r;
}
/* Записати у слот t лише шматки, яких там ще немає; сусідні - одним зверненням до диска */
static int write_slot(int t, const uint8_t *buf, uint32_t nsect) {
    const uint32_t per = CHUNK / 512;
    uint32_t from = 0, to = 0;                                         /* накопичена ділянка [from, to) у секторах */
    for (uint32_t s = 0; s < nsect; s += per) {
        uint32_t n = nsect - s < per ? nsect - s : per;
        uint64_t h = mark(buf + (size_t)s * 512, n * 512), *m = marks[t] ? &marks[t][s / per] : 0;
        if (m && *m == h) continue;
        if (m) *m = 0;                                                 /* доки запис не вдався, вміст невідомий */
        if (to != s) { if (to > from && bd->write(slot_lba(t) + from, to - from, buf + (size_t)from * 512)) return -1; from = s; }
        to = s + n;
    }
    if (to > from && bd->write(slot_lba(t) + from, to - from, buf + (size_t)from * 512)) return -1;
    for (uint32_t s = 0; marks[t] && s < nsect; s += per) if (!marks[t][s / per]) marks[t][s / per] = mark(buf + (size_t)s * 512, (nsect - s < per ? nsect - s : per) * 512);
    return 0;
}

int persist_mount(void) {
    if (!bd) return PST_ENODEV;
    struct superblock sb[2];
    int valid[2], io_err = 0;
    for (int s = 0; s < 2; s++) {
        if (bd->read((uint32_t)s, 1, &sb[s]) != 0) { io_err = 1; valid[s] = 0; continue; }
        valid[s] = hdr_valid(&sb[s]);
    }
    int order[2], n = 0;                                               /* спершу новіший слот */
    if (valid[0] && valid[1]) {
        int first = (int32_t)(sb[1].seq - sb[0].seq) > 0 ? 1 : 0;
        order[n++] = first; order[n++] = 1 - first;
    } else if (valid[0]) order[n++] = 0;
    else if (valid[1]) order[n++] = 1;
    int last_err = io_err ? PST_EIO : PST_ENOFMT;
    for (int i = 0; i < n; i++) {
        int r = try_slot(order[i], &sb[order[i]]);
        if (r == PST_OK) { active = order[i]; seq = sb[order[i]].seq; ready = 1; return PST_OK; }
        last_err = r;
    }
    return last_err;
}

int persist_sync(void) {
    if (!bd) return PST_ENODEV;
    if (!ready) return PST_ENOFMT;
    uint32_t len;
    uint8_t *buf = fs_snapshot(&len, 512);
    if (!buf) return PST_ENOMEM;
    uint32_t nsect = (len + 511) / 512;
    if (nsect > slot_size) { kfree(buf); return PST_ETOOBIG; }
    int t = 1 - active, r = PST_OK;
    struct superblock sb;
    for (unsigned i = 0; i < sizeof sb; i++) ((uint8_t *)&sb)[i] = 0;
    sb.magic = SB_MAGIC; sb.version = slot_first == PERSIST_DATA_START ? SB_VERSION : SB_BIG; sb.start = slot_lba(t); sb.seq = seq + 1; sb.length = len;
    sb.crc = crc32(buf, len);
    if (write_slot(t, buf, nsect) != 0) r = PST_EIO;                    /* 1) дані в неактивний слот */
    else if (bd->write((uint32_t)t, 1, &sb) != 0) r = PST_EIO;          /* 2) комміт: суперблок останнім */
    kfree(buf);
    if (r == PST_OK) { active = t; seq++; }
    return r;
}

int persist_format(uint32_t after) {
    if (!bd) return PST_ENODEV;
    uint8_t zero[512];
    for (int i = 0; i < 512; i++) zero[i] = 0;
    if (bd->write(0, 1, zero) != 0 || bd->write(1, 1, zero) != 0) return PST_EIO;
    ready = 1; active = 1; seq = after;
    int r = persist_sync();                                            /* перший знімок піде в слот 0 */
    if (r != PST_OK) ready = 0;
    return r;
}

int persist_ready(void) { return ready; }
uint32_t persist_seq(void) { return seq; }

const char *persist_strerror(int e) {
    switch (e) {
    case PST_ENODEV: return "no disk";
    case PST_ENOFMT: return "disk is not formatted for Freedom OS";
    case PST_EIO: return "disk I/O error";
    case PST_ESIZE: return "disk too small (need 4 MB)";
    case PST_ENOMEM: return "out of memory";
    case PST_ETOOBIG: return "files do not fit in a slot (2 MB)";
    default: return "unknown error";
    }
}
