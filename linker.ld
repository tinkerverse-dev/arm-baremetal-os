ENTRY(_start)
SECTIONS
{
    . = 0x00010000;
    .text : {
        *(.text.boot)
        *(.text*)
    }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    .bss (NOLOAD) : {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss*) *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    }
    . = ALIGN(16);
    . += 0x4000;
    _irq_stack_top = .;
    . += 0x8000;
    _svc_stack_top = .;
}
