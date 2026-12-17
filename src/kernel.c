#include <stddef.h>
#include <stdint.h>

#define UART0_BASE      0x101F1000U
#define UART0_DR        (*(volatile uint32_t *)(UART0_BASE + 0x00U))
#define UART0_FR        (*(volatile uint32_t *)(UART0_BASE + 0x18U))
#define UART_FR_RXFE    (1U << 4)
#define UART_FR_TXFF    (1U << 5)

#define VIC_BASE        0x10140000U
#define VIC_INTENABLE   (*(volatile uint32_t *)(VIC_BASE + 0x10U))

#define TIMER0_BASE     0x101E2000U
#define TIMER0_LOAD     (*(volatile uint32_t *)(TIMER0_BASE + 0x00U))
#define TIMER0_CONTROL  (*(volatile uint32_t *)(TIMER0_BASE + 0x08U))
#define TIMER0_INTCLR   (*(volatile uint32_t *)(TIMER0_BASE + 0x0CU))

static volatile uint32_t timer_ticks = 0U;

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

void arm_irq_dispatch(void) {
    TIMER0_INTCLR = 1U;
    timer_ticks++;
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
    timer0_init();
    __asm__ volatile("cpsie i");

    while (timer_ticks < 3U) {
        __asm__ volatile("wfi");
    }
    uart_puts("ARM_TIMER_HEARTBEAT=3\n");

    char line[128];
    for (;;) {
        uart_puts("arm> ");
        size_t len = 0U;
        for (;;) {
            char c = uart_getc();
            if (c == '\r' || c == '\n') {
                uart_puts("\n");
                line[len] = '\0';
                break;
            }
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
            uart_puts("commands: help, info, ticks, echo <msg>, halt\n");
        } else if (str_eq(line, "info")) {
            uart_puts("board=versatilepb cpu=cortex-a8 uart=pl011 timer=sp804\n");
        } else if (str_eq(line, "ticks")) {
            uart_puts("ticks=");
            uart_put_u32(timer_ticks);
            uart_puts("\n");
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
