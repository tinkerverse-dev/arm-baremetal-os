import subprocess
import sys
import threading
import time


def main() -> int:
    elf = sys.argv[1] if len(sys.argv) > 1 else "build/kernel.elf"
    cmd = [
        "qemu-system-arm",
        "-M",
        "versatilepb",
        "-cpu",
        "cortex-a8",
        "-nographic",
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

    assert proc.stdin is not None
    for command in ("echo hello-arm\n", "ticks\n", "info\n", "halt\n"):
        assert prompt_event.wait(timeout=12.0), f"Timed out waiting for ARM shell prompt. Output:\n{''.join(buf)}"
        prompt_event.clear()
        proc.stdin.write(command)
        proc.stdin.flush()
        time.sleep(0.02)

    assert bye_event.wait(timeout=8.0), f"Timed out waiting for ARM_SHELL_BYE. Output:\n{''.join(buf)}"
    proc.terminate()
    try:
        proc.wait(timeout=3.0)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()

    out = "".join(buf)
    print(out)
    for marker in ("ARM_BAREMETAL_START", "ARM_TIMER_HEARTBEAT=3", "hello-arm", "ticks=", "board=versatilepb", "ARM_SHELL_BYE"):
        assert marker in out, f"Missing marker: {marker}"
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
