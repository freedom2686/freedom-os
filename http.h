#ifndef HTTP_H
#define HTTP_H
#include <stdint.h>
#define URL_MAX 2048
enum { HTTP_OK = 0, HTTP_EURL = -30, HTTP_EPROTO = -32, HTTP_EREDIR = -33 };    /* інші коди - з net.h чи tls.h */

struct url { char host[128]; uint16_t port; int https; char path[URL_MAX]; };       /* path - разом із ?запитом, без #якоря */
int  url_parse(const char *s, struct url *u);                      /* 0 = ok; без "://" вважаємо http */
int  url_join(const char *base, const char *ref, char *out);       /* out[URL_MAX]; 0 = ok */

struct http_resp {
    int status;
    char url[URL_MAX];                   /* остаточна адреса після переадресацій */
    char type[64], charset[24], reason[48];
    char cors[128];                      /* Access-Control-Allow-Origin: кому можна читати відповідь зі скриптів */
    int gzip;                            /* тіло було стиснуте (http_get уже розпакував) */
    uint8_t *body; uint32_t len;         /* body - усередині buf */
    int truncated;                       /* сторінка завелика або з'єднання обірвалось */
    uint8_t *buf;
};
struct http_progress { volatile int abort; volatile int stage; volatile uint32_t bytes; int keep, jar, cors; };    /* stage: 1 DNS, 2 з'єднання, 3 дані; jar: користуватись cookies; cors: запит від fetch() - назвати чужому сайту нашу сторінку (Origin) */
int  http_get(const char *url, struct http_resp *r, struct http_progress *p);   /* після успіху - http_free */
/* post - тип вмісту, '\n', тіло (0 - звичайний GET). page - адреса сторінки, якій це потрібно (0 - адресу обрала людина):
 * чужим сайтам cookies не надсилаємо і від них не беремо */
int  http_request(const char *url, const char *post, const char *page, struct http_resp *r, struct http_progress *p);
void http_free(struct http_resp *r);
void http_idle_close(void);                                        /* закрити збережені з'єднання (http_progress.keep) */
int  http_parse(struct http_resp *r, uint32_t total, char *location);           /* розібрати r->buf[0..total) */
const char *http_strerror(int e);
#endif
