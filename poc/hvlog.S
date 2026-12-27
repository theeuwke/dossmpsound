# HVLOG.COM: prints the hypervisor's log (what it also sends to COM1), read through CPUID leaf 'HVLG'.
# HVLOG > C:\HV\LOG.TXT saves it.
        .code16
        .text
        .globl _start
_start:
        movl    $0x48564c47, %eax
        movl    $-1, %ecx
        cpuid
        cmpl    $0x48564c47, %ebx
        jne     nohv
        movl    %eax, len
        xorl    %esi, %esi
next:   cmpl    len, %esi
        jae     done
        movl    $0x48564c47, %eax
        movl    %esi, %ecx
        cpuid
        movl    %ebx, buf
        movl    %ecx, buf+4
        movl    %edx, buf+8
        movl    len, %ecx
        subl    %esi, %ecx
        cmpl    $12, %ecx
        jbe     1f
        movl    $12, %ecx
1:      movb    $0x40, %ah              # write to stdout, so it can be redirected
        movw    $1, %bx
        movw    $buf, %dx
        int     $0x21
        addl    $12, %esi
        jmp     next
done:   ret
nohv:   movb    $9, %ah
        movw    $msg_nohv, %dx
        int     $0x21
        ret

msg_nohv: .ascii "HVLOG: hypervisor not running\r\n$"
len:    .long 0
buf:    .space 12
