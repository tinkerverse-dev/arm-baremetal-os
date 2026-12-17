#include <stddef.h>
#include <stdint.h>

extern void ctx_switch(uint32_t **old_sp, uint32_t *new_sp);
extern void task_trampoline(void);
extern uint32_t __bss_start;
extern uint32_t __bss_end;
extern uint32_t _irq_stack_top;
extern uint32_t _svc_stack_top;

#define UART0_BASE      0x101F1000U
#define UART0_DR        (*(volatile uint32_t *)(UART0_BASE + 0x00U))
#define UART0_FR        (*(volatile uint32_t *)(UART0_BASE + 0x18U))
#define UART_FR_RXFE    (1U << 4)
#define UART_FR_TXFF    (1U << 5)

#define VIC_BASE        0x10140000U
#define VIC_IRQSTATUS   (*(volatile uint32_t *)(VIC_BASE + 0x00U))
#define VIC_INTENABLE   (*(volatile uint32_t *)(VIC_BASE + 0x10U))

#define TIMER0_BASE     0x101E2000U
#define TIMER0_LOAD     (*(volatile uint32_t *)(TIMER0_BASE + 0x00U))
#define TIMER0_VALUE    (*(volatile uint32_t *)(TIMER0_BASE + 0x04U))
#define TIMER0_CONTROL  (*(volatile uint32_t *)(TIMER0_BASE + 0x08U))
#define TIMER0_INTCLR   (*(volatile uint32_t *)(TIMER0_BASE + 0x0CU))

#define MAX_TASKS       3U
#define TASK_STACK_WORDS 512U
#define STACK_CANARY    0xDEADBEEFU

typedef enum {
    TASK_UNUSED = 0,
    TASK_READY = 1,
    TASK_RUNNING = 2,
    TASK_DONE = 3
} TaskState;

typedef void (*TaskEntryFn)(uint32_t arg);

typedef struct {
    uint32_t id;
    const char *name;
    TaskState state;
    uint32_t *sp;
    uint32_t switches;
    uint32_t *stack_bottom;
} TaskControlBlock;

static volatile uint32_t timer_ticks = 0U;
static TaskControlBlock tasks[MAX_TASKS];
static uint32_t task_stacks[MAX_TASKS][TASK_STACK_WORDS] __attribute__((aligned(8)));
static uint32_t current_task = 0U;
static uint32_t total_switches = 0U;

static void uart_putc(char c) {
    while ((UART0_FR & UART_FR_TXFF) != 0U) {
    }
    UART0_DR = (uint32_t)(uint8_t)c;
}

static void uart_puts(const char *s) {
    for (size_t i = 0U; s[i] != '\0'; i++) {
        if (s[i] == '\n') {
            uart_putc('\r');
        }
        uart_putc(s[i]);
    }
}

static void uart_put_u32(uint32_t val) {
    char buf[16];
    size_t idx = 0U;
    if (val == 0U) {
        uart_putc('0');
        return;
    }
    while (val > 0U && idx < sizeof(buf)) {
        buf[idx++] = (char)('0' + (val % 10U));
        val /= 10U;
    }
    while (idx > 0U) {
        uart_putc(buf[--idx]);
    }
}

static void uart_put_hex32(uint32_t val) {
    static const char hex[] = "0123456789ABCDEF";
    uart_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4) {
        uart_putc(hex[(val >> (uint32_t)shift) & 0xFU]);
    }
}

static char uart_getc(void) {
    while ((UART0_FR & UART_FR_RXFE) != 0U) {
    }
    return (char)(UART0_DR & 0xFFU);
}

static int str_eq(const char *a, const char *b) {
    size_t i = 0U;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return 0;
        }
        i++;
    }
    return a[i] == b[i];
}

static int str_starts_with(const char *s, const char *prefix) {
    size_t i = 0U;
    while (prefix[i] != '\0') {
        if (s[i] != prefix[i]) {
            return 0;
        }
        i++;
    }
    return 1;
}

static int parse_hex_u32(const char *s, uint32_t *out) {
    size_t i = 0U;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        i = 2U;
    }
    if (s[i] == '\0') {
        return 0;
    }
    uint32_t acc = 0U;
    size_t digits = 0U;
    while (s[i] != '\0') {
        char c = s[i++];
        uint32_t nib;
        if (c >= '0' && c <= '9') {
            nib = (uint32_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            nib = (uint32_t)(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            nib = (uint32_t)(c - 'A' + 10);
        } else {
            return 0;
        }
        if (digits >= 8U) {
            return 0;
        }
        acc = (acc << 4) | nib;
        digits++;
    }
    *out = acc;
    return 1;
}

static int is_safe_peek_addr(uint32_t addr) {
    if ((addr & 3U) != 0U) {
        return 0;
    }
    if (addr >= 0x00010000U && addr <= 0x0007FFFCU) {
        return 1;
    }
    if (addr >= VIC_BASE && addr <= (VIC_BASE + 0x0FFCU)) {
        return 1;
    }
    if (addr >= TIMER0_BASE && addr <= (TIMER0_BASE + 0x003CU)) {
        return 1;
    }
    if (addr >= UART0_BASE && addr <= (UART0_BASE + 0x0FFCU)) {
        return 1;
    }
    return 0;
}

static const char *task_state_name(TaskState st) {
    switch (st) {
        case TASK_READY:   return "READY";
        case TASK_RUNNING: return "RUNNING";
        case TASK_DONE:    return "DONE";
        default:           return "UNUSED";
    }
}

static void task_create(uint32_t id, const char *name, TaskEntryFn entry, uint32_t arg) {
    task_stacks[id][0] = STACK_CANARY;
    uint32_t *sp = &task_stacks[id][TASK_STACK_WORDS];
    *--sp = (uint32_t)(uintptr_t)task_trampoline; /* pc */
    *--sp = 0U; /* r12 */
    *--sp = 0U; /* r11 */
    *--sp = 0U; /* r10 */
    *--sp = 0U; /* r9 */
    *--sp = 0U; /* r8 */
    *--sp = 0U; /* r7 */
    *--sp = 0U; /* r6 */
    *--sp = arg; /* r5 */
    *--sp = (uint32_t)(uintptr_t)entry; /* r4 */

    tasks[id].id = id;
    tasks[id].name = name;
    tasks[id].state = TASK_READY;
    tasks[id].sp = sp;
    tasks[id].switches = 0U;
    tasks[id].stack_bottom = &task_stacks[id][0];
}

static uint32_t pick_next_worker(uint32_t from) {
    for (uint32_t offset = 1U; offset <= 2U; offset++) {
        uint32_t cand = ((from == 0U ? 0U : (from - 1U)) + offset) % 2U + 1U;
        if (tasks[cand].state == TASK_READY) {
            return cand;
        }
    }
    if (from != 0U && tasks[from].state == TASK_READY) {
        return from;
    }
    return 0U;
}

static void task_yield(void) {
    uint32_t prev = current_task;
    if (tasks[prev].state == TASK_RUNNING) {
        tasks[prev].state = TASK_READY;
    }
    uint32_t next = pick_next_worker(prev);
    if (next == prev) {
        tasks[prev].state = TASK_RUNNING;
        return;
    }
    tasks[next].state = TASK_RUNNING;
    tasks[next].switches++;
    total_switches++;
    current_task = next;
    ctx_switch(&tasks[prev].sp, tasks[next].sp);
}

void task_exit(void) {
    uint32_t prev = current_task;
    tasks[prev].state = TASK_DONE;
    uint32_t next = pick_next_worker(prev);
    tasks[next].state = TASK_RUNNING;
    tasks[next].switches++;
    total_switches++;
    current_task = next;
    ctx_switch(&tasks[prev].sp, tasks[next].sp);
}

static void worker_a_entry(uint32_t steps) {
    uint32_t acc = 0x11110000U;
    uint32_t mix = 0x0000A5A5U;
    for (uint32_t s = 1U; s <= steps; s++) {
        acc += s * 17U;
        mix ^= (s << 4);
        uart_puts("TASK_A_STEP=");
        uart_put_u32(s);
        uart_puts("\n");
        task_yield();
    }
    uart_puts("TASK_A_DONE sum=");
    uart_put_hex32(acc ^ mix);
    uart_puts("\n");
}

static void worker_b_entry(uint32_t steps) {
    uint32_t acc = 0x22220000U;
    uint32_t mix = 0x00005A5AU;
    for (uint32_t s = 1U; s <= steps; s++) {
        acc += s * 31U;
        mix ^= (s << 8);
        uart_puts("TASK_B_STEP=");
        uart_put_u32(s);
        uart_puts("\n");
        task_yield();
    }
    uart_puts("TASK_B_DONE sum=");
    uart_put_hex32(acc ^ mix);
    uart_puts("\n");
}

static void sched_run_round(uint32_t steps) {
    tasks[0].id = 0U;
    tasks[0].name = "kernel";
    tasks[0].state = TASK_RUNNING;
    tasks[0].stack_bottom = NULL;
    current_task = 0U;

    task_create(1U, "worker-a", worker_a_entry, steps);
    task_create(2U, "worker-b", worker_b_entry, steps);

    uint32_t before = total_switches;
    while (tasks[1].state != TASK_DONE || tasks[2].state != TASK_DONE) {
        uint32_t next = (tasks[1].state == TASK_READY) ? 1U : 2U;
        tasks[0].state = TASK_READY;
        tasks[next].state = TASK_RUNNING;
        tasks[next].switches++;
        total_switches++;
        current_task = next;
        ctx_switch(&tasks[0].sp, tasks[next].sp);
    }
    tasks[0].state = TASK_RUNNING;
    current_task = 0U;

    int canaries_ok = (task_stacks[1][0] == STACK_CANARY && task_stacks[2][0] == STACK_CANARY);
    uart_puts(canaries_ok ? "COOP_SCHED_PASS switches=" : "COOP_SCHED_FAIL switches=");
    uart_put_u32(total_switches - before);
    uart_puts("\n");
}

static void cmd_ps(void) {
    for (uint32_t i = 0U; i < MAX_TASKS; i++) {
        uart_puts("task id=");
        uart_put_u32(tasks[i].id);
        uart_puts(" name=");
        uart_puts(tasks[i].name != NULL ? tasks[i].name : "-");
        uart_puts(" state=");
        uart_puts(task_state_name(tasks[i].state));
        uart_puts(" switches=");
        uart_put_u32(tasks[i].switches);
        uart_puts(" sp=");
        uart_put_hex32((uint32_t)(uintptr_t)tasks[i].sp);
        if (tasks[i].stack_bottom != NULL) {
            uart_puts((*tasks[i].stack_bottom == STACK_CANARY) ? " canary=ok" : " canary=bad");
        }
        uart_puts("\n");
    }
}

static void cmd_mem(void) {
    uart_puts("bss=");
    uart_put_hex32((uint32_t)(uintptr_t)&__bss_start);
    uart_puts("-");
    uart_put_hex32((uint32_t)(uintptr_t)&__bss_end);
    uart_puts(" irq_sp=");
    uart_put_hex32((uint32_t)(uintptr_t)&_irq_stack_top);
    uart_puts(" svc_sp=");
    uart_put_hex32((uint32_t)(uintptr_t)&_svc_stack_top);
    uart_puts(" vic_status=");
    uart_put_hex32(VIC_IRQSTATUS);
    uart_puts("\n");
}

void arm_irq_dispatch(void) {
    if ((VIC_IRQSTATUS & (1U << 4)) != 0U) {
        TIMER0_INTCLR = 1U;
        timer_ticks++;
    }
}

static void timer0_init(void) {
    TIMER0_CONTROL = 0U;
    TIMER0_LOAD = 10000U;
    TIMER0_INTCLR = 1U;
    VIC_INTENABLE = (1U << 4);
    TIMER0_CONTROL = 0xE2U; /* Enable, Periodic, IntEnable, 32-bit */
}

void kmain(void) {
    uart_puts("ARM_BAREMETAL_START\n");
    sched_run_round(3U);

    timer0_init();
    __asm__ volatile("cpsie i");

    while (timer_ticks < 3U) {
        __asm__ volatile("wfi");
    }
    uart_puts("ARM_TIMER_HEARTBEAT=3\n");

    char line[128];
    int last_was_cr = 0;
    for (;;) {
        uart_puts("arm> ");
        size_t len = 0U;
        for (;;) {
            char c = uart_getc();
            if (c == '\n' && last_was_cr) {
                last_was_cr = 0;
                continue;
            }
            if (c == '\r' || c == '\n') {
                last_was_cr = (c == '\r');
                uart_puts("\n");
                line[len] = '\0';
                break;
            }
            last_was_cr = 0;
            if ((c == '\b' || c == 0x7FU) && len > 0U) {
                len--;
                continue;
            }
            if (len + 1U < sizeof(line) && c >= 32 && c < 127) {
                line[len++] = c;
            }
        }

        if (len == 0U) {
            continue;
        }
        if (str_eq(line, "help")) {
            uart_puts("commands: help, info, ticks, uptime, ps, sched, mem, peek <hex>, echo <msg>, halt\n");
        } else if (str_eq(line, "info")) {
            uart_puts("board=versatilepb cpu=cortex-a8 uart=pl011 timer=sp804 tasks=2\n");
        } else if (str_eq(line, "ticks")) {
            uart_puts("ticks=");
            uart_put_u32(timer_ticks);
            uart_puts("\n");
        } else if (str_eq(line, "uptime")) {
            uart_puts("ticks=");
            uart_put_u32(timer_ticks);
            uart_puts(" timer_val=");
            uart_put_hex32(TIMER0_VALUE);
            uart_puts("\n");
        } else if (str_eq(line, "ps")) {
            cmd_ps();
        } else if (str_eq(line, "sched")) {
            sched_run_round(2U);
        } else if (str_eq(line, "mem")) {
            cmd_mem();
        } else if (str_starts_with(line, "peek ")) {
            uint32_t addr = 0U;
            if (!parse_hex_u32(line + 5U, &addr)) {
                uart_puts("invalid hex address\n");
            } else if (!is_safe_peek_addr(addr)) {
                uart_puts("address out of range or unaligned\n");
            } else {
                uint32_t val = *(volatile uint32_t *)(uintptr_t)addr;
                uart_puts("peek ");
                uart_put_hex32(addr);
                uart_puts("=");
                uart_put_hex32(val);
                uart_puts("\n");
            }
        } else if (str_starts_with(line, "echo ")) {
            uart_puts(line + 5U);
            uart_puts("\n");
        } else if (str_eq(line, "halt")) {
            uart_puts("ARM_SHELL_BYE\n");
            break;
        } else {
            uart_puts("unknown command\n");
        }
    }

    for (;;) {
        __asm__ volatile("wfi");
    }
}
