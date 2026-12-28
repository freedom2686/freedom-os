#ifndef HTTP_H
#define HTTP_H
#include <stdint.h>
#define URL_MAX 1024
enum { HTTP_OK = 0, HTTP_EURL = -30, HTTP_EHTTPS = -31, HTTP_EPROTO = -32, HTTP_EREDIR = -33 };    /* інші коди - NET_E* */

struct url { char host[128]; uint16_t port; int https; char path[URL_MAX]; };       /* path - разом із ?запитом, без #якоря */
int  url_parse(const char *s, struct url *u);                      /* 0 = ok; без "://" вважаємо http */
int  url_join(const char *base, const char *ref, char *out);       /* out[URL_MAX]; 0 = ok */

struct http_resp {
    int status;
    char url[URL_MAX];                   /* остаточна адреса після переадресацій */
    char type[64], charset[24], reason[48];
    uint8_t *body; uint32_t len;         /* body - усередині buf */
    int truncated;                       /* сторінка завелика або з'єднання обірвалось */
    uint8_t *buf;
};
struct http_progress { volatile int abort; volatile int stage; volatile uint32_t bytes; };    /* stage: 1 DNS, 2 з'єднання, 3 дані */
int  http_get(const char *url, struct http_resp *r, struct http_progress *p);   /* після успіху - http_free */
void http_free(struct http_resp *r);
int  http_parse(struct http_resp *r, uint32_t total, char *location);           /* розібрати r->buf[0..total) */
const char *http_strerror(int e);
#endif
