.section .multiboot,"a",@progbits
.balign 8
header_start:
    .long 0xe85250d6
    .long 0
    .long header_end - header_start
    .long -(0xe85250d6 + (header_end - header_start))
    /* İsteğe bağlı framebuffer isteği; çözünürlüğü GRUB seçer. */
    .short 5
    .short 1
    .long 20
    .long 0
    .long 0
    .long 32
    .balign 8
    .short 0
    .short 0
    .long 8
header_end:

.section .boot.text,"ax",@progbits
.code32
.global multiboot_entry
.type multiboot_entry,@function
multiboot_entry:
    cli
    cld
    mov $boot_stack_top, %esp
    cmp $0x36d76289, %eax
    jne boot_halt
    mov %ebx, %esi

    /* Check that extended CPUID and long mode are available. */
    mov $0x80000000, %eax
    cpuid
    cmp $0x80000001, %eax
    jb boot_halt
    mov $0x80000001, %eax
    cpuid
    test $(1 << 29), %edx
    jz boot_halt

    /* Geçiş için ilk 4 GiB, 2 MiB sayfalarla birebir eşlenir. */
    mov $boot_pdpt, %eax
    or $3, %eax
    mov %eax, boot_pml4
    movl $0, boot_pml4 + 4
    mov $boot_pd, %eax
    or $3, %eax
    mov $boot_pdpt, %edi
    mov $4, %ecx
1:
    mov %eax, (%edi)
    movl $0, 4(%edi)
    add $0x1000, %eax
    add $8, %edi
    loop 1b
    mov $boot_pd, %edi
    mov $0x83, %eax
    mov $2048, %ecx
1:
    mov %eax, (%edi)
    movl $0, 4(%edi)
    add $0x200000, %eax
    add $8, %edi
    loop 1b

    lgdt gdt_pointer
    mov %cr4, %eax
    or $(1 << 5), %eax
    mov %eax, %cr4
    mov $boot_pml4, %eax
    mov %eax, %cr3
    mov $0xc0000080, %ecx
    rdmsr
    or $(1 << 8), %eax
    wrmsr
    mov %cr0, %eax
    or $(1 << 31), %eax
    mov %eax, %cr0
    ljmp $0x08, $long_mode_entry

boot_halt:
    cli
2:
    hlt
    jmp 2b

.code64
long_mode_entry:
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov %ax, %fs
    mov %ax, %gs
    mov $boot_stack_top, %rsp
    xor %ebp, %ebp
    mov $0x36d76289, %edi
    mov %esi, %esi
    call kernel_main
3:
    cli
    hlt
    jmp 3b
.size multiboot_entry, . - multiboot_entry

.section .rodata,"a",@progbits
.balign 8
gdt:
    .quad 0
    .quad 0x00af9a000000ffff
    .quad 0x00cf92000000ffff
gdt_end:
gdt_pointer:
    .short gdt_end - gdt - 1
    .long gdt

.section .bss,"aw",@nobits
.balign 4096
boot_pml4:
    .skip 4096
boot_pdpt:
    .skip 4096
boot_pd:
    .skip 16384
.balign 16
boot_stack:
    .skip 32768
boot_stack_top:

.section .note.GNU-stack,"",@progbits
