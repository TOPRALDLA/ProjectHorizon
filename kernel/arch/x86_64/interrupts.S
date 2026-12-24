.section .text,"ax",@progbits
.code64

/*
 * Kesme giriş kuralı: hata kodu üretmeyen vektörler için 0 eklenir, sonra vektör
 * numarası ve 15 genel yazmaç saklanır. Sonuç struct interrupt_frame'dir (176 bayt).
 * İşlemci RSP'yi 16'ya hizaladığı için call anında yığın hizası doğrudur.
 * Red zone kapalıdır; çekirdek SIMD yazmacı kullanmaz.
 */
.altmacro
.macro stub number
    .balign 16
    .if (\number == 8) || (\number >= 10 && \number <= 14) || (\number == 17) || (\number == 21) || (\number == 29) || (\number == 30)
    .else
    pushq $0
    .endif
    pushq $\number
    jmp interrupt_common
.endm

.balign 16
.global interrupt_stubs
interrupt_stubs:
.set index, 0
.rept 256
    stub %index
    .set index, index + 1
.endr


.balign 16
.global interrupt_stubs_end
interrupt_stubs_end:
interrupt_common:
    /* Kullanıcı modundan gelindiyse GS, struct cpu'ya çevrilir. */
    testb $3, 24(%rsp)
    jz 1f
    swapgs
1:
    push %rax
    push %rbx
    push %rcx
    push %rdx
    push %rsi
    push %rdi
    push %rbp
    push %r8
    push %r9
    push %r10
    push %r11
    push %r12
    push %r13
    push %r14
    push %r15
    cld
    mov %rsp, %rdi
    call interrupt_dispatch
    cli
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %r11
    pop %r10
    pop %r9
    pop %r8
    pop %rbp
    pop %rdi
    pop %rsi
    pop %rdx
    pop %rcx
    pop %rbx
    pop %rax
    add $16, %rsp
    testb $3, 8(%rsp)
    jz 1f
    swapgs
1:
    iretq

/* _Noreturn void enter_user(rip, rsp, argc, argv) */
.global enter_user
enter_user:
    cli
    pushq $0x2b
    pushq %rsi
    pushq $0x202
    pushq $0x33
    pushq %rdi
    mov %rdx, %rdi
    mov %rcx, %rsi
    xor %eax, %eax
    xor %ebx, %ebx
    xor %ecx, %ecx
    xor %edx, %edx
    xor %ebp, %ebp
    xor %r8d, %r8d
    xor %r9d, %r9d
    xor %r10d, %r10d
    xor %r11d, %r11d
    xor %r12d, %r12d
    xor %r13d, %r13d
    xor %r14d, %r14d
    xor %r15d, %r15d
    swapgs
    iretq

/* void context_switch(uint64_t *old_rsp, uint64_t new_rsp) */
.global context_switch
.type context_switch,@function
context_switch:
    push %rbp
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    mov %rsp, (%rdi)
    mov %rsi, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    pop %rbp
    ret

.section .rodata,"a",@progbits
.balign 16
.global font_start
font_start:
    .incbin "assets/fixed-8x16.psf"
.global font_end
font_end:
.balign 16
.global ui_font_start
ui_font_start:
    .incbin "assets/miyabi.fnt"

.section .note.GNU-stack,"",@progbits
