/* Збереження файлової системи на диск без драйвера "справжньої" ФС.
 *
 * Надійність: два слоти (A/B). Новий знімок завжди пишеться у НЕАКТИВНИЙ слот, і лише після
 * цього записується його суперблок (номер версії + CRC32). Якщо живлення зникне посеред запису,
 * суперблок нового слота не спрацює (або CRC не зійдеться), а попередній слот лишається цілим -
 * при завантаженні береться найновіший ПЕРЕВІРЕНИЙ слот. */
#include "persist.h"
#include "fs.h"
#include "mem.h"

#define SB_MAGIC   0x4D445246u           /* "FRDM" */
#define SB_VERSION 1u

struct superblock {
    uint32_t magic, version, seq, length, crc;
    uint8_t pad[512 - 20];
};

static const struct blockdev *bd;
static int ready = 0, active = 0;
static uint32_t seq = 0;

static uint32_t crc32(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ ((c & 1) ? 0xEDB88320u : 0);
    }
    return ~c;
}

static uint32_t slot_lba(int s) { return PERSIST_DATA_START + (uint32_t)s * PERSIST_SLOT_SECTORS; }

int persist_attach(const struct blockdev *dev) {
    if (!dev) return PST_ENODEV;
    if (dev->sectors < PERSIST_MIN_SECTORS) return PST_ESIZE;
    bd = dev; ready = 0;
    return PST_OK;
}

static int hdr_valid(const struct superblock *sb) {
    return sb->magic == SB_MAGIC && sb->version == SB_VERSION &&
           sb->length >= 4 && sb->length <= PERSIST_SLOT_SECTORS * 512u;
}

static int try_slot(int s, const struct superblock *sb) {
    uint32_t nsect = (sb->length + 511) / 512;
    uint8_t *buf = kmalloc(nsect * 512);
    if (!buf) return PST_ENOMEM;
    int r = PST_OK;
    if (bd->read(slot_lba(s), nsect, buf) != 0) r = PST_EIO;
    else if (crc32(buf, sb->length) != sb->crc) r = PST_ENOFMT;       /* знімок пошкоджено/недописано */
    else if (fs_restore(buf, sb->length) != 0) r = PST_ENOFMT;
    kfree(buf);
    return r;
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
    if (nsect > PERSIST_SLOT_SECTORS) { kfree(buf); return PST_ETOOBIG; }
    int t = 1 - active, r = PST_OK;
    struct superblock sb;
    for (unsigned i = 0; i < sizeof sb; i++) ((uint8_t *)&sb)[i] = 0;
    sb.magic = SB_MAGIC; sb.version = SB_VERSION; sb.seq = seq + 1; sb.length = len;
    sb.crc = crc32(buf, len);
    if (bd->write(slot_lba(t), nsect, buf) != 0) r = PST_EIO;           /* 1) дані в неактивний слот */
    else if (bd->write((uint32_t)t, 1, &sb) != 0) r = PST_EIO;          /* 2) комміт: суперблок останнім */
    kfree(buf);
    if (r == PST_OK) { active = t; seq++; }
    return r;
}

int persist_format(void) {
    if (!bd) return PST_ENODEV;
    uint8_t zero[512];
    for (int i = 0; i < 512; i++) zero[i] = 0;
    if (bd->write(0, 1, zero) != 0 || bd->write(1, 1, zero) != 0) return PST_EIO;
    ready = 1; active = 1; seq = 0;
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
