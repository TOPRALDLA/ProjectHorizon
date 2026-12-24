OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(multiboot_entry)

PHDRS
{
    text PT_LOAD FLAGS(5);
    rodata PT_LOAD FLAGS(4);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = 1M;
    __kernel_start = .;

    .multiboot ALIGN(8) : { KEEP(*(.multiboot)) } :text
    .boot.text ALIGN(16) : { *(.boot.text) } :text
    .text ALIGN(4K) : { *(.text .text.*) } :text
    . = ALIGN(4K);
    __text_end = .;
    .rodata ALIGN(4K) : { *(.rodata .rodata.*) } :rodata
    . = ALIGN(4K);
    __rodata_end = .;
    .data ALIGN(4K) : { *(.data .data.*) } :data
    .bss ALIGN(4K) (NOLOAD) : {
        *(COMMON)
        *(.bss .bss.*)
    } :data

    . = ALIGN(4K);
    __kernel_end = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}

ASSERT(__kernel_end < 0x40000000, "Kernel exceeds the initial identity mapping")
