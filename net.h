#ifndef NET_H
#define NET_H
/* Мережа: Ethernet, ARP, IPv4, ICMP, UDP, DHCP, DNS, TCP (лише клієнт).
 * IP-адреси всередині ядра - uint32_t у звичайному порядку: 10.0.2.15 = 0x0A00020F. */
#include <stdint.h>

enum {
    NET_OK = 0, NET_ENOIF = -1, NET_EARP = -2, NET_ETIMEOUT = -3, NET_EREFUSED = -4, NET_ERESET = -5,
    NET_EDNS = -6, NET_EABORT = -7, NET_EBUSY = -8, NET_ENOMEM = -9, NET_EINVAL = -10
};
enum { CFG_NONE, CFG_DISCOVER, CFG_REQUEST, CFG_BOUND, CFG_STATIC };

struct netif {
    int present;
    const char *name, *model;
    uint8_t mac[6];
    int (*send)(const uint8_t *frame, uint32_t len);
    int (*link)(void);
    int link_up;
    uint32_t ip, mask, gw, dns;              /* 0 = немає */
    int cfg;
    uint32_t xid, server, offer, next, tries, bound_at, lease;    /* стан DHCP (час у тіках) */
    uint32_t rx_frames, tx_frames;
};
#define NET_IFS 2
enum { IF_ETH, IF_WLAN };

void net_init(void);                                     /* знайти карту, запустити задачу "net" */
int  net_poll(void);                                     /* обробити вхідні кадри і таймери; >0 = щось було */
void net_idle(void);                                     /* почекати один тік */
struct netif *net_if(int i);                             /* 0, якщо інтерфейсу немає */
struct netif *net_active(void);                          /* інтерфейс з адресою, через який ідемо в мережу */
void net_register(int i, const char *name, const char *model, const uint8_t mac[6],
                  int (*send)(const uint8_t *, uint32_t), int (*link)(void));
void net_unregister(int i);
void net_rx(int i, const uint8_t *frame, uint32_t len);  /* кадр Ethernet від драйвера */
void net_dhcp(int i);                                    /* (пере)запустити DHCP */
void net_static(int i, uint32_t ip, uint32_t mask, uint32_t gw, uint32_t dns);

/* Для симулятора Wi-Fi: його точка доступу - міст у дротову карту */
extern void (*net_wire_tap)(const uint8_t *frame, uint32_t len);
int  net_wire_send(const uint8_t *frame, uint32_t len);
void net_wire_promisc(int on);

/* Блокуючі виклики для задач ядра. abort (може бути 0) - прапорець скасування. */
int  net_resolve(const char *host, uint32_t *ip, volatile int *abort);
/* один датаграмний запит і відповідь на нього (NTP): довжина відповіді або помилка */
int  net_udp_query(uint32_t ip, uint16_t port, const void *req, uint32_t n, void *resp, uint32_t max, uint32_t timeout);
int  net_ping(uint32_t ip, uint32_t *ms, volatile int *abort);
int  tcp_open(uint32_t ip, uint16_t port, volatile int *abort);           /* номер з'єднання або помилка */
int  tcp_send(int c, const void *data, uint32_t len);
int  tcp_recv(int c, void *buf, uint32_t max, uint32_t timeout, volatile int *abort);   /* 0 = кінець потоку */
void tcp_close(int c);

int  ip_parse(const char *s, uint32_t *ip);              /* 1 = це адреса a.b.c.d */
void ip_str(uint32_t ip, char out[16]);
const char *net_strerror(int e);
#endif
