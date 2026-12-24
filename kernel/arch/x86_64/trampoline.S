/* 1 MiB altındaki bir sayfaya kopyalanır; mutlak adresleri smp.c doldurur. */
.section .rodata,"a",@progbits
.balign 16
.global trampoline_start
trampoline_start:
.code16
    cli
    cld
    mov %cs, %ax
    mov %ax, %ds
    lgdtl (trampoline_gdt_pointer - trampoline_start)
    mov %cr4, %eax
    or $(1 << 5), %eax
    mov %eax, %cr4
    mov (trampoline_cr3 - trampoline_start), %eax
    mov %eax, %cr3
    mov $0xc0000080, %ecx
    mov (trampoline_efer - trampoline_start), %eax
    xor %edx, %edx
    wrmsr
    mov $0x80010033, %eax
    mov %eax, %cr0
    ljmpl *(trampoline_target - trampoline_start)

.code64
.global trampoline_long
trampoline_long:
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    xor %eax, %eax
    mov %ax, %fs
    mov %ax, %gs
    mov trampoline_stack(%rip), %rsp
    mov trampoline_cpu(%rip), %rdi
    xor %ebp, %ebp
    mov trampoline_entry(%rip), %rax
    call *%rax
1:
    cli
    hlt
    jmp 1b

.balign 8
trampoline_gdt:
    .quad 0
    .quad 0x00af9a000000ffff
    .quad 0x00cf92000000ffff
.global trampoline_gdt_pointer
trampoline_gdt_pointer:
    .short trampoline_gdt_pointer - trampoline_gdt - 1
    .long trampoline_gdt - trampoline_start
    .balign 4
.global trampoline_target
trampoline_target:
    .long trampoline_long - trampoline_start
    .short 0x08
    .balign 8
.global trampoline_cr3
trampoline_cr3:
    .quad 0
.global trampoline_efer
trampoline_efer:
    .quad 0
.global trampoline_stack
trampoline_stack:
    .quad 0
.global trampoline_cpu
trampoline_cpu:
    .quad 0
.global trampoline_entry
trampoline_entry:
    .quad 0
.global trampoline_end
trampoline_end:

.section .note.GNU-stack,"",@progbits
