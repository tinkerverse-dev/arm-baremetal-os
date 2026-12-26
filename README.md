# arm-baremetal-os

[![CI](https://github.com/tinkerverse-dev/arm-baremetal-os/actions/workflows/ci.yml/badge.svg)](https://github.com/tinkerverse-dev/arm-baremetal-os/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

A native ARMv7 bare-metal kernel written in ARM assembly and freestanding C11, linked for the `versatilepb` board at `0x00010000` and verified on `qemu-system-arm`. It relocates the ARM exception vector table to `0x00000000`, configures banked IRQ and SVC stacks, runs a cooperative multitasking context switcher across independent task stacks, handles periodic SP804 timer interrupts through the PL190 Vectored Interrupt Controller, and provides a diagnostic serial shell over PL011 UART0.

## Architecture

```
+-----------------------------------------------------------------------+
| Boot & Exception Entry (src/start.S @ 0x00010000)                     |
|  1. Relocate vector table + literal pool -> physical 0x00000000       |
|  2. Initialize banked IRQ stack (0xD2) and SVC stack (0xD3)           |
|  3. Zero .bss and branch to kmain()                                   |
|  4. irq_handler_asm: sub lr, lr, #4; stmfd/ldmfd {r0-r12, pc}^        |
|  5. ctx_switch + task_trampoline: AAPCS callee-saved context switch   |
+-----------------------------------+-----------------------------------+
                                    |
                                    v
+-----------------------------------------------------------------------+
| Freestanding C11 Kernel (src/kernel.c)                                |
|  +-------------------------+  +------------------------------------+  |
|  | Cooperative Scheduler   |  | VersatilePB MMIO Drivers           |  |
|  | - TaskControlBlock[3]   |  | - PL011 UART0  (0x101F1000)        |  |
|  | - 2 KiB 8B-aligned      |  | - PL190 VIC    (0x10140000)        |  |
|  |   stacks + 0xDEADBEEF   |  | - SP804 Timer0 (0x101E2000, IRQ4)  |  |
|  |   overflow canaries     |  +------------------------------------+  |
|  +-------------------------+                                          |
|  | Interactive PL011 Shell: help, info, ticks, uptime, ps, sched,     |
|  |                          mem, peek <hex>, echo <msg>, halt         |
|  +--------------------------------------------------------------------+
```

## Context Switch Stack Frame

`ctx_switch(uint32_t **old_sp, uint32_t *new_sp)` saves and restores `{r4-r12, lr}` (10 registers, 40 bytes) so every stack remains 8-byte aligned per ARM AAPCS. Fresh tasks start with a synthesized frame pointing to `task_trampoline`:

```
High address (stack top)
+----------------------+
| pc = task_trampoline |  <- popped into PC on first ctx_switch
| r12..r6 = 0          |
| r5 = arg             |  <- moved to r0 by task_trampoline
| r4 = entry_fn        |  <- invoked via blx r4; return enters task_exit()
+----------------------+  <- initial task->sp
| ... free stack ...   |
+----------------------+
| 0xDEADBEEF (canary)  |  <- checked after scheduler rounds and in `ps`
+----------------------+
Low address (stack bottom)
```

## Memory and MMIO Map

| Address Range | Purpose |
| --- | --- |
| `0x00000000 - 0x0000003F` | Relocated ARM exception vector table |
| `0x00010000+` | Kernel `.text`, `.rodata`, `.data`, `.bss`, task stacks |
| `_irq_stack_top` (16 KiB) | Banked IRQ mode stack |
| `_svc_stack_top` (32 KiB) | Banked SVC mode stack |
| `0x10140000` | PL190 Vectored Interrupt Controller (`VIC_IRQSTATUS`, `VIC_INTENABLE`) |
| `0x101E2000` | SP804 Dual Timer0 (periodic 32-bit reload = 10000, IRQ4) |
| `0x101F1000` | PL011 UART0 (`UARTDR`, `UARTFR`, `PeriphID0` at `0x101F1FE0`) |

## Requirements

- `clang` with `armv7a-none-eabi` backend support
- `ld.lld` and `llvm-objcopy`
- `qemu-system-arm`
- `python3`

## Build and Verify

```sh
make clean all
make test-qemu
make clean
```

`tests/verify_qemu.py` boots `build/kernel.elf` headless on `qemu-system-arm -M versatilepb -cpu cortex-a8`, verifies exact interleaved execution between `worker-a` and `worker-b`, confirms SP804 timer IRQ heartbeats, exercises every UART shell command (including CRLF handling, backspace editing, a second post-IRQ `sched` run with per-task callee-saved register checksums, `mem`, and `peek 0x101f1fe0` returning PL011 Peripheral ID `0x00000011`), and asserts that malformed, unaligned, or out-of-range `peek` addresses are rejected safely.

### Sample Verification Output

```text
ARM_BAREMETAL_START
TASK_A_STEP=1
TASK_B_STEP=1
TASK_A_STEP=2
TASK_B_STEP=2
TASK_A_STEP=3
TASK_B_STEP=3
TASK_A_DONE sum=0x1111A5C3
TASK_B_DONE sum=0x22225AE0
COOP_SCHED_PASS switches=9
ARM_TIMER_HEARTBEAT=3
arm> ps
task id=0 name=kernel state=RUNNING switches=1 sp=0x0001F958
task id=1 name=worker-a state=DONE switches=4 sp=0x00013228 canary=ok
task id=2 name=worker-b state=DONE switches=4 sp=0x00013A28 canary=ok
arm> peek 0x101f1fe0
peek 0x101F1FE0=0x00000011
arm> halt
ARM_SHELL_BYE
arm-baremetal-os: cooperative multitasking, timer IRQ, and PL011 UART shell verified
```

## Design Trade-offs

- **Cooperative vs. preemptive multitasking**: Tasks yield explicitly through `task_yield()`, keeping context frames small (10 callee-saved words) and avoiding reentrancy hazards on the shared PL011 UART. Preemptive scheduling would save full caller-saved registers and SPSR inside `irq_handler_asm`.
- **Polling UART RX vs. interrupt-driven RX**: Polling `UARTFR.RXFE` inside the monitor loop simplifies line editing and keeps IRQ4 dedicated to the SP804 heartbeat. An interrupt-driven RX ring buffer would allow background tasks to run concurrently while waiting for input.
- **Flat physical addressing**: The kernel runs with the MMU disabled in SVC mode. Enabling ARMv7 short-descriptor page tables and user-mode (`USR`) privilege separation is a clean follow-on step once system calls (`svc`) are added.

## License

MIT
