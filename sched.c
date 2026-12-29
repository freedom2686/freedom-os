/* Витісняюча багатозадачність і процеси користувача.
 * Контекст задачі = кадр переривання на її стеку ядра. Таймер (IRQ0) або системний виклик
 * викликає pick_next(), яка повертає стек наступної задачі; isr_common завантажує його в RSP
 * і робить iretq - це і є перемикання. Для процесів ring 3 додатково перемикаємо CR3
 * (власний адресний простір) і TSS.rsp0 (стек ядра для наступного переривання). */
#include "sched.h"
#include "mem.h"

static struct task tasks[MAX_TASKS];
static int cur = 0;
volatile int sched_shell_idle = 0;
static uint32_t now = 0;
static int urgent_id = -1;            /* задача, яку розбудила термінова подія: піде поза чергою */
static uintptr_t kernel_cr3 = 0, active_cr3 = 0;

/* ---------- статус-бар ---------- */
extern void con_set(int x, int y, uint32_t cp, uint8_t attr);   /* kernel.c: тіньова консоль */
#define SLOT_W 10
#define SLOT_X 16
#define BAR_ATTR 0x1F

void bar_fill(uint8_t attr) {
    for (int i = 0; i < 80; i++) con_set(i, 0, ' ', attr);
}
void bar_put(int col, const char *s, uint8_t attr) {
    while (*s && col < 80) con_set(col++, 0, (uint8_t)*s++, attr);
}
static int slot_col(int id) { return SLOT_X + (id - 1) * SLOT_W; }
static void slot_clear(int id) {
    if (id < 1 || slot_col(id) + SLOT_W > 80) return;
    for (int i = 0; i < SLOT_W; i++) con_set(slot_col(id) + i, 0, ' ', BAR_ATTR);
}
static void slot_text(int id, char tag, const char *txt, uint8_t attr) {
    char b[SLOT_W + 1];
    int n = 0;
    if (slot_col(id) + SLOT_W > 80) return;              /* у статус-барі місце лише для перших шести */
    b[n++] = ' '; b[n++] = tag; b[n++] = (char)('0' + id); b[n++] = ':';
    while (*txt && n < SLOT_W) b[n++] = *txt++;
    while (n < SLOT_W) b[n++] = ' ';
    b[n] = 0;
    bar_put(slot_col(id), b, attr);
}
static void slot_num(int id, char tag, uint32_t v, uint8_t attr) {
    char d[8]; int k = 0;
    v %= 1000000;
    if (!v) d[k++] = '0';
    while (v) { d[k++] = (char)('0' + v % 10); v /= 10; }
    char t[8]; int n = 0;
    while (k) t[n++] = d[--k];
    t[n] = 0;
    slot_text(id, tag, t, attr);
}

static void set_name(struct task *t, const char *name) {
    int n = 0;
    while (name[n] && n < 11) { t->name[n] = name[n]; n++; }
    t->name[n] = 0;
}

static void init_fds(struct task *t) {
    for (int i = 0; i < MAX_FDS; i++) { t->fds[i].node = -1; t->fds[i].pos = 0; t->fds[i].mode = 0; }
    t->cwd = 0;
}

/* ---------- FPU ---------- */
/* Ядро збирається без SSE, тому перериванням регістри зберігати не треба - досить перемикати їх разом із задачею.
 * Користуються ними рушій JavaScript (числа double) і програми ring 3. */
static uint8_t fpu_clean[512] __attribute__((aligned(16)));

static void fpu_init(void) {
    uint64_t v; uint32_t mxcsr = 0x1F80;                 /* усі винятки замасковано */
    __asm__ volatile("mov %%cr0, %0" : "=r"(v));
    v = (v & ~(uint64_t)0xC) | 0x22;                     /* EM = TS = 0, MP = NE = 1 */
    __asm__ volatile("mov %0, %%cr0" : : "r"(v));
    __asm__ volatile("mov %%cr4, %0" : "=r"(v));
    v |= 0x600;                                          /* OSFXSR + OSXMMEXCPT */
    __asm__ volatile("mov %0, %%cr4" : : "r"(v));
    __asm__ volatile("fninit\n ldmxcsr %0" : : "m"(mxcsr));
    __asm__ volatile("fxsave %0" : "=m"(fpu_clean));
}
static void fpu_reset(struct task *t) { for (int i = 0; i < 512; i++) t->fpu[i] = fpu_clean[i]; }

/* ---------- планувальник ---------- */
void sched_init(void) {
    fpu_init();
    for (int i = 0; i < MAX_TASKS; i++) {
        tasks[i].state = T_UNUSED; tasks[i].cr3 = 0; tasks[i].is_user = 0; tasks[i].stack = 0;
        init_fds(&tasks[i]);
    }
    tasks[0].state = T_READY;
    set_name(&tasks[0], "shell");
    cur = 0;
    kernel_cr3 = paging_cr3();
    active_cr3 = kernel_cr3;
}

/* tick=1: виклик з таймера (рахуємо час); tick=0: перемикання з системного виклику */
static uintptr_t pick_next(uintptr_t cur_rsp, int tick) {
    if (tick) { now++; tasks[cur].runtime++; }
    tasks[cur].rsp = cur_rsp;
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].state == T_SLEEPING && (int32_t)(now - tasks[i].wake) >= 0)
            tasks[i].state = T_READY;
    int next = -1;
    for (int k = 1; k <= MAX_TASKS; k++) {            /* round-robin */
        int i = (cur + k) % MAX_TASKS;
        if (tasks[i].state != T_READY) continue;
        if (next < 0) next = i;
        if (i == 0 && sched_shell_idle) continue;
        next = i;
        break;
    }
    if (urgent_id >= 0 && tasks[urgent_id].state == T_READY) next = urgent_id;
    urgent_id = -1;
    if (next >= 0 && next != cur) {
        __asm__ volatile("fxsave %0" : "=m"(tasks[cur].fpu));
        cur = next;
        __asm__ volatile("fxrstor %0" : : "m"(tasks[cur].fpu));
    }
    struct task *t = &tasks[cur];
    if (t->is_user) tss_set_rsp0(t->kstack_top);      /* куди CPU переключиться при перериванні з ring 3 */
    uintptr_t want = t->cr3 ? t->cr3 : kernel_cr3;
    if (want && want != active_cr3) { paging_switch(want); active_cr3 = want; }
    return t->rsp;                                    /* шелл завжди READY, тож є куди повернутись */
}

uintptr_t schedule(uintptr_t cur_rsp) { return pick_next(cur_rsp, 1); }
uintptr_t sched_yield_rsp(uintptr_t rsp) { return pick_next(rsp, 0); }
uint32_t sched_now(void) { return now; }
uintptr_t sched_cur_cr3(void) { return tasks[cur].cr3; }

uintptr_t sched_exit_current(uintptr_t rsp) {
    slot_clear(cur);
    tasks[cur].state = T_ZOMBIE;
    return pick_next(rsp, 0);
}

void sched_wake(int id, int urgent) {
    if (id < 1 || id >= MAX_TASKS) return;
    uint32_t f = irq_save();
    if (tasks[id].state == T_SLEEPING) tasks[id].state = T_READY;
    else tasks[id].wake_pending = 1;
    if (urgent && id != cur) urgent_id = id;
    irq_restore(f);
}
uintptr_t sched_irq_exit(uintptr_t rsp) { return urgent_id >= 0 ? pick_next(rsp, 0) : rsp; }

uintptr_t sched_sleep_current(uintptr_t rsp, uint32_t ticks) {
    if (tasks[cur].wake_pending) { tasks[cur].wake_pending = 0; return rsp; }
    tasks[cur].wake = now + ticks;
    tasks[cur].state = T_SLEEPING;
    return pick_next(rsp, 0);
}

uintptr_t sched_wait_key(uintptr_t rsp) {
    tasks[cur].state = T_WAITKEY;
    return pick_next(rsp, 0);
}

/* Викликається з обробника клавіатури: клавішу отримує перший процес, що чекає на неї.
 * Результат getc() кладемо прямо в збережений RAX процесу - повторювати виклик не треба. */
int sched_deliver_key(char c) {
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state != T_WAITKEY) continue;
        ((struct regs *)tasks[i].rsp)->rax = (uint8_t)c;
        tasks[i].state = T_READY;
        return 1;
    }
    return 0;
}

struct task *sched_cur_task(void) { return &tasks[cur]; }

int task_current(void) { return cur; }

static void task_exit(void) {                         /* сюди потрапляє задача ядра, що повернулась з fn */
    uint32_t f = irq_save();
    slot_clear(cur);
    tasks[cur].state = T_ZOMBIE;
    irq_restore(f);
    for (;;) __asm__ volatile("hlt");
}

int task_create(const char *name, void (*fn)(void *), void *arg) { return task_create_big(name, fn, arg, STACK_SIZE); }
int task_create_big(const char *name, void (*fn)(void *), void *arg, uint32_t size) {      /* size кратний 16 */
    uint32_t f = irq_save();
    int id = -1;
    for (int i = 1; i < MAX_TASKS; i++) if (tasks[i].state == T_UNUSED) { id = i; break; }
    if (id < 0) { irq_restore(f); return -2; }
    uint8_t *stack = kmalloc(size);
    if (!stack) { irq_restore(f); return -2; }

    uint64_t *top = (uint64_t *)(stack + size);
    *--top = (uintptr_t)task_exit;                    /* адреса повернення fn */
    struct regs *r = (struct regs *)(stack + size - 16) - 1;
    uint64_t *w = (uint64_t *)r;
    for (unsigned i = 0; i < sizeof(*r) / 8; i++) w[i] = 0;
    r->rdi = (uintptr_t)arg;                          /* перший аргумент fn */
    r->rip = (uintptr_t)fn;
    r->cs = 0x08;
    r->rflags = 0x202;                                /* IF=1: задача сама витісняється таймером */
    r->rsp = (uintptr_t)top;                          /* як одразу після call: RSP % 16 == 8 */
    r->ss = 0x10;

    struct task *t = &tasks[id];
    t->stack = stack; t->rsp = (uintptr_t)r; t->wake = 0; t->wake_pending = 0; t->runtime = 0;
    t->kstack_top = (uintptr_t)(stack + size);
    t->cr3 = 0; t->is_user = 0;
    init_fds(t); fpu_reset(t);
    set_name(t, name);
    t->state = T_READY;
    irq_restore(f);
    return id;
}

/* Створити процес ring 3 з плаского двійкового образу: він завантажується за адресою
 * USER_BASE у власному адресному просторі, стек - на вершині вікна. */
int task_create_user(const char *name, const uint8_t *img, uint32_t size, int cwd, const char *args) {
    if (size == 0 || size > USER_MAX_IMAGE) return -3;
    uint32_t f = irq_save();
    int id = -1;
    for (int i = 1; i < MAX_TASKS; i++)
        if (tasks[i].state == T_UNUSED) { id = i; tasks[i].state = T_NEW; break; }
    irq_restore(f);
    if (id < 0) return -2;

    uint8_t *kstack = kmalloc(STACK_SIZE);
    uintptr_t dir = paging_new_space();
    int ok = kstack && dir;
    uintptr_t pages = (size + FRAME_SIZE - 1) / FRAME_SIZE + 1;   /* +1 сторінка про запас (.bss) */
    for (uintptr_t i = 0; ok && i < pages; i++) {
        uintptr_t fr = pmm_alloc();
        if (!fr) { ok = 0; break; }
        uint8_t *pg = (uint8_t *)fr;
        for (uint32_t j = 0; j < FRAME_SIZE; j++) {
            uintptr_t k = i * FRAME_SIZE + j;
            pg[j] = k < size ? img[k] : 0;
        }
        if (paging_map_in(dir, USER_BASE + i * FRAME_SIZE, fr, PAGE_WRITE | PAGE_USER) != 0) {
            pmm_free(fr); ok = 0;
        }
    }
    for (uintptr_t i = 1; ok && i <= USER_STACK_PAGES; i++) {
        uintptr_t fr = pmm_alloc();
        if (!fr) { ok = 0; break; }
        uint8_t *pg = (uint8_t *)fr;
        for (uint32_t j = 0; j < FRAME_SIZE; j++) pg[j] = 0;
        if (i == 1 && args) {                         /* аргументи програми - на вершині стека */
            char *dst = (char *)pg + FRAME_SIZE - 256;
            for (int k = 0; k < 255 && args[k]; k++) dst[k] = args[k];
        }
        if (paging_map_in(dir, USER_END - i * FRAME_SIZE, fr, PAGE_WRITE | PAGE_USER) != 0) {
            pmm_free(fr); ok = 0;
        }
    }
    if (!ok) {
        if (dir) paging_destroy_space(dir);
        if (kstack) kfree(kstack);
        tasks[id].state = T_UNUSED;
        return -2;
    }

    /* Початковий кадр: те, що CPU поклав би при перериванні з ring 3. iretq "поверне" нас у програму. */
    struct regs *r = (struct regs *)(kstack + STACK_SIZE) - 1;
    uint64_t *w = (uint64_t *)r;
    for (unsigned i = 0; i < sizeof(*r) / 8; i++) w[i] = 0;
    r->cs = 0x1B;                                     /* код користувача, RPL=3 */
    r->rip = USER_BASE;
    r->rflags = 0x202;                                /* IF=1, IOPL=0 */
    r->rsp = USER_ARGS - 8;                           /* стек росте вниз від рядка аргументів; RSP % 16 == 8, як після call */
    r->ss = 0x23;                                     /* дані користувача */

    f = irq_save();
    struct task *t = &tasks[id];
    t->stack = kstack; t->rsp = (uintptr_t)r; t->wake = 0; t->wake_pending = 0; t->runtime = 0;
    t->kstack_top = (uintptr_t)(kstack + STACK_SIZE);
    t->cr3 = dir; t->is_user = 1;
    init_fds(t); fpu_reset(t);
    t->cwd = cwd;
    set_name(t, name);
    slot_text(id, 'P', t->name, 0x3F);
    t->state = T_READY;
    irq_restore(f);
    return id;
}

/* Через системний виклик sleep: він одразу віддає процесор іншим, а не чекає кінця кванта.
 * Шелл (задача 0) спати не можна - він завжди має бути готовий. */
void task_sleep(uint32_t ticks) {
    uint64_t n = 3;
    __asm__ volatile("int $0x80" : "+a"(n) : "D"((uint64_t)ticks) : "memory");
}

int task_kill(int id) {
    if (id < 1 || id >= MAX_TASKS) return -1;
    uint32_t f = irq_save();
    int ok = tasks[id].state == T_READY || tasks[id].state == T_SLEEPING || tasks[id].state == T_WAITKEY;
    if (ok) { slot_clear(id); tasks[id].state = T_ZOMBIE; }
    irq_restore(f);
    return ok ? 0 : -1;
}

void task_reap(void) {                                /* викликає шелл: зомбі вже не виконується */
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state != T_ZOMBIE) continue;
        kfree(tasks[i].stack);
        tasks[i].stack = 0;
        if (tasks[i].cr3) { paging_destroy_space(tasks[i].cr3); tasks[i].cr3 = 0; }
        tasks[i].is_user = 0;
        tasks[i].state = T_UNUSED;
    }
}

const struct task *task_get(int id) {
    return (id >= 0 && id < MAX_TASKS) ? &tasks[id] : 0;
}

/* ---------- демонстраційні задачі ядра ---------- */
static void t_counter(void *a) {
    (void)a; int id = cur; uint32_t n = 0;
    for (;;) { slot_num(id, 'C', n++, 0x2F); task_sleep(10); }
}
static void t_spinner(void *a) {
    (void)a; int id = cur; const char *fr = "|/-\\"; uint32_t i = 0;
    for (;;) { char t[2] = { fr[i++ & 3], 0 }; slot_text(id, 'S', t, 0x5F); task_sleep(5); }
}
static void t_busy(void *a) {                         /* "пожирач" процесора: ніколи не спить */
    (void)a; int id = cur; uint32_t n = 0;
    for (;;) {
        for (volatile uint32_t i = 0; i < 3000000; i++) { }
        slot_num(id, 'B', n++, 0x4F);
    }
}
static void t_countdown(void *a) {                    /* скінченна задача: відлік 10 с і вихід */
    (void)a; int id = cur;
    for (int s = 10; s >= 0; s--) { slot_num(id, 'T', (uint32_t)s, 0x6F); task_sleep(100); }
}

static int streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

int spawn_demo(const char *kind) {
    if (streq(kind, "counter"))   return task_create("counter", t_counter, 0);
    if (streq(kind, "spinner"))   return task_create("spinner", t_spinner, 0);
    if (streq(kind, "busy"))      return task_create("busy", t_busy, 0);
    if (streq(kind, "countdown")) return task_create("countdown", t_countdown, 0);
    return -1;
}
