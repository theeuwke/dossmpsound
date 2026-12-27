# 64-bit entry from the trampoline, the VM-exit path, and host exception stubs.
        .section .text.entry, "ax"
        .globl  hv_start
hv_start:                               # rdi = struct params *, rsp = this CPU's stack
        cld
        call    hv_main
1:      cli
        hlt
        jmp     1b

        .text
        .globl  vmexit_entry
vmexit_entry:                           # pushes struct regs: rax rcx rdx rbx rsp rbp rsi rdi r8..r15
        pushq   %r15
        pushq   %r14
        pushq   %r13
        pushq   %r12
        pushq   %r11
        pushq   %r10
        pushq   %r9
        pushq   %r8
        pushq   %rdi
        pushq   %rsi
        pushq   %rbp
        pushq   $0                      # guest rsp lives in the VMCS
        pushq   %rbx
        pushq   %rdx
        pushq   %rcx
        pushq   %rax
        movq    %rsp, %rdi
        call    vmexit_handler
        popq    %rax
        popq    %rcx
        popq    %rdx
        popq    %rbx
        addq    $8, %rsp
        popq    %rbp
        popq    %rsi
        popq    %rdi
        popq    %r8
        popq    %r9
        popq    %r10
        popq    %r11
        popq    %r12
        popq    %r13
        popq    %r14
        popq    %r15
        vmresume
        call    vmresume_failed
1:      cli
        hlt
        jmp     1b

        .globl  isr_stubs               # 256 stubs, 16 bytes apart
        .align  16
isr_stubs:
        .set    v, 0
        .rept   256
        .align  16
        .if     (v == 8) || (v == 10) || (v == 11) || (v == 12) || (v == 13) || (v == 14) || (v == 17) || (v == 21) || (v == 29) || (v == 30)
        .else
        pushq   $0
        .endif
        pushq   $v
        jmp     isr_common
        .set    v, v + 1
        .endr
isr_common:
        movq    %rsp, %rdi
        call    host_fault
1:      cli
        hlt
        jmp     1b
