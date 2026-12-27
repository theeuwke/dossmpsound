# SBTEST.COM: Sound Blaster at 220h, IRQ 7, DMA 1, driven as DOS games do: DSP reset and version,
# an IRQ by command F2h, then 2 s of a 440 Hz tone by auto-init DMA, each half refilled from the IRQ.
# Other settings: as --defsym SB=0x240 --defsym IRQ=5 --defsym DMA=3 (IRQ 3-7, DMA 0, 1 or 3).
        .code16
        .text
        .globl _start
        .ifndef SB
        .set    SB, 0x220
        .endif
        .ifndef IRQ
        .set    IRQ, 7
        .endif
        .ifndef DMA
        .set    DMA, 1
        .endif
        .set    VEC, 8 + IRQ
        .if DMA == 0
        .set    PAGE, 0x87
        .elseif DMA == 1
        .set    PAGE, 0x83
        .else
        .set    PAGE, 0x82
        .endif
        .set    RATE_TC, 211            # 1000000 / (256 - 211) = 22222 Hz
        .set    OSC_E, 8151             # 2 sin(pi 440 / 22222) * 65536: Minsky circle step for 440 Hz
_start:
        movw    $SB + 6, %dx            # DSP reset
        movb    $1, %al
        outb    %al, %dx
        inb     %dx, %al
        inb     %dx, %al
        inb     %dx, %al
        xorb    %al, %al
        outb    %al, %dx
        call    dsp_read
        jc      nodsp
        cmpb    $0xaa, %al
        jne     nodsp
        movw    $msg_ver, %dx
        call    puts
        movb    $0xe1, %al
        call    dsp_write
        call    dsp_read
        call    hex2
        movb    $'.', %dl
        call    putc
        call    dsp_read
        call    hex2
        movw    $msg_crlf, %dx
        call    puts

        cli                             # hook the IRQ = INT 08h + IRQ, unmask it
        xorw    %ax, %ax
        movw    %ax, %es
        movl    %es:VEC * 4, %eax
        movl    %eax, oldvec
        movw    $isr, %es:VEC * 4
        movw    %cs, %es:VEC * 4 + 2
        inb     $0x21, %al
        movb    %al, oldmask
        andb    $~(1 << IRQ) & 0xff, %al
        outb    %al, $0x21
        sti
        movb    $0xf2, %al              # force an IRQ
        call    dsp_write
        movw    $2, %cx
        call    wait
        movw    $msg_noirq, %dx
        cmpw    $1, irqs
        jne     1f
        movw    $msg_irq, %dx
1:      call    puts

        xorl    %eax, %eax              # DMA buffer: 4 KB, 4 KB aligned, so it never crosses a 64 KB page
        movw    %cs, %ax
        shll    $4, %eax
        addl    $bufarea + 4095, %eax
        andl    $0xfffff000, %eax
        movl    %eax, dmaphys
        shrl    $4, %eax
        movw    %ax, dmaseg
        xorw    %di, %di
        call    fill
        call    fill
        movb    $4 + DMA, %al           # mask the channel
        outb    %al, $0x0a
        xorb    %al, %al
        outb    %al, $0x0c              # clear the flip-flop
        movb    $0x58 + DMA, %al        # single, auto-init, memory to device
        outb    %al, $0x0b
        movl    dmaphys, %eax
        outb    %al, $DMA * 2
        movb    %ah, %al
        outb    %al, $DMA * 2
        shrl    $16, %eax
        outb    %al, $PAGE
        movb    $0xff, %al              # 4096 bytes
        outb    %al, $DMA * 2 + 1
        movb    $0x0f, %al
        outb    %al, $DMA * 2 + 1
        movb    $DMA, %al               # unmask
        outb    %al, $0x0a

        movb    $0xd1, %al              # speaker on
        call    dsp_write
        movb    $0x40, %al
        call    dsp_write
        movb    $RATE_TC, %al
        call    dsp_write
        movb    $0x48, %al              # block = half the buffer
        call    dsp_write
        movb    $0xff, %al
        call    dsp_write
        movb    $0x07, %al
        call    dsp_write
        movw    $0, irqs
        movb    $1, playing
        movb    $0x1c, %al              # auto-init 8-bit output
        call    dsp_write
        movw    $36, %cx                # 2 s
        call    wait
        movb    $0, playing
        movw    irqs, %si
        movb    $0xda, %al              # stop after this block
        call    dsp_write
        movw    $3, %cx
        call    wait
        movb    $0xd3, %al              # speaker off
        call    dsp_write
        movb    $4 + DMA, %al
        outb    %al, $0x0a

        cli                             # restore the IRQ
        xorw    %ax, %ax
        movw    %ax, %es
        movl    oldvec, %eax
        movl    %eax, %es:VEC * 4
        movb    oldmask, %al
        outb    %al, $0x21
        sti
        movw    $msg_blocks, %dx
        call    puts
        movw    %si, %ax
        call    dec2
        movw    $msg_bad, %dx           # 1.98 s / 92 ms = 21.4 blocks
        cmpw    $20, %si
        jb      2f
        cmpw    $23, %si
        ja      2f
        movw    $msg_ok, %dx
2:      call    puts
        movw    $0x4c00, %ax
        int     $0x21
nodsp:  movw    $msg_nodsp, %dx
        call    puts
        movw    $0x4c01, %ax
        int     $0x21

isr:    pushal
        pushw   %ds
        pushw   %es
        pushw   %cs
        popw    %ds
        movw    $SB + 0xe, %dx          # acknowledge the DSP
        inb     %dx, %al
        incw    irqs
        cmpb    $0, playing
        je      1f
        movw    half, %di               # refill the half that just played
        call    fill
        xorw    $2048, half
1:      movb    $0x20, %al
        outb    %al, $0x20
        popw    %es
        popw    %ds
        popal
        iret

fill:   movw    dmaseg, %es             # 2048 samples of 440 Hz at es:di
        movl    osc_x, %eax
        movl    osc_y, %ebx
        movw    $2048, %cx
1:      movl    %ebx, %esi              # x -= e y; y += e x
        imull   $OSC_E, %esi
        sarl    $16, %esi
        subl    %esi, %eax
        movl    %eax, %esi
        imull   $OSC_E, %esi
        sarl    $16, %esi
        addl    %esi, %ebx
        movl    %eax, %edx
        sarl    $8, %edx
        addb    $128, %dl
        movb    %dl, %es:(%di)
        incw    %di
        loop    1b
        movl    %eax, osc_x
        movl    %ebx, osc_y
        ret

dsp_write:                              # al
        pushw   %cx
        pushw   %dx
        movb    %al, %ah
        movw    $SB + 0xc, %dx
        movw    $0xffff, %cx
1:      inb     %dx, %al
        testb   $0x80, %al
        loopnz  1b
        movb    %ah, %al
        outb    %al, %dx
        popw    %dx
        popw    %cx
        ret

dsp_read:                               # al, carry on time-out
        pushw   %cx
        pushw   %dx
        movw    $SB + 0xe, %dx
        movw    $0xffff, %cx
1:      inb     %dx, %al
        testb   $0x80, %al
        jnz     2f
        loop    1b
        stc
        jmp     3f
2:      movw    $SB + 0xa, %dx
        inb     %dx, %al
        clc
3:      popw    %dx
        popw    %cx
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

puts:   movb    $9, %ah
        int     $0x21
        ret
putc:   movb    $2, %ah
        int     $0x21
        ret
hex2:   pushw   %ax                     # al as two hex digits
        shrb    $4, %al
        call    1f
        popw    %ax
1:      andb    $15, %al
        addb    $'0', %al
        cmpb    $'9', %al
        jbe     2f
        addb    $7, %al
2:      movb    %al, %dl
        jmp     putc
dec2:   cmpw    $99, %ax                # ax as two decimal digits, at most 99
        jbe     1f
        movw    $99, %ax
1:      aam
        addw    $0x3030, %ax
        pushw   %ax
        movb    %ah, %dl
        call    putc
        popw    %ax
        movb    %al, %dl
        jmp     putc

irqs:    .word  0
half:    .word  0
playing: .byte  0
oldmask: .byte  0
oldvec:  .long  0
dmaphys: .long  0
dmaseg:  .word  0
osc_x:   .long  0
osc_y:   .long  25600               # amplitude 100 after >> 8
msg_ver:    .ascii "SBTEST: DSP version $"
msg_crlf:   .ascii "\r\n$"
msg_irq:   .ascii "SBTEST: IRQ "
           .byte  '0' + IRQ
           .ascii " ok\r\n$"
msg_noirq:  .ascii "SBTEST: no IRQ\r\n$"
msg_blocks: .ascii "SBTEST: blocks in 2 s: $"
msg_ok:     .ascii "\r\nSBTEST: playback ok\r\n$"
msg_bad:    .ascii "\r\nSBTEST: playback wrong\r\n$"
msg_nodsp:  .ascii "SBTEST: no DSP\r\n$"
bufarea:
