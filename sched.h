#ifndef SCHED_H
#define SCHED_H
#include <stdint.h>

/* Кадр переривання на стеку ядра: саме його зберігаємо як контекст задачі.
 * Порядок збігається з isr_common (сегменти, pusha, номер/код помилки, кадр CPU). */
struct regs {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;
    uint32_t int_no, err_code;
    uint32_t eip, cs, eflags;
};
/* Якщо перервано код ring 3, CPU додатково кладе ESP і SS користувача. */
struct uregs { struct regs r; uint32_t useresp, ss; };

#define MAX_TASKS  11         /* задача 0 = шелл, 1..10 = робочі (net, gui, autosave, browser і програми) */
#define STACK_SIZE 8192
enum { T_UNUSED = 0, T_READY, T_SLEEPING, T_ZOMBIE, T_NEW, T_WAITKEY };

#define USER_BASE        0x40000000u
#define USER_END         0x40400000u
#define USER_STACK_PAGES 2
#define USER_ARGS        (USER_END - 256u)   /* тут лежить рядок аргументів програми */
#define MAX_FDS          8
#define USER_MAX_IMAGE   (USER_END - USER_BASE - (USER_STACK_PAGES + 1) * 4096u)

struct fdesc { int node; uint32_t pos; int mode; };   /* node < 0 = дескриптор вільний */

struct task {
    uint32_t esp;             /* збережений вказівник стека ядра */
    uint8_t *stack;           /* стек ядра задачі (kmalloc) */
    uint32_t kstack_top;      /* верх стека ядра (TSS.esp0 для процесів ring 3) */
    uint32_t cr3;             /* каталог сторінок процесу (0 = каталог ядра) */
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
uint32_t schedule(uint32_t cur_esp);                 /* викликається з IRQ0 */
int  task_create(const char *name, void (*fn)(void *), void *arg);
int  task_create_user(const char *name, const uint8_t *image, uint32_t size, int cwd, const char *args);
int  task_current(void);
void task_sleep(uint32_t ticks);                      /* може закінчитись раніше: див. sched_wake */
int  task_kill(int id);
void task_reap(void);                                 /* звільнити стеки й адресні простори завершених */
const struct task *task_get(int id);
int  spawn_demo(const char *kind);                    /* id, -1 невідомий тип, -2 немає місця */

/* Використовують системні виклики й обробка помилок процесів (повертають стек для iret) */
uint32_t sched_exit_current(uint32_t esp);
uint32_t sched_sleep_current(uint32_t esp, uint32_t ticks);
uint32_t sched_yield_esp(uint32_t esp);
uint32_t sched_cur_cr3(void);
uint32_t sched_wait_key(uint32_t esp);               /* заблокувати процес до натискання клавіші */
int  sched_deliver_key(char c);                       /* віддати клавішу процесу, що чекає (1 = віддано) */
struct task *sched_cur_task(void);
uint32_t sched_now(void);
void sched_wake(int id, int urgent);                  /* перервати task_sleep; urgent = дати задачі процесор поза чергою */
uint32_t sched_irq_exit(uint32_t esp);                /* кінець апаратного переривання: перейти до термінової задачі, якщо є */
extern volatile int sched_shell_idle;                 /* 1 = шелл лише чекає на клавішу: не віддавати йому кванти, поки є робота */

void tss_set_esp0(uint32_t esp0);                     /* реалізовано в kernel.c */

/* Статус-бар (рядок 0 екрана) */
void bar_fill(uint8_t attr);
void bar_put(int col, const char *s, uint8_t attr);
#endif
