/* Інтеграційний тест: tls.c проти СПРАВЖНІХ сайтів через звичайні сокети Windows (не частина make test -
 * потребує інтернету; запускається вручну для перевірки перед спробою в самому ядрі). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <time.h>
#include "../tls.h"
#include "../net.h"

uint32_t clock_now_unix(void) { return (uint32_t)time(0); }

static SOCKET socks[4];

int tcp_open(uint32_t ip, uint16_t port, volatile int *abort) {
    (void)abort;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in addr; memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET; addr.sin_port = htons((u_short)port);
    addr.sin_addr.s_addr = htonl(ip);
    if (connect(s, (struct sockaddr *)&addr, sizeof addr) != 0) { closesocket(s); return -1; }
    for (int i = 0; i < 4; i++) if (!socks[i]) { socks[i] = s; return i; }
    closesocket(s);
    return -1;
}
int tcp_send(int c, const void *buf, uint32_t n) {
    const char *p = buf;
    uint32_t sent = 0;
    while (sent < n) {
        int k = send(socks[c], p + sent, (int)(n - sent), 0);
        if (k <= 0) return -1;
        sent += (uint32_t)k;
    }
    return 0;
}
int tcp_recv(int c, void *buf, uint32_t max, uint32_t timeout, volatile int *abort) {
    (void)timeout; (void)abort;
    int r = recv(socks[c], buf, (int)max, 0);
    return r < 0 ? -1 : r;
}
void tcp_close(int c) { if (socks[c]) { closesocket(socks[c]); socks[c] = 0; } }
int net_resolve(const char *host, uint32_t *ip, volatile int *abort) {
    (void)abort;
    struct addrinfo hints; memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    struct addrinfo *res;
    if (getaddrinfo(host, 0, &hints, &res)) return -1;
    *ip = ntohl(((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(res);
    return 0;
}
const char *net_strerror(int e) { (void)e; return "network error"; }

static int fetch(const char *host, const char *path) {
    uint32_t ip;
    volatile int ab = 0;
    if (net_resolve(host, &ip, &ab)) { printf("%s: DNS FAILED\n", host); return 1; }
    int c = tls_open(ip, 443, host, &ab);
    if (c < 0) { printf("%s: tls_open FAILED (%d: %s)\n", host, c, tls_strerror(c)); return 1; }
    char req[512];
    snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\nUser-Agent: test\r\n\r\n", path, host);
    if (tls_send(c, req, (uint32_t)strlen(req))) { printf("%s: send failed\n", host); tls_close(c); return 1; }
    char buf[4096];
    int total = 0, n;
    while ((n = tls_recv(c, buf, sizeof buf - 1, 500, &ab)) > 0) total += n;
    tls_close(c);
    buf[0] = 0;
    printf("%s: OK, received %d bytes total (recv result at end: %d)\n", host, total, n);
    return total > 0 ? 0 : 1;
}

int main(void) {
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    int fails = 0;
    fails += fetch("www.debian.org", "/");               /* RSA-SHA256 chain -> ISRG Root YR */
    fails += fetch("en.wikipedia.org", "/wiki/Main_Page"); /* P-256 leaf, ECDSA-SHA384 CAs -> ISRG Root YE (P-384) */
    fails += fetch("www.google.com", "/");                 /* RSA-SHA384 CA -> GTS Root R1 */
    fails += fetch("www.apple.com", "/");                  /* -> DigiCert Global Root G2 */
    fails += fetch("www.amazon.com", "/");                 /* -> Amazon Root CA 1 */
    fails += fetch("www.microsoft.com", "/");               /* -> Microsoft RSA Root CA 2017 */
    fails += fetch("www.github.com", "/");
    fails += fetch("www.python.org", "/");                  /* -> GlobalSign */
    fails += fetch("example.com", "/");
    WSACleanup();
    printf(fails ? "\n%d SITE(S) FAILED\n" : "\nALL SITES OK\n", fails);
    return fails;
}
