#ifndef WIFI_H
#define WIFI_H
/* Клієнт Wi-Fi (802.11 + WPA2-PSK/CCMP). Протокол не залежить від "заліза": драйвер радіо дає лише
 * функції з struct wifi_radio. Драйверів справжніх карт поки немає - є симулятор (wifi_sim.c). */
#include <stdint.h>
#include "crypto.h"

struct wifi_radio {
    const char *name;
    int simulated;
    uint8_t mac[6];
    int  (*tx)(const uint8_t *frame, uint32_t len);            /* кадр 802.11 без FCS */
    void (*set_channel)(int ch);
    int  (*poll)(void (*rx)(const uint8_t *frame, uint32_t len, int signal));   /* signal: 0..100 % */
};

enum { SEC_OPEN, SEC_WPA2, SEC_UNSUPPORTED };
struct wifi_bss {
    uint8_t bssid[6], chan, sec;
    char ssid[33];
    uint8_t rsn[64], rsn_len;                                  /* RSN IE точки: звіряємо з повідомленням 3 */
    int signal;
};
#define WIFI_MAXBSS 16
enum { WS_OFF, WS_IDLE, WS_SCAN, WS_PMK, WS_AUTH, WS_ASSOC, WS_KEYS, WS_UP };
enum { WE_NONE, WE_PASSWORD, WE_TIMEOUT, WE_REJECTED, WE_LOST, WE_NOTFOUND, WE_UNSUPPORTED, WE_BADPASS };

void wifi_attach(const struct wifi_radio *r);
void wifi_detach(void);
int  wifi_poll(void);                                          /* викликає net_poll */
int  wifi_scan(void);                                          /* 0 = сканування почалося */
int  wifi_connect(const char *ssid, const char *pass);         /* 0 = під'єднання почалося; інакше WE_* */
void wifi_disconnect(void);
int  wifi_state(void);
int  wifi_error(void);                                         /* чому не вдалася остання спроба (WE_*) */
const char *wifi_ssid(void);                                   /* мережа, до якої під'єднані чи під'єднуємось */
const struct wifi_radio *wifi_radio(void);
int  wifi_bss_count(void);
const struct wifi_bss *wifi_bss_get(int i);
const char *wifi_state_name(int s);
const char *wifi_error_name(int e);

/* Симулятор: дві вигадані точки доступу в пам'яті ядра, міст у дротову мережу */
#define SIM_SSID "Freedom-Sim"
#define SIM_PASS "freedom123"
#define SIM_OPEN "Freedom-Sim-Open"
int  wifi_sim_start(void);                                     /* 0 = ok */
void wifi_sim_stop(void);
int  wifi_sim_running(void);

/* ---- спільне для клієнта і симулятора ---- */
#define WIFI_MAXFRAME 1700
extern const uint8_t wifi_rsn_ie[22];                          /* WPA2-PSK, CCMP/CCMP */
uint32_t ccmp_seal(const struct aes128 *k, uint64_t pn, int keyid, uint8_t *f, uint32_t hdr, uint32_t body);   /* нова довжина кадру */
int  ccmp_open(const struct aes128 *k, uint8_t *f, uint32_t hdr, uint32_t len, uint64_t *pn);   /* довжина тіла (з f + hdr) або -1 */
void wpa_ptk(const uint8_t pmk[32], const uint8_t *aa, const uint8_t *spa, const uint8_t *an, const uint8_t *sn, uint8_t ptk[48]);
uint32_t eapol_key(uint8_t *out, uint32_t info, uint64_t replay, const uint8_t *nonce, const uint8_t *kck, const uint8_t *data, uint32_t dlen);
int  eapol_mic_ok(const uint8_t *e, uint32_t len, const uint8_t *kck);
#define EAPOL_KEY_LEN 99u
enum { KI_VER = 2, KI_PAIR = 8, KI_INSTALL = 0x40, KI_ACK = 0x80, KI_MIC = 0x100, KI_SECURE = 0x200, KI_ENC = 0x1000 };
#endif
