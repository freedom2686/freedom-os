/* Сторінка цілком: HTML -> DOM -> CSS -> розкладка -> скрипти -> події, з підробленою мережею. make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../page.h"
#include "imgs_gen.h"

#ifndef JS_STACK
#define JS_STACK (3u * 1024 * 1024)
#endif
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); if (cur) dump(cur); exit(1); } } while (0)
void *kmalloc(uint32_t n) { return malloc(n ? n : 1); }
void kfree(void *p) { free(p); }

/* ================= підроблена мережа ================= */
struct file { const char *url, *type, *cors; const void *d; uint32_t n; };
static struct file net[32]; static int nnet, gets;
static uint32_t clock_ms; static int scroll_y, stops; static char logbuf[16384];
static void serve(const char *url, const char *type, const void *d, uint32_t n, const char *cors) { net[nnet++] = (struct file){ url, type, cors ? cors : "", d, n ? n : (uint32_t)strlen(d) }; }
int url_join(const char *base, const char *ref, char *out);
static char posted[2048];
static int get(void *u, const char *url, const char *post, struct http_resp *r) {
    (void)u; gets++;
    if (post) snprintf(posted, sizeof posted, "%s", post);
    for (int i = 0; i < nnet; i++) if (!strcmp(net[i].url, url)) {
        memset(r, 0, sizeof *r);
        r->status = 200; strcpy(r->url, url); strcpy(r->type, net[i].type); strcpy(r->cors, net[i].cors);
        r->buf = r->body = malloc(net[i].n + 1); memcpy(r->body, net[i].d, net[i].n); r->len = net[i].n;
        return 0;
    }
    return -5;
}
void http_free(struct http_resp *r) { free(r->buf); r->buf = r->body = 0; r->len = 0; }
static int stop(void *u) { (void)u; return stops && !--stops; }
static uint32_t ms(void *u) { (void)u; return clock_ms += 1; }
static uint32_t now(void *u) { (void)u; return 1767225600; }
static void log_(void *u, int l, const char *s) { (void)u; (void)l; if (strlen(logbuf) + strlen(s) + 2 < sizeof logbuf) { strcat(logbuf, s); strcat(logbuf, "\n"); } }
static const char *err(int e) { (void)e; return "error"; }
static int scr(void *u) { (void)u; return scroll_y; }
static char jar[256];
static void cookie(void *u, const char *url, const char *set, char *o, uint32_t max) { (void)u; (void)url; if (set) snprintf(jar, sizeof jar, "%s", set); else snprintf(o, max, "%s", jar); }
static const struct web_host H = { 0, get, stop, ms, now, log_, err, scr, cookie };

/* ================= помічники ================= */
static struct view *cur; static struct web *W; static int js_on = 1, width = 400;
static void dump(const struct view *v) {
    for (uint32_t i = 0; i < v->n; i++) {
        const struct ditem *q = &v->it[i];
        printf("  %s %d,%d %dx%d c=%08x bg=%08x link=%d z=%d", q->kind == IT_BOX ? "box" : q->kind == IT_TEXT ? "text" : "img", q->x, q->y, q->w, q->h, q->color, q->bg, q->link, q->z);
        if (q->node) printf(" <%s>", q->node->name);
        if (q->kind == IT_TEXT) printf(" \"%.*s\"", (int)q->u.t.len, v->text + q->u.t.off);
        printf("\n");
    }
    printf("  log: %s\n", logbuf);
}
static void draw(void) { struct view *v = web_render(W); if (v) { view_free(cur); cur = v; } }
static void shut(void) { view_free(cur); cur = 0; web_close(W); W = 0; }
static void open_(const char *html) {                        /* відкрити і дочекатися завантаження */
    struct http_resp r; memset(&r, 0, sizeof r);
    if (W) shut();
    strcpy(r.url, "http://site.test/dir/index.html"); r.body = (uint8_t *)(uintptr_t)html; r.len = (uint32_t)strlen(html);
    logbuf[0] = 0; gets = 0;
    W = web_open(&H, &r, width, 300, js_on, (uintptr_t)__builtin_frame_address(0) - JS_STACK);
    if (!W) { printf("FAIL: web_open\n"); exit(1); }
    for (int i = 0; i < 500 && web_step(W); i++) if (i % 3 == 0) draw();
    draw();
    if (!cur) { printf("FAIL: nothing rendered\n"); exit(1); }
}
static const struct ditem *text(const char *s) {              /* елемент, у якому є такий текст */
    uint32_t n = (uint32_t)strlen(s);
    for (uint32_t i = 0; i < cur->n; i++) { const struct ditem *q = &cur->it[i]; if (q->kind == IT_TEXT) for (uint32_t k = 0; k + n <= q->u.t.len; k++) if (!memcmp(cur->text + q->u.t.off + k, s, n)) return q; }
    return 0;
}
static const struct ditem *box(const char *id) { for (uint32_t i = 0; i < cur->n; i++) if (cur->it[i].node && cur->it[i].node->id && !strcmp(cur->it[i].node->id, id) && cur->it[i].kind != IT_TEXT) return &cur->it[i]; return 0; }
static void click(const char *s) { const struct ditem *q = text(s); if (!q) { printf("FAIL: no text '%s' to click\n", s); dump(cur); exit(1); } web_click(W, q->x + 3, q->y + 3); draw(); }
static void type(const char *s) { for (; *s; s++) { char k[2] = { *s, 0 }; web_key(W, k); } draw(); }
static int command(char *arg) { int y = 0, k = web_command(W, arg, 1024, &y); if (k == WC_SCROLL) sprintf(arg, "%d", y); return k; }

/* ================= перевірки ================= */
static void css(void) {
    open_("<style>body{margin:0} .a{color:#f00} #b{color:rgb(0 128 0);font-weight:bold} p.a{color:blue} div > span{color:teal} li:nth-child(2){color:orange} a[href^='http']{color:#123456}"
          ":root{--c:#abcdef} .v{color:var(--c)} .w{color:var(--none, #010203)} .i{color:red!important} @media (max-width:300px){.a{color:black}} @media screen and (min-width:300px){.m{color:lime}} @supports (frob:1){.m{color:black}} @supports (display:grid) and (not (frob:1)){.sup{color:teal}} /* } */ .h:hover,.ok{color:purple}</style>"
          "<p class=a>one<p id=b>two<div><span>three</span></div><ul><li>x<li>four</ul><a href='http://q'>five</a><p class=v>six<p class=w>seven<p class=i style='color:green'>eight<p class=m>nine<p class='a ok'>ten<p class=sup>eleven");
    CHECK(text("one")->color == 0xFF0000FF); CHECK(text("two")->color == 0xFF008000 && (text("two")->u.t.fl & 1)); CHECK(text("three")->color == 0xFF008080); CHECK(text("four")->color == 0xFFFFA500);
    CHECK(text("five")->color == 0xFF123456 && text("five")->link == 0 && text("five")->deco == 1); CHECK(text("six")->color == 0xFFABCDEF); CHECK(text("seven")->color == 0xFF010203); CHECK(text("eight")->color == 0xFFFF0000); CHECK(text("nine")->color == 0xFF00FF00); CHECK(text("ten")->color == 0xFF0000FF && text("eleven")->color == 0xFF008080);
    CHECK(css_media("screen and (min-width: 400px)", 500, 1) && !css_media("print", 500, 1) && css_media("print, (width >= 300px)", 500, 1) && css_media("not print", 5, 1) && css_media("(400px <= width < 600px)", 500, 1) && !css_media("(prefers-color-scheme: dark)", 5, 1));
    uint32_t c; CHECK(css_color("hsl(120, 100%, 25%)", &c) && c == 0xFF008000 && css_color("#abc", &c) && c == 0xFFAABBCC && css_color("rgba(255,0,0,.5)", &c) && c == 0x80FF0000 && !css_color("nope", &c));
    printf("css ok\n");
}
static void boxes(void) {
    open_("<style>*{box-sizing:border-box} body{margin:0} #a{margin:20px 10px;padding:5px;border:2px solid red;background:#eee} #b{width:50%;height:30px;margin:0 auto;background:#ccc} #c{margin-top:30px} #d{width:calc(100% - 40px);max-width:200px;background:pink}</style>"
          "<div id=a>text</div><div id=b></div><div><p id=c>low</p></div><div id=d>d</div>");
    const struct ditem *a = box("a"), *b = box("b");
    CHECK(a->x == 10 && a->y == 20 && a->w == 380 && a->h == 2 * 7 + 18 && a->u.b.w[0] == 2 && a->u.b.c[1] == 0xFFFF0000 && a->bg == 0xFFEEEEEE);
    CHECK(text("text")->x == 17 && text("text")->y == 28); CHECK(b->x == 100 && b->w == 200 && b->h == 30 && b->y == a->y + a->h + 20);
    CHECK(text("low")->y == b->y + 30 + 30 + 1); CHECK(box("d")->w == 200);
    open_("<body style='margin:0;text-align:center'>mid<p style='text-align:right;margin:0'>right</p><span style='background:yellow;padding:0 4px'>hl</span>");
    CHECK(text("mid")->x == (400 - 24) / 2 && text("right")->x == 400 - 40); CHECK(text("hl")->x == 192);
    open_("<style>body{margin:0}#f{float:left;width:100px;height:50px;background:red}#g{float:right;width:60px;height:20px}#o{overflow:hidden;background:#eee}.c{clear:both}</style><div id=f>F</div><div id=g>G</div>wrap words around the float and then go below it when the lines are long enough to need more space here<div id=o>bfc</div><div class=c>after</div>");
    CHECK(text("wrap")->x == 100 && box("g")->x == 340); CHECK(text("after")->y >= 50 && text("after")->x == 0);
    open_("<style>body{margin:0}#r{position:relative;height:100px;margin-left:50px;background:#eee}#p{position:absolute;right:10px;bottom:5px;width:40px;height:20px;background:red}#t{position:absolute;left:50%;top:50%;transform:translate(-50%,-50%);width:100px;height:40px;background:blue}#h{display:none}#v{visibility:hidden}</style><div id=r>R<div id=p></div><div id=t></div></div><div id=h>hidden</div><div id=v>invisible</div>end");
    CHECK(box("p")->x == 350 && box("p")->y == 75); CHECK(box("t")->x == 50 + 175 - 50 && box("t")->y == 30); CHECK(!text("hidden") && text("invisible")->color == 0 && text("end")->y == 119);
    open_("<style>body{margin:0;line-height:26px}sup{line-height:1}.n{white-space:nowrap}</style><p>x<sup>up</sup> <sub>down</sub> <big style='font-size:30px'>B</big></p><div style='width:80px'><a href=q>aaaa bbbb</a>, c</div><div style='width:100px'><span class=n>one two</span> <span class=n>three four</span></div>");
    CHECK(text("up")->y < text("x")->y && text("down")->y > text("x")->y && text("B")->y + 24 == text("x")->y + 13); CHECK(text("bbbb")->y == text(",")->y); CHECK(text("three four")->y > text("one two")->y);
    open_("<body style='margin:0'><table width=100><tr><td>2026-12-20<td>well-known</table>"); CHECK(text("2026-12-20"));
    printf("boxes ok\n");
}
static void flex_grid_table(void) {
    open_("<style>body{margin:0}#f{display:flex;gap:10px;justify-content:space-between}#f div{height:20px;background:#ccc}#g{flex:1}#e{display:flex;flex-direction:column;align-items:center;height:100px;justify-content:center}</style><div id=f><div id=a style='width:50px'></div><div id=g>grow</div><div id=b style='width:70px'></div></div><div id=e><b>centered</b></div>");
    CHECK(box("a")->x == 0 && box("g")->x == 60 && box("g")->w == 400 - 120 - 20 && box("b")->x == 330); CHECK(text("centered")->x == (400 - 64) / 2 && text("centered")->y == 20 + 41 + 1);
    open_("<style>body{margin:0}#f{display:flex;flex-wrap:wrap}#f div{width:150px;height:10px}#n{display:flex}#n div{padding:0 10px}#z{display:flex;align-items:center;height:60px}</style><div id=f><div id=a></div><div id=b></div><div id=c></div></div><div id=n><div id=d>auto</div><div id=e style='margin-left:auto'>pushed</div></div><div id=z><i id=y>m</i></div>");
    CHECK(box("b")->x == 150 && box("c")->x == 0 && box("c")->y == 10); CHECK(box("d")->w == 32 + 20 && box("e")->x == 400 - 48 - 20); CHECK(text("m")->y >= box("z")->y + 20 && text("m")->y <= box("z")->y + 23);
    open_("<style>body{margin:0}#g{display:grid;grid-template-columns:repeat(3,1fr);gap:10px}#k{display:grid;grid-template-columns:100px 1fr}#u{display:grid;grid-template-columns:repeat(auto-fill,minmax(120px,1fr))}</style><div id=g><p id=a>1<p id=b>2<p id=c>3<p id=d style='grid-column:span 2'>4</div><div id=k><b id=e>x</b><b id=f>y</b></div><div id=u><i id=p>q</i><i>w</i><i>e</i><i id=o>r</i></div>");
    CHECK(box("b")->x == 136 && box("b")->w == 126 && box("d")->x == 0 && box("d")->w == 262 && box("d")->y > box("a")->y); CHECK(box("f")->x == 100 && box("f")->w == 300); CHECK(box("p")->w == 133 && box("o")->x == 0);
    open_("<style>body{margin:0}#g{display:grid;grid-template-columns:100px 1fr;grid-template-areas:'h h' 's m' 's f'}#a{grid-area:h}#b{grid-area:s;height:90px}#c{grid-area:m}#d{grid-area:f}#p{display:grid;grid-template-columns:50px 50px 50px}#q{grid-column:3}</style><div id=g><div id=c>main</div><div id=a>head</div><div id=b>side</div><div id=d>foot</div></div><div id=p><div id=q>x</div><div id=r>y</div></div>");
    CHECK(box("a")->x == 0 && box("a")->w == 400 && box("b")->x == 0 && box("c")->x == 100 && box("c")->w == 300 && box("c")->y == box("b")->y && box("c")->y == 18 && box("d")->y == 36 && box("p")->y == 108); CHECK(box("q")->x == 100 && box("r")->x == 0 && box("r")->y > box("q")->y);
    open_("<style>body{margin:0}table{border-collapse:collapse}td{border:1px solid #000;padding:3px}</style><table id=t width=300><tr><th>Name<th>Value<tr><td id=a>alpha<td id=b>1<tr><td colspan=2 id=c>wide cell<tr><td rowspan=2 id=d>tall<td>r1<tr><td id=e>r2</table>");
    CHECK(box("t")->w == 300 && box("a")->x <= 1 && box("b")->x > 60 && box("b")->y == box("a")->y); CHECK(box("c")->w >= 296 && box("d")->h > 40 && box("e")->x == box("b")->x);
    open_("<body style='margin:0'><ul><li>one<li>two<ol start=3><li>three<li>four</ol></ul><dl><dt>t<dd>d</dl><pre>a  b\n  c</pre><hr>x<br><br>y");
    CHECK(text("three")->x > text("one")->x && text("one")->x == 40 && text("3.") && text("4.") && text("3.")->x < text("three")->x && text("3.")->y == text("three")->y); CHECK(text("a  b") && text("  c")->x == 0 && text("  c")->y > text("a  b")->y); CHECK(text("y")->y - text("x")->y == 36);
    open_("<style>body{margin:0}#g{display:grid;grid-template-columns:100px 1fr}#a{grid-row:1/3;position:relative}#i{position:absolute;inset:0;height:100%}#b,#c{height:50px}#h{display:grid;place-items:center;height:90px}#t{display:table}</style><div id=g><div id=a><div id=i></div></div><div id=b></div><div id=c></div></div><div id=h><div id=m style='width:10px;height:10px'></div></div><div id=t>four<div style='display:table-caption'>long caption text</div></div>");
    CHECK(box("a")->h == 100 && box("i")->h == 100 && box("c")->y == 50 && box("c")->x == 100); CHECK(box("m")->y == 100 + 40 && box("m")->x == 195); CHECK(box("t")->w == 32);
    open_("<style>body{margin:0}#w{width:100px}#w a{white-space:nowrap}#r{width:200px;aspect-ratio:2/1}#f{display:flex;min-height:80px;align-items:center}#s{width:60px;overflow:hidden;white-space:nowrap;text-overflow:ellipsis}</style><div id=w><a>aa - bb</a> <a>cc - dd</a></div><div id=r></div><div id=f><b id=x>x</b></div><div id=s>abcdefghijkl</div>");
    CHECK(text("cc - dd")->x == 0 && text("cc - dd")->y == text("aa - bb")->y + 18); CHECK(box("r")->h == 100); CHECK(box("x")->y == 36 + 100 + 31); CHECK(text("abcdef\xE2\x80\xA6") && !text("g"));
    printf("flex, grid, tables, lists ok\n");
}
static void resources(void) {
    nnet = 0;
    serve("http://site.test/dir/s.css", "text/css", ".x{color:#00f}", 0, 0); serve("http://site.test/a.js", "application/javascript", "document.getElementById('o').textContent='from js '+document.currentScript.getAttribute('src'); window.n=1", 0, 0);
    int png = 0, anim = 0; while (strcmp(imgs[png].name, "png RGB")) png++; (void)anim;
    serve("http://site.test/i.png", "image/png", imgs[png].d, imgs[png].n, 0); serve("http://cdn.test/an.gif", "image/gif", anim_gif, sizeof anim_gif, 0); serve("http://site.test/bad.png", "image/png", "not an image", 0, 0);
    serve("http://site.test/data.json", "application/json", "{\"v\":[1,2,3]}", 0, 0); serve("http://other.test/open", "text/plain", "open", 0, "*"); serve("http://other.test/secret", "text/plain", "secret", 0, 0);
    open_("<link rel=stylesheet href=s.css><p class=x id=o>before</p><script src=/a.js></script><script>n++; document.write('<b>written</b>')</script>"
          "<img id=i src=/i.png><img id=s src='/i.png' width=100><img id=g src=//cdn.test/an.gif><img src=/bad.png alt=broken><img src=/none.png onerror=\"this.outerHTML='<i>fallback</i>'\"><div id=bg style=\"background:url(/i.png) no-repeat;width:50px;height:50px\"></div><p id=r></p>"
          "<script>fetch('/data.json').then(r=>r.json()).then(d=>{r.textContent='sum '+d.v.reduce((a,b)=>a+b)+n}); fetch('http://other.test/open').then(r=>r.text()).then(t=>r.title=t); fetch('http://other.test/secret').catch(e=>r.lang='blocked')</script>");
    CHECK(text("from js /a.js")->color == 0xFF0000FF); CHECK(text("written")); CHECK(text("sum 62"));
    const struct ditem *i = 0, *s = 0, *g = 0;
    for (uint32_t k = 0; k < cur->n; k++) if (cur->it[k].kind == IT_IMG) { const char *id = cur->it[k].node->id; if (!strcmp(id, "i")) i = &cur->it[k]; if (!strcmp(id, "s")) s = &cur->it[k]; if (!strcmp(id, "g")) g = &cur->it[k]; }
    CHECK(i && i->w == imgs[png].w && i->h == imgs[png].h && anim_at(i->u.i.a, 0)->px[5] == imgs[png].px[5]); CHECK(s && s->w == 100 && s->h == 100 * imgs[png].h / imgs[png].w); CHECK(g && cur->animated && anim_at(g->u.i.a, 0) != anim_at(g->u.i.a, 15));
    CHECK(text("broken") && text("fallback")); int tile = 0; for (uint32_t k = 0; k < cur->n; k++) tile += cur->it[k].kind == IT_TILE; CHECK(tile == 1);
    CHECK(!strcmp(web_eval(W, "r.title+r.lang+document.images.length+i.naturalWidth"), "openblocked437"));
    CHECK(strstr(logbuf, "CORS"));
    /* data: і захищена сторінка, що просить незахищене */
    open_("<img src='data:image/gif;base64,R0lGODlhAQABAIAAAP8AAAAAACwAAAAAAQABAAACAkQBADs=' width=10 height=10>");
    CHECK(cur->n && cur->it[cur->n - 1].kind == IT_IMG && (anim_at(cur->it[cur->n - 1].u.i.a, 0)->px[0] & 0xFFFFFF) == 0xFF0000);
    printf("styles, scripts, images, fetch ok\n");
}
static void events(void) {
    char a[1024];
    open_("<body style='margin:0'><p id=c>Count: 0</p><button id=b>Add</button><script>let n=0; b.onclick=()=>{c.textContent='Count: '+(++n); c.style.color=n>1?'red':'green'}</script>");
    click("Add"); CHECK(text("Count: 1")->color == 0xFF008000); click("Add"); CHECK(text("Count: 2")->color == 0xFFFF0000);
    open_("<a href='next.html?x=1#y'>go</a> <a href='#sec'>jump</a> <a href=stop.html onclick='return false'>stay</a> <a href=\"javascript:document.title='ran'\">js</a><div style='height:900px'></div><h2 id=sec>Section</h2>");
    click("go"); CHECK(command(a) == WC_NAV && !strcmp(a, "http://site.test/dir/next.html?x=1#y")); click("stay"); CHECK(!command(a));
    click("jump"); CHECK(command(a) == WC_SCROLL && atoi(a) > 800 && command(a) == WC_URL && strstr(a, "#sec")); click("js"); CHECK(!strcmp(cur->title, "ran"));
    open_("<form action=/find><input name=q placeholder=Search id=q><input type=checkbox name=c value=1 id=k><select name=s id=z><option value=a>First<option value=b>Second</select><input type=hidden name=h value='x y'><button>Send</button></form><p id=o></p><script>q.addEventListener('input',()=>o.textContent='typed '+q.value); q.addEventListener('keydown',e=>{if(e.key==='z')e.preventDefault()}); q.onchange=()=>o.title='changed'</script>");
    CHECK(text("Search")); click("Search"); CHECK(web_editing(W)); type("cazt"); CHECK(text("typed cat")); web_key(W, "Backspace"); draw(); CHECK(text("typed ca"));
    web_click(W, box("k")->x + 2, box("k")->y + 2); draw(); click("First"); CHECK(text("Second")); click("Send");
    CHECK(command(a) == WC_NAV && !strcmp(a, "http://site.test/find?q=ca&c=1&s=b&h=x+y")); CHECK(!strcmp(web_eval(W, "o.title"), "changed"));
    click("ca"); web_key(W, "Enter"); CHECK(command(a) == WC_NAV);
    open_("<form method=post action=/login><input name=u value=me><input type=password name=p value='a&b'><button>In</button></form>"); click("In"); CHECK(command(a) == WC_POST && !strcmp(a, "http://site.test/login") && !strcmp(web_post(W), "application/x-www-form-urlencoded\nu=me&p=a%26b"));
    nnet = 0; serve("http://site.test/api", "text/plain", "pong", 0, 0); open_("<p id=t></p><script>document.cookie='k=v'; fetch('/api',{method:'POST',body:JSON.stringify({a:1}),headers:{'Content-Type':'application/json'}}).then(r=>r.text()).then(x=>t.textContent=x+document.cookie)</script>"); CHECK(text("pongk=v") && !strcmp(posted, "application/json\n{\"a\":1}"));
    {   /* стиль прийшов уже після кадру: getComputedStyle має його бачити */
        struct http_resp r; memset(&r, 0, sizeof r); shut(); nnet = 0; serve("http://site.test/late.css", "text/css", "#w{display:none}", 0, 0);
        strcpy(r.url, "http://site.test/"); r.body = (uint8_t *)(uintptr_t)"<div id=w>shown</div><link rel=stylesheet href=/late.css><script>if(getComputedStyle(w).display=='none')w.style.display='block'</script>"; r.len = (uint32_t)strlen((char *)r.body);
        W = web_open(&H, &r, width, 300, 1, (uintptr_t)__builtin_frame_address(0) - JS_STACK); draw(); CHECK(text("shown"));
        while (web_step(W)) { } draw(); CHECK(text("shown"));
    }
    open_("<meta http-equiv=refresh content='0; url=/next'>x"); CHECK(command(a) == WC_NAV && !strcmp(a, "http://site.test/next"));
    open_("<form onsubmit=\"alert('no '+this.elements.length); return false\"><input id=a><button>S</button></form><details><summary>More</summary>secret text</details>"); click("S"); CHECK(command(a) == WC_ALERT && !strcmp(a, "no 2") && !command(a));
    CHECK(!text("secret text")); click("More"); CHECK(text("secret text")); click("More"); CHECK(!text("secret text"));
    open_("<p id=t>wait</p><script>let k=0; setInterval(()=>{t.textContent='tick '+(++k)},100)</script>"); CHECK(text("wait") || text("tick")); clock_ms += 150; int d = web_timers(W); draw(); CHECK(text("tick") && d >= 0 && d <= 100);
    open_("<div id=l></div><script>const items=['a','b']; function render(){l.innerHTML=items.map((x,i)=>`<div class=it data-i=${i}>${x} <b class=del>remove</b></div>`).join('')} l.addEventListener('click',e=>{const d=e.target.closest('.del'); if(d){items.splice(+d.parentNode.dataset.i,1); render()}}); render()</script>");
    CHECK(text("a")); click("remove"); CHECK(!text("a") && text("b")); click("remove"); CHECK(!text("remove"));
    open_("<style>#o{position:absolute;left:0;top:0;width:300px;height:300px;pointer-events:none}#o b{pointer-events:auto;position:absolute;left:0;top:200px;width:50px;height:20px}</style><a id=a href=/x style='display:block;height:30px'>link</a><div id=o><b id=b>B</b></div><script>let t='';document.addEventListener('click',e=>{t+=e.target.id;document.title=t;e.preventDefault()})</script>"); web_click(W, 10, 15); web_click(W, 10, 205); draw(); CHECK(!strcmp(cur->title, "ab"));
    open_("<style id=s></style><div id=w class=k>x</div><script>s.sheet.insertRule('.k{width:77px;height:9px}',0);Promise.resolve().then(()=>{document.title=w.offsetWidth+'x'+w.offsetHeight})</script>"); CHECK(!strcmp(cur->title, "77x9"));
    open_("<div id=w style='width:120px;height:33px'></div><script>document.title=[w.offsetWidth,w.offsetHeight,innerWidth,getComputedStyle(w).display,w.getBoundingClientRect().width].join()</script>"); CHECK(!strcmp(cur->title, "120,33,400,block,120"));
    js_on = 0;
    open_("<noscript>no js here</noscript><script>document.write('bad')</script><a href=x.html>link</a><form action=/f><input type=checkbox name=a id=k><input type=submit value=Go></form>"); CHECK(text("no js here") && !text("bad")); click("link"); CHECK(command(a) == WC_NAV); web_click(W, box("k")->x + 1, box("k")->y + 1); draw(); click("Go"); CHECK(command(a) == WC_NAV && strstr(a, "/f?a=on"));
    js_on = 1;
    printf("events, forms, timers ok\n");
}
static void hard(void) {                                      /* зависання, нескінченні перерозкладки, глибоке вкладення */
    stops = 40; open_("<p>text<script>for(;;);</script><script>document.body.innerHTML='never'</script>"); stops = 0; CHECK(text("text") && !text("never") && strstr(logbuf, "too long"));
    char *b = malloc(400000); strcpy(b, "<p>top"); char *e = b + 6; for (int i = 0; i < 20000; i++) e = stpcpy(e, i % 2 ? "<div>" : "<span>"); strcpy(e, "deep"); open_(b); CHECK(text("top") && text("deep"));
    strcpy(b, ""); e = b; for (int i = 0; i < 300; i++) e = stpcpy(e, "<table><tr><td>"); strcpy(e, "in"); open_(b); CHECK(cur->n);
    strcpy(b, "<style>div div div div div div div div span{color:red}</style>"); e = b + strlen(b); for (int i = 0; i < 150; i++) e = stpcpy(e, "<div><i>x</i>"); open_(b); free(b);
    open_("<script>let d=document.body; for(let i=0;i<400;i++){let n=document.createElement('div'); d.appendChild(n); d=n} d.textContent='bottom'</script>");
    printf("hard cases ok\n");
}
static void fuzz(int rounds) {
    static const char *const bits[] = { "<div", " style='", "'", ">", "</div>", "<p>", "<table>", "<tr>", "<td", " colspan=", " rowspan=", "3", "99999", "-5", "<ul><li>", "<a href=x>", "</a>", "<img src=/i.png", " width=", " height=", "<input", " type=", "checkbox", "<select><option>a", "</select>", "<textarea>", "</textarea>", "<button>", "<form>", "text words here ", "float:left;", "float:right;", "clear:both;",
        "position:absolute;", "position:relative;", "left:", "right:", "top:", "bottom:", "10px;", "50%;", "-20px;", "1e9px;", "auto;", "display:flex;", "display:grid;", "display:table;", "display:table-cell;", "display:inline-block;", "display:inline;", "display:none;", "display:contents;", "flex-wrap:wrap;", "flex-direction:column;", "flex:1;", "grid-template-columns:", "repeat(auto-fill,minmax(1px,1fr));", "1fr 2fr;", "gap:", "width:", "height:", "min-width:", "max-width:", "margin:", "padding:", "border:1px solid;",
        "overflow:hidden;", "calc(", "100% - 3px);", "font-size:", "40px;", "0;", "white-space:nowrap;", "white-space:pre;", "z-index:", "2;", "transform:translate(50%,-9px);", "background:url(/i.png);", "background-size:cover;", "<style>", "</style>", "*{", "}", ".a", "#b", " > ", ":nth-child(2n+1)", ":not(", ")", "@media (", "var(--x)", "--x:", "<script>", "</script>", "document.body.innerHTML+='<b>q</b>'", ";", "<br>", "<hr>", "<h1>", "<details open><summary>", "<pre>\n", "\xD0\x96", "\xE2", "&nbsp;", "&#", "<svg><path/></svg>", "<!--", "-->" };
    nnet = 0; serve("http://site.test/i.png", "image/png", imgs[0].d, imgs[0].n, 0);
    for (int it = 0; it < rounds; it++) {
        char b[2400]; uint32_t n = 0, want = 100 + (uint32_t)rand() % 2000;
        while (n < want) { const char *t = bits[(uint32_t)rand() % (sizeof bits / sizeof bits[0])]; uint32_t k = (uint32_t)strlen(t); if (n + k > sizeof b - 1) break; memcpy(b + n, t, k); n += k; }
        b[n] = 0;
        width = rand() % 5 ? 400 : 20 + rand() % 900; stops = 3000;
        open_(b);
        for (int k = 0; k < 4; k++) { if (rand() % 2) web_click(W, rand() % 400, rand() % 300); else web_key(W, rand() % 2 ? "a" : "Enter"); draw(); }
        web_hover(W, rand() % 400, rand() % 300); web_resize(W, 300, 200); draw(); stops = 0;
        for (uint32_t i = 0; i < cur->n; i++) { const struct ditem *q = &cur->it[i]; CHECK(q->kind != IT_TEXT || q->u.t.off + q->u.t.len <= cur->tn); CHECK(q->link < (int)cur->nl && q->link >= -1); CHECK(q->kind < IT_IMG || q->u.i.a); }
    }
    printf("page: fuzz ok\n");
}
int main(int argc, char **argv) {
    setvbuf(stdout, 0, _IOLBF, 0);
    if (argc > 1) { FILE *f = fopen(argv[1], "rb"); static char b[1 << 22]; if (!f) return 1; b[fread(b, 1, sizeof b - 1, f)] = 0; fclose(f); width = argc > 2 ? atoi(argv[2]) : 780; open_(b); dump(cur); shut(); return 0; }
    srand(11);
    css(); boxes(); flex_grid_table(); resources(); events(); hard(); fuzz(3000);
    shut();
    return 0;
}
