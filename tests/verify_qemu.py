from __future__ import annotations

import re
import subprocess
import sys
import threading
import time


def expected_sum_a(steps: int) -> str:
    acc = 0x11110000
    mix = 0x0000A5A5
    for s in range(1, steps + 1):
        acc = (acc + s * 17) & 0xFFFFFFFF
        mix ^= (s << 4)
    return f"0x{(acc ^ mix):08X}"


def expected_sum_b(steps: int) -> str:
    acc = 0x22220000
    mix = 0x00005A5A
    for s in range(1, steps + 1):
        acc = (acc + s * 31) & 0xFFFFFFFF
        mix ^= (s << 8)
    return f"0x{(acc ^ mix):08X}"


def main() -> int:
    elf = sys.argv[1] if len(sys.argv) > 1 else "build/kernel.elf"
    cmd = [
        "qemu-system-arm",
        "-M",
        "versatilepb",
        "-cpu",
        "cortex-a8",
        "-nographic",
        "-audio",
        "none",
        "-kernel",
        elf,
    ]
    proc = subprocess.Popen(
        cmd,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        bufsize=0,
    )

    buf: list[str] = []
    lock = threading.Lock()
    prompt_event = threading.Event()
    bye_event = threading.Event()

    def reader() -> None:
        assert proc.stdout is not None
        acc = ""
        while True:
            ch = proc.stdout.read(1)
            if not ch:
                break
            acc += ch
            with lock:
                buf.append(ch)
            if acc.endswith("arm> "):
                prompt_event.set()
            if "ARM_SHELL_BYE" in acc:
                bye_event.set()
                break

    th = threading.Thread(target=reader, daemon=True)
    th.start()

    def snapshot_output() -> str:
        with lock:
            return "".join(buf)

    assert proc.stdin is not None
    commands = [
        "help\n",
        "echo hello-arm\n",
        "echo crlf-ok\r\n",
        "echx\bo backspace-ok\n",
        "ticks\n",
        "uptime\n",
        "info\n",
        "ps\n",
        "sched\n",
        "mem\n",
        "peek 0x101f1fe0\n",
        "peek 0x101f1fe1\n",
        "peek 0xdeadbeef\n",
        "peek xyz\n",
        "boguscmd\n",
        "halt\n",
    ]
    try:
        for command in commands:
            assert prompt_event.wait(timeout=12.0), f"Timed out waiting for ARM shell prompt. Output:\n{snapshot_output()}"
            prompt_event.clear()
            proc.stdin.write(command)
            proc.stdin.flush()
            time.sleep(0.02)

        assert bye_event.wait(timeout=8.0), f"Timed out waiting for ARM_SHELL_BYE. Output:\n{snapshot_output()}"
    finally:
        try:
            proc.stdin.close()
        except OSError:
            pass
        proc.terminate()
        try:
            proc.wait(timeout=3.0)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
        th.join(timeout=2.0)
        if proc.stdout is not None:
            proc.stdout.close()

    out = snapshot_output()
    print(out)

    # Verify exact cooperative interleaving and preserved callee-saved sums on boot (3 steps)
    boot_seq = [
        "TASK_A_STEP=1",
        "TASK_B_STEP=1",
        "TASK_A_STEP=2",
        "TASK_B_STEP=2",
        "TASK_A_STEP=3",
        "TASK_B_STEP=3",
        f"TASK_A_DONE sum={expected_sum_a(3)}",
        f"TASK_B_DONE sum={expected_sum_b(3)}",
        "COOP_SCHED_PASS",
    ]
    last_idx = -1
    for item in boot_seq:
        idx = out.find(item)
        assert idx > last_idx, f"Expected cooperative sequence marker '{item}' after index {last_idx}"
        last_idx = idx

    # Verify second post-IRQ sched run (2 steps) preserves distinct register state
    for item in (
        f"TASK_A_DONE sum={expected_sum_a(2)}",
        f"TASK_B_DONE sum={expected_sum_b(2)}",
    ):
        assert item in out, f"Missing post-IRQ cooperative checksum marker: {item}"

    # Verify CRLF did not trigger an extra empty-line prompt
    prompt_count = out.count("arm> ")
    assert prompt_count == len(commands), (
        f"Expected exactly {len(commands)} prompts (no CRLF double-prompt), got {prompt_count}"
    )

    for marker in (
        "ARM_BAREMETAL_START",
        "ARM_TIMER_HEARTBEAT=3",
        "commands: help, info, ticks, uptime, ps, sched, mem, peek <hex>, echo <msg>, halt",
        "hello-arm",
        "crlf-ok",
        "backspace-ok",
        "board=versatilepb cpu=cortex-a8 uart=pl011 timer=sp804 tasks=2",
        "name=worker-a state=DONE",
        "name=worker-b state=DONE",
        "canary=ok",
        "bss=0x",
        "irq_sp=0x",
        "svc_sp=0x",
        "peek 0x101F1FE0=0x00000011",
        "address out of range or unaligned",
        "invalid hex address",
        "unknown command",
        "ARM_SHELL_BYE",
    ):
        assert marker in out, f"Missing marker: {marker}"

    assert out.count("COOP_SCHED_PASS") == 2, f"Expected 2 cooperative scheduler runs, got {out.count('COOP_SCHED_PASS')}"
    m_ticks = re.search(r"ticks=(\d+)", out)
    assert m_ticks and int(m_ticks.group(1)) >= 3, f"Unexpected ticks value: {out}"
    print("arm-baremetal-os: cooperative multitasking, timer IRQ, and PL011 UART shell verified")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
