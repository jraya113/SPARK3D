/* For the programs in esp32_program.c. PROGRAM and MEMORY_START come from build_esp32_programs.sh. */
ENTRY(Main)
SECTIONS
{
    .text PROGRAM : { *(.literal* .text*) }
    .data MEMORY_START : { *(.rodata* .srodata* .data* .sdata* .bss* .sbss*) }
}
