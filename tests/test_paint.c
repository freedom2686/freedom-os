/* Малювання і SVG: пікселі простих фігур, справжні шрифти, а далі - випадкові сторінки й пошкоджені SVG. make test */
#define main page_main
#include "test_page.c"
#undef main
#include "../paint.h"
#include "../svg.h"
#include "../text.h"

#define PW 400
#define PH 300
static uint32_t px[PW * PH];
static void paint(int ox, int oy) {
    struct surf s = { px, PW, 0, 0, PW, PH };
    for (int i = 0; i < PW * PH; i++) px[i] = cur->bg & 0xFFFFFF;
    view_paint(&s, cur, ox, oy, -1, 0);
}
static uint32_t at(int x, int y) { return px[y * PW + x]; }
static int near(uint32_t a, uint32_t b, int d) { for (int s = 0; s < 24; s += 8) if (abs((int)(a >> s & 255) - (int)(b >> s & 255)) > d) return 0; return 1; }

static void svg(void) {
    int w, h; struct bitmap *b;
#define DRAW(s, W, H) (b = svg_draw((const uint8_t *)(s), (uint32_t)strlen(s), W, H))
#define P(x, y) (b->px[(y) * b->w + (x)])
    CHECK(!svg_size((const uint8_t *)"<?xml version='1.0'?><!-- a > b --><svg xmlns='x' viewBox='0 0 24 12' width='48'>", 82, &w, &h) && w == 48 && h == 24);
    CHECK(svg_size((const uint8_t *)"<html><svg viewBox='0 0 1 1'>", 29, &w, &h));
    CHECK(DRAW("<svg viewBox='0 0 10 10'><rect x='2' y='2' width='6' height='6' fill='#f00'/></svg>", 20, 20)); CHECK(P(10, 10) == 0xFFFF0000 && P(4, 4) == 0xFFFF0000 && !P(3, 3) && !P(16, 16)); bm_unref(b);
    CHECK(DRAW("<svg viewBox='0 0 10 10'><style>.a{fill:none;stroke:#00f;stroke-width:2}</style><path class='a' d='M1 5h8'/></svg>", 100, 100)); CHECK(P(50, 50) == 0xFF0000FF && P(50, 41) >> 24 && !P(50, 38) && !P(5, 50) && P(12, 50)); bm_unref(b);
    /* коло двома дугами: площа і центр; прапорці без пробілів */
    CHECK(DRAW("<svg viewBox='0 0 20 20'><path d='M2 10a8 8 0 1016 0a8 8 0 10-16 0z'/></svg>", 100, 100)); long area = 0; for (int i = 0; i < 10000; i++) area += b->px[i] >> 24; CHECK(labs(area / 255 - 5026) < 40 && P(50, 50) >> 24 == 255 && !P(12, 12)); bm_unref(b);
    CHECK(DRAW("<svg viewBox='0 0 10 10'><defs><linearGradient id='g'><stop offset='0' stop-color='#000'/><stop offset='100%' stop-color='#fff'/></linearGradient><g id='q'><rect width='10' height='5' fill='url(#g)'/></g></defs><use href='#q' y='5'/></svg>", 100, 100));
    CHECK(!P(50, 40) && near(P(2, 70), 0x050505, 8) && near(P(50, 70), 0x808080, 8) && near(P(97, 70), 0xF9F9F9, 8)); bm_unref(b);
    CHECK(DRAW("<svg viewBox='0 0 10 10' fill='#123456'><g transform='translate(5 5) rotate(90) scale(.5)'><rect x='-4' y='-1' width='8' height='2' opacity='.5'/></g></svg>", 100, 100)); CHECK((P(50, 35) & 0xFFFFFF) == 0x123456 && abs((int)(P(50, 35) >> 24) - 127) < 3 && !P(35, 50)); bm_unref(b);
    CHECK(DRAW("<svg viewBox='0 0 10 10'><use href='#a'/><g id='a'><use href='#b'/></g><g id='b'><use href='#a'/></g></svg>", 10, 10)); bm_unref(b);      /* цикл посилань */
    printf("svg ok\n");
}
static void look(void) {
    nnet = 0; width = PW;
    open_("<style>body{margin:0;background:#fff}#a{position:absolute;left:20px;top:20px;width:100px;height:60px;background:#0000ff;border-radius:20px;border:4px solid #ff0000}#b{position:absolute;left:200px;top:20px;width:100px;height:60px;background:linear-gradient(to right,#000,#fff)}"
          "#c{position:absolute;left:20px;top:150px;width:80px;height:40px;background:#0a0;opacity:.5}#d{position:absolute;left:200px;top:150px;width:80px;height:40px;background:#fff;box-shadow:0 0 20px #000}#e{position:absolute;left:300px;top:150px;width:60px;height:60px;overflow:hidden;border-radius:50%}#e div{height:60px;background:#f0f}</style>"
          "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e><div></div></div>");
    paint(0, 0);
    CHECK(at(70, 50) == 0x0000FF && at(70, 21) == 0xFF0000 && at(21, 21) == 0xFFFFFF && at(127, 86) == 0xFFFFFF && at(21, 50) == 0xFF0000);
    CHECK(near(at(202, 50), 0x050505, 8) && near(at(250, 50), 0x808080, 6) && near(at(297, 50), 0xFAFAFA, 8)); CHECK(near(at(50, 170), 0x7FD47F, 3));
    CHECK(at(240, 170) == 0xFFFFFF && (at(240, 146) & 255) < 200 && (at(240, 135) & 255) > (at(240, 146) & 255) && at(240, 125) == 0xFFFFFF); CHECK(at(330, 180) == 0xFF00FF && at(302, 152) == 0xFFFFFF);
    open_("<style>body{margin:0;font-size:20px;color:#000}p::before{content:'\\201C' attr(x);color:#f00}</style><p x=Ж>слово"); CHECK(text("\xE2\x80\x9C\xD0\x96")->color == 0xFFFF0000 && text("слово")->x >= 18);
    paint(0, 0); int red = 0, black = 0; for (int i = 0; i < PW * PH; i++) { red += px[i] == 0xFF0000; black += px[i] == 0; } CHECK(red > 20 && black > 60);
    open_("<body style='margin:0;color:#00f'><svg width=40 height=40 viewBox='0 0 4 4'><path fill=currentColor d='M0 0h4v4H0z'/></svg>"); paint(0, 0); CHECK(at(20, 20) == 0x0000FF && at(45, 20) == 0xFFFFFF);
    printf("painting ok\n");
}
static void fuzz_svg(void) {
    static const char *const bits[] = { "<svg viewBox='0 0 24 24'>", "<path d='", "<rect ", "<circle ", "<g ", "</g>", "<use href='#a'/>", "<use xlink:href='#b' ", "id='a' ", "id='b' ", "'", "/>", ">", " ", "M", "m", "l", "h", "v", "c", "s", "q", "t", "a", "A", "z", "0", "1", "-3", "4.5", ".25", "1e9", "-1e30", "1e-9", "99999999999", ",", "x='", "y='", "width='", "height='", "r='", "cx='",
        "rx='", "transform='", "rotate(", "scale(", "matrix(", "translate(", "skewX(90", ")", "fill='url(#g)' ", "fill='none' ", "stroke='red' ", "stroke-width='", "stroke-linecap='round' ", "stroke-linejoin='round' ", "<linearGradient id='g'>", "</linearGradient>", "<radialGradient id='g' ", "<stop offset='", "stop-color='red'", "gradientUnits='userSpaceOnUse' ", "gradientTransform='", "<style>*{fill:red}</style>", "<polygon points='", "<ellipse ", "<symbol id='a' viewBox='0 0 1 1'>", "</symbol>", "<svg>", "</svg>", "opacity='.5' ", "<defs>", "</defs>", "preserveAspectRatio='xMinYMax slice' " };
    for (int it = 0; it < 6000; it++) {
        char b[1500]; uint32_t n = (uint32_t)sprintf(b, "<svg viewBox='0 0 24 24'>"), want = (uint32_t)rand() % 1300;
        while (n < want) { const char *t = bits[(uint32_t)rand() % (sizeof bits / sizeof bits[0])]; uint32_t k = (uint32_t)strlen(t); if (n + k > sizeof b - 1) break; memcpy(b + n, t, k); n += k; }
        uint8_t *e = malloc(n); memcpy(e, b, n); int w, h; svg_size(e, n, &w, &h);      /* рівно n байтів: видно вихід за межі */
        struct bitmap *q = svg_draw(e, n, 1 + rand() % 60, 1 + rand() % 60);
        bm_unref(q); free(e);
    }
    printf("svg: fuzz ok\n");
}
static void fuzz_paint(void) {
    static const char *const pr[] = { "border-radius:", "box-shadow:", "background:linear-gradient(", "background:radial-gradient(circle at ", "opacity:", "border:", "transform:rotate(45deg);", "overflow:hidden;", "overflow:auto;", "object-fit:cover;", "aspect-ratio:", "letter-spacing:", "text-align:justify;", "white-space:nowrap;", "text-overflow:ellipsis;", "-webkit-line-clamp:2;", "font-size:", "font-family:monospace;", "font-weight:bold;", "display:grid;", "display:flex;", "grid-template-columns:min-content auto 1fr;", "grid-template-rows:", "grid-row:1/3;", "grid-column:span 2;", "align-items:center;", "justify-content:center;", "height:", "width:", "min-height:", "position:absolute;", "position:relative;", "inset:0;", "background-size:", "mask:url(/i.png);", "margin:", "padding:", "display:table;", "display:table-cell;", "background:url(/i.png);",
        "5px;", "50%;", "0;", "-3px;", "16/9;", "9999px;", "1px dashed red;", "3px dotted #00f8;", "0 4px 12px rgba(0,0,0,.4);", "red,blue 20%,#0000);", "10% 10%,#fff,#000 90%);", ".3;", "40px;", "200px;" };
    static const char *const tg[] = { "<div", "<p", "<span", "<img src=/i.png", "<button", "<svg viewBox='0 0 9 9'><path d='M1 1h5v5z'/></svg><b", "<input value=text", "</div>", "</span>", "text слово ", "<h1", "<ul><li", "<table><tr><td", "</table>" };
    serve("http://site.test/i.png", "image/png", imgs[0].d, imgs[0].n, 0);
    js_on = 0;
    for (int it = 0; it < 2500; it++) {
        char b[3000] = "<style>div::before{content:'x';", c[80]; uint32_t n = (uint32_t)strlen(b), want = 200 + (uint32_t)rand() % 2300; int open = 1;
#define ADD(s) do { const char *t_ = (s); uint32_t k_ = (uint32_t)strlen(t_); if (n + k_ < sizeof b - 1) { memcpy(b + n, t_, k_); n += k_; b[n] = 0; } } while (0)
        while (n < want) {
            if (open) { ADD(pr[(uint32_t)rand() % (sizeof pr / sizeof pr[0])]); if (rand() % 6 == 0) { ADD(b[31] && n > 200 && !strstr(b, "</style>") ? "}</style>" : "'>"); open = 0; } }
            else { const char *t = tg[(uint32_t)rand() % (sizeof tg / sizeof tg[0])]; ADD(t); if (t[0] == '<' && t[1] != '/') { sprintf(c, " id=n%d style='", rand() % 5); ADD(c); open = 1; } }
        }
        width = rand() % 4 ? 400 : 60 + rand() % 900;
        open_(b);
        for (int k = 0; k < 3; k++) paint(-(rand() % 200), -(rand() % (cur->h + 1)));
        for (uint32_t i = 0; i < cur->n; i++) { const struct ditem *q = &cur->it[i]; CHECK(q->kind < IT_IMG || q->u.i.a); CHECK(q->kind != IT_TEXT || q->u.t.off + q->u.t.len <= cur->tn); }
    }
    js_on = 1;
    printf("painting: fuzz ok\n");
}
int main(void) {
    setvbuf(stdout, 0, _IOLBF, 0); srand(5);
    svg(); look(); fuzz_svg(); fuzz_paint();
    shut(); txt_flush();
    return 0;
}
