# LOADFIX.COM: runs a program above the first 64 KB, like MS-DOS LOADFIX, but reserves only what is free below it.
# EXEPACK-packed programs fail there with "Packed file is corrupt"; DOS=HIGH puts them there.
# LOADFIX program [arguments]; a name without extension is tried as .COM, then .EXE.
        .code16
        .text
        .globl _start
_start:
        movw    $stack_top, %sp
        movw    $end_all + 15, %bx      # keep only this program
        shrw    $4, %bx
        movw    %bx, %dx
        movb    $0x4a, %ah
        int     $0x21
        movw    %cs, %ax                # and reserve the rest of the first 64 KB after it:
        addw    %dx, %ax                # the next free block then starts at 1000h
        movw    $0x1000 - 2, %bx
        subw    %ax, %bx
        jbe     0f
        movb    $0x48, %ah
        int     $0x21
0:

        movw    $0x81, %si              # program name: the first word of the command tail
1:      lodsb
        cmpb    $' ', %al
        je      1b
        cmpb    $9, %al
        je      1b
        decw    %si
        movw    $prog, %di
2:      lodsb
        cmpb    $' ', %al
        jbe     3f
        cmpb    $'.', %al
        jne     4f
        movb    $1, hasdot
4:      stosb
        jmp     2b
3:      decw    %si
        cmpw    $prog, %di
        je      usage
        movb    $0, (%di)
        movw    %di, nameend

        movw    $tail + 1, %di          # the rest is the program's command tail
        xorw    %cx, %cx
5:      lodsb
        cmpb    $13, %al
        je      6f
        stosb
        incw    %cx
        jmp     5b
6:      movb    $13, (%di)
        movb    %cl, tail
        movw    $tail + 1, %si          # and its two FCBs, as DOS fills them
        movw    $fcb1, %di
        movw    $0x2901, %ax
        int     $0x21
        movw    $fcb2, %di
        movw    $0x2901, %ax
        int     $0x21
        movw    %cs, pb_tail + 2
        movw    %cs, pb_fcb1 + 2
        movw    %cs, pb_fcb2 + 2

run:    movw    $prog, %dx
        movw    $pb, %bx
        movw    %sp, savesp
        movw    $0x4b00, %ax
        int     $0x21
        movw    %cs, %bx                # DOS 2 keeps only CS:IP across EXEC
        movw    %bx, %ss
        movw    %cs:savesp, %sp
        movw    %bx, %ds
        movw    %bx, %es
        jnc     done
        cmpb    $0, hasdot
        jne     fail
        movw    extp, %si               # not found: try the next extension
        cmpb    $0, (%si)
        je      fail
        movw    nameend, %di
        movw    $5, %cx
        rep movsb
        movw    %si, extp
        jmp     run

done:   movb    $0x4d, %ah              # pass on the program's exit code
        int     $0x21
        movb    $0x4c, %ah
        int     $0x21
usage:  movw    $msg_usage, %dx
        jmp     7f
fail:   movw    $msg_fail, %dx
7:      movb    $9, %ah
        int     $0x21
        movw    $0x4c01, %ax
        int     $0x21

msg_usage: .ascii "LOADFIX program [arguments]: runs it above the first 64 KB\r\n$"
msg_fail:  .ascii "LOADFIX: cannot run that program\r\n$"
exts:   .asciz  ".COM"
        .asciz  ".EXE"
        .byte   0
extp:   .word   exts
hasdot: .byte   0
nameend: .word  0
savesp: .word   0
pb:     .word   0                       # EXEC block: inherit the environment
pb_tail: .word  tail, 0
pb_fcb1: .word  fcb1, 0
pb_fcb2: .word  fcb2, 0
tail:   .space  129
prog:   .space  134
fcb1:   .space  37
fcb2:   .space  37
        .space  256
stack_top:
end_all:
