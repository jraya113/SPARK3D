MEMORY {
    program (rx) : ORIGIN = PROGRAM, LENGTH = 64K
    memory (rwx) : ORIGIN = MEMORY_START, LENGTH = 16K
}
SECTIONS {
    .text : { KEEP(*(.first)) KEEP(*(.start)) *(.text*) *(.rodata* .srodata*) } > program
    .bss (NOLOAD) : { *(.bss* .sbss*) } > memory
    stack_top = ORIGIN(memory) + LENGTH(memory);
    /DISCARD/ : { *(.ARM.*) *(.comment) *(.note*) *(.riscv.attributes) *(.eh_frame*) }
}
