# TBCHECK.COM: reports what the PoC needs from the machine: VT-x, its MSR, and an HDA controller.
        .code16
        .text
        .globl _start
_start:
        movl    $1, %eax
        cpuid
        andl    $0x20, %ecx             # CPUID.1:ECX.VMX
        movl    %ecx, vmx
        movw    $s_vmx, %dx
        call    puts
        movw    $s_no, %dx
        cmpl    $0, vmx
        je      1f
        movw    $s_yes, %dx
1:      call    puts
        cmpl    $0, vmx
        je      2f                      # the MSR faults without VMX
        movw    $s_fc, %dx
        call    puts
        movl    $0x3a, %ecx             # IA32_FEATURE_CONTROL
        rdmsr
        movw    $8, %cx
        call    hex
        movw    $s_crlf, %dx
        call    puts

# shortcut: bus 0, function 0 only; enough for QEMU, scan all buses for real PCs
2:      xorw    %bx, %bx
3:      movzwl  %bx, %eax
        shll    $11, %eax
        orl     $0x80000008, %eax       # class code register
        movw    $0xcf8, %dx
        outl    %eax, %dx
        movw    $0xcfc, %dx
        inl     %dx, %eax
        shrl    $16, %eax
        cmpw    $0x0403, %ax            # multimedia / HD audio
        je      4f
        incw    %bx
        cmpw    $32, %bx
        jb      3b
        movw    $s_none, %dx
        call    puts
        jmp     5f
4:      movw    $s_hda, %dx
        call    puts
        movzwl  %bx, %eax
        shll    $24, %eax
        movw    $2, %cx
        call    hex
        movw    $s_id, %dx
        call    puts
        movzwl  %bx, %eax
        shll    $11, %eax
        orl     $0x80000000, %eax       # vendor and device ID
        movw    $0xcf8, %dx
        outl    %eax, %dx
        movw    $0xcfc, %dx
        inl     %dx, %eax
        movl    %eax, id                # device in the high word, vendor in the low
        shll    $16, %eax
        movw    $4, %cx
        call    hex
        movb    $':', %dl
        movb    $2, %ah
        int     $0x21
        movl    id, %eax
        movw    $4, %cx
        call    hex
        movw    $s_crlf, %dx
        call    puts
5:      movw    $0x4c00, %ax
        int     $0x21

puts:   movb    $9, %ah
        int     $0x21
        ret

# prints the top CX hex digits of EAX
hex:    roll    $4, %eax
        pushl   %eax
        andb    $0x0f, %al
        addb    $'0', %al
        cmpb    $'9', %al
        jbe     6f
        addb    $7, %al
6:      movb    %al, %dl
        movb    $2, %ah
        int     $0x21
        popl    %eax
        loop    hex
        ret

s_vmx:  .ascii  "VMX: $"
s_yes:  .ascii  "yes\r\n$"
s_no:   .ascii  "no\r\n$"
s_fc:   .ascii  "IA32_FEATURE_CONTROL: $"
s_hda:  .ascii  "HDA: dev $"
s_id:   .ascii  " id $"
s_none: .ascii  "HDA: none\r\n$"
s_crlf: .ascii  "\r\n$"
vmx:    .long   0
id:     .long   0
