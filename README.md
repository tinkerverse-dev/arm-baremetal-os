# arm-baremetal-os

A native ARMv7 bare-metal kernel written in ARM assembly and freestanding C11, linked for `versatilepb` at `0x00010000` and executed directly on `qemu-system-arm -M versatilepb`. It installs an ARM exception vector table at `0x00000000`, configures PL190 VIC interrupts and the SP804 dual timer for periodic IRQ heartbeats, and exposes an interactive command shell over PL011 UART0 (`0x101F1000`).

## Features

- Exception vector table relocation (`0x00010000` -> `0x00000000`) and banked IRQ/SVC stacks
- PL011 UART0 MMIO polling TX and RX serial driver (`0x101F1000`)
- PL190 Vectored Interrupt Controller (`0x10140000`) routing SP804 Timer0 IRQ4 (`0x101E2000`)
- Interactive UART monitor supporting `help`, `ticks`, `echo <text>`, `info`, and `halt`
- Automated QEMU serial verification (`tests/verify_qemu.py`)

## Build and Verify

```sh
make all
make test-qemu
make clean
```

## License

MIT
