CLANG ?= $(shell if [ -x /opt/homebrew/opt/llvm/bin/clang ]; then echo /opt/homebrew/opt/llvm/bin/clang; else echo clang; fi)
LD_LLD ?= $(shell if [ -x /opt/homebrew/bin/ld.lld ]; then echo /opt/homebrew/bin/ld.lld; else echo ld.lld; fi)
OBJCOPY ?= $(shell if [ -x /opt/homebrew/opt/llvm/bin/llvm-objcopy ]; then echo /opt/homebrew/opt/llvm/bin/llvm-objcopy; else echo llvm-objcopy; fi)
PYTHON ?= python3

ASFLAGS = --target=armv7a-none-eabi -mcpu=cortex-a8 -marm -ffreestanding -Wall -Wextra -Werror
CFLAGS = --target=armv7a-none-eabi -mcpu=cortex-a8 -marm -ffreestanding -nostdlib -mfloat-abi=soft -fno-stack-protector -std=c11 -Wall -Wextra -Werror -O2

.PHONY: all test-qemu clean

all: build/kernel.elf build/kernel.bin

build/start.o: src/start.S
	@mkdir -p build
	$(CLANG) $(ASFLAGS) -c src/start.S -o build/start.o

build/kernel.o: src/kernel.c
	@mkdir -p build
	$(CLANG) $(CFLAGS) -c src/kernel.c -o build/kernel.o

build/kernel.elf: build/start.o build/kernel.o linker.ld
	$(LD_LLD) -T linker.ld build/start.o build/kernel.o -o build/kernel.elf

build/kernel.bin: build/kernel.elf
	$(OBJCOPY) -O binary build/kernel.elf build/kernel.bin

test-qemu: build/kernel.elf
	$(PYTHON) tests/verify_qemu.py build/kernel.elf

clean:
	rm -rf build *.o *.elf *.bin
