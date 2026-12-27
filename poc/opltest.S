# OPLTEST.COM: AdLib detection, OPL timer rates, then a 440 Hz tone on channel 0 for 2 seconds, as a DOS game would do it.
        .code16
        .text
        .globl _start
_start:
        movw    $0x0460, %ax            # reset both timers
        call    opl
        movw    $0x0480, %ax            # reset the IRQ flag
        call    opl
        movw    $0x388, %dx
        inb     %dx, %al
        movb    %al, s1
        movw    $0x02ff, %ax            # timer 1 = 0xff
        call    opl
        movw    $0x0421, %ax            # start timer 1
        call    opl
        movw    $0x388, %dx
        movw    $200, %cx
1:      inb     %dx, %al                # wait well over 80 us
        loop    1b
        movb    %al, s2
        movw    $0x0460, %ax
        call    opl
        movw    $0x0480, %ax
        call    opl
        movw    $msg_none, %dx
        testb   $0xe0, s1
        jnz     2f
        movb    s2, %al
        andb    $0xe0, %al
        cmpb    $0xc0, %al
        jne     2f
        movw    $msg_found, %dx
2:      movb    $9, %ah
        int     $0x21

        # Timer rate: count overflows over 20 BIOS ticks (1099 ms), clearing the flags after each.
        movw    $0x0200, %ax            # timer 1 = 0: 256 x 80 us = 20.48 ms, 53 overflows
        call    opl
        movw    $0x0300, %ax            # timer 2 = 0: 256 x 320 us = 81.92 ms, 13 overflows
        call    opl
        movw    $1, %cx                 # start on a tick edge
        call    wait
        movw    $0x40, %ax
        movw    %ax, %es
        movw    $0x0403, %ax            # start both
        call    opl
        movw    %es:0x6c, %bx
        movw    $0x388, %dx
        inb     %dx, %al
        movb    %al, s3                 # no flag yet
        xorw    %si, %si
        xorw    %di, %di
5:      movw    $0x388, %dx
        inb     %dx, %al
        testb   $0x40, %al
        jz      6f
        incw    %si
6:      testb   $0x20, %al
        jz      7f
        incw    %di
7:      testb   $0x60, %al
        jz      8f
        movw    $0x0480, %ax            # clear the flags; the timers run on
        call    opl
8:      movw    %es:0x6c, %ax
        subw    %bx, %ax
        cmpw    $20, %ax
        jb      5b
        movw    $0x0460, %ax
        call    opl
        movw    $0x0480, %ax
        call    opl
        movw    $msg_t, %dx
        movb    $9, %ah
        int     $0x21
        movw    %si, %ax
        call    dec2
        movb    $' ', %dl
        movb    $2, %ah
        int     $0x21
        movw    %di, %ax
        call    dec2
        movw    $msg_tbad, %dx
        testb   $0x60, s3
        jnz     9f
        cmpw    $51, %si
        jb      9f
        cmpw    $55, %si
        ja      9f
        cmpw    $12, %di
        jb      9f
        cmpw    $14, %di
        ja      9f
        movw    $msg_tok, %dx
9:      movb    $9, %ah
        int     $0x21

        movw    $tone, %si
3:      lodsw
        cmpw    $0xffff, %ax
        je      4f
        call    opl
        jmp     3b
4:      movw    $36, %cx                # 2 s of BIOS ticks
        call    wait
        movw    $0xb012, %ax            # key off
        call    opl
        movw    $9, %cx
        call    wait
        movw    $msg_done, %dx
        movb    $9, %ah
        int     $0x21
        movw    $0x4c00, %ax
        int     $0x21

opl:    movw    $0x388, %dx             # ah = register, al = value
        xchgb   %ah, %al
        outb    %al, %dx
        movw    $6, %cx                 # 3.3 us
1:      inb     %dx, %al
        loop    1b
        incw    %dx
        movb    %ah, %al
        outb    %al, %dx
        decw    %dx
        movw    $35, %cx                # 23 us
2:      inb     %dx, %al
        loop    2b
        ret

wait:   pushw   %ds                     # cx = BIOS timer ticks
        movw    $0x40, %ax
        movw    %ax, %ds
        movw    0x6c, %bx
1:      movw    0x6c, %ax
        subw    %bx, %ax
        cmpw    %cx, %ax
        jb      1b
        popw    %ds
        ret

dec2:   cmpw    $99, %ax                # ax as two decimal digits, at most 99
        jbe     1f
        movw    $99, %ax
1:      aam
        addw    $0x3030, %ax
        pushw   %ax
        movb    %ah, %dl
        movb    $2, %ah
        int     $0x21
        popw    %ax
        movb    %al, %dl
        movb    $2, %ah
        int     $0x21
        ret

tone:   .word   0x2021, 0x403f, 0x60f0, 0x800f  # modulator: sustain, silent
        .word   0x2321, 0x4300, 0x63f0, 0x830f  # carrier: sustain, full volume
        .word   0xc030                          # FM, both speakers
        .word   0xa044, 0xb032                  # f-number 580, block 4 = 440 Hz, key on
        .word   0xffff
s1:     .byte   0
s2:     .byte   0
s3:     .byte   0
msg_t:     .ascii "OPLTEST: timer overflows in 1099 ms: $"
msg_tok:   .ascii "\r\nOPLTEST: timers ok\r\n$"
msg_tbad:  .ascii "\r\nOPLTEST: timers wrong\r\n$"
msg_found: .ascii "OPLTEST: OPL detected\r\n$"
msg_none:  .ascii "OPLTEST: no OPL\r\n$"
msg_done:  .ascii "OPLTEST: tone done\r\n$"
