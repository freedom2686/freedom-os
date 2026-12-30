#ifndef SCHED_H
#define SCHED_H
#include <stdint.h>

/* Кадр переривання на стеку ядра: саме його зберігаємо як контекст задачі.
 * Порядок збігається з isr_common (регістри, номер/код помилки, кадр CPU). У long mode CPU завжди
 * кладе RSP і SS - і для ring 3, і для ядра. */
struct regs {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t int_no, err_code;
    uint64_t rip, cs, rflags, rsp, ss;
};

#define MAX_TASKS  12         /* задача 0 = шелл, 1..11 = робочі (net, timesync, gui, autosave, browser і програми) */
#define STACK_SIZE 16384
enum { T_UNUSED = 0, T_READY, T_SLEEPING, T_ZOMBIE, T_NEW, T_WAITKEY };

#define USER_BASE        0x8000000000ul     /* 512 ГБ: власний запис PML4, окремо від RAM і MMIO */
#define USER_END         0x8000400000ul
#define USER_STACK_PAGES 4
#define USER_ARGS        (USER_END - 256)   /* тут лежить рядок аргументів програми */
#define MAX_FDS          8
#define USER_MAX_IMAGE   (USER_END - USER_BASE - (USER_STACK_PAGES + 1) * 4096)

struct fdesc { int node; uint32_t pos; int mode; };   /* node < 0 = дескриптор вільний */

struct task {
    uint8_t fpu[512] __attribute__((aligned(16)));   /* стан FPU/SSE (fxsave), коли задача не виконується */
    uintptr_t rsp;            /* збережений вказівник стека ядра */
    uint8_t *stack;           /* стек ядра задачі (kmalloc) */
    uintptr_t kstack_top;     /* верх стека ядра (TSS.rsp0 для процесів ring 3) */
    uintptr_t cr3;            /* PML4 процесу (0 = PML4 ядра) */
    int is_user;
    volatile int state;
    uint32_t wake;            /* коли прокинутись (у тіках) */
    int wake_pending;         /* розбудили ще до сну: наступний sleep повернеться одразу */
    uint32_t runtime;         /* скільки тіків таймера задача була активною */
    int cwd;                  /* поточний каталог процесу */
    struct fdesc fds[MAX_FDS];
    char name[12];
};

void sched_init(void);
uintptr_t schedule(uintptr_t cur_rsp);               /* викликається з IRQ0 */
int  task_create(const char *name, void (*fn)(void *), void *arg);
int  task_create_big(const char *name, void (*fn)(void *), void *arg, uint32_t stack);      /* зі своїм розміром стека */
int  task_create_user(const char *name, const uint8_t *image, uint32_t size, int cwd, const char *args);
int  task_current(void);
void task_sleep(uint32_t ticks);                      /* може закінчитись раніше: див. sched_wake */
int  task_kill(int id);
void task_reap(void);                                 /* звільнити стеки й адресні простори завершених */
const struct task *task_get(int id);
int  spawn_demo(const char *kind);                    /* id, -1 невідомий тип, -2 немає місця */

/* Використовують системні виклики й обробка помилок процесів (повертають стек для iret) */
uintptr_t sched_exit_current(uintptr_t rsp);
uintptr_t sched_sleep_current(uintptr_t rsp, uint32_t ticks);
uintptr_t sched_yield_rsp(uintptr_t rsp);
uintptr_t sched_cur_cr3(void);
uintptr_t sched_wait_key(uintptr_t rsp);             /* заблокувати процес до натискання клавіші */
int  sched_deliver_key(char c);                       /* віддати клавішу процесу, що чекає (1 = віддано) */
struct task *sched_cur_task(void);
uint32_t sched_now(void);
void sched_wake(int id, int urgent);                  /* перервати task_sleep; urgent = дати задачі процесор поза чергою */
uintptr_t sched_irq_exit(uintptr_t rsp);              /* кінець апаратного переривання: перейти до термінової задачі, якщо є */
extern volatile int sched_shell_idle;                 /* 1 = шелл лише чекає на клавішу: не віддавати йому кванти, поки є робота */

void tss_set_rsp0(uintptr_t rsp0);                    /* реалізовано в kernel.c */

/* Статус-бар (рядок 0 екрана) */
void bar_fill(uint8_t attr);
void bar_put(int col, const char *s, uint8_t attr);
#endif
