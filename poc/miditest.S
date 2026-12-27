# MIDITEST.COM: MPU-401 at 330h, driven as DOS games do: reset and UART mode, each answered by FEh,
# then MIDITEST on an MT-32's display (SysEx; a GM synth ignores it),
# then 2 s of a 440 Hz sine: GS bank 8, program 81 (Sine Wave), note A4, on channel 2, which an MT-32 also plays (as Sax 3).
# Other port: as --defsym MPU=0x300.
        .code16
        .text
        .globl _start
        .ifndef MPU
        .set    MPU, 0x330
        .endif
_start:
        movb    $0xff, %al              # reset
        call    mpu_cmd
        jc      nompu
        movb    $0x3f, %al              # UART mode
        call    mpu_cmd
        jc      nompu
        movw    $msg_ok, %dx
        call    puts
        movw    $note_on, %si
        movw    $(note_off - note_on), %cx
        call    send
        movw    $36, %cx                # 2 s
        call    wait
        movw    $note_off, %si
        movw    $(note_end - note_off), %cx
        call    send
        movw    $9, %cx                 # let the release finish
        call    wait
        movw    $msg_done, %dx
        call    puts
        movb    $0xff, %al              # back out of UART mode
        movw    $MPU + 1, %dx
        outb    %al, %dx
        ret
nompu:  movw    $msg_nompu, %dx
        jmp     puts

mpu_cmd:                                # al = command; carry unless the MPU answers FEh
        movw    $MPU + 1, %dx
        outb    %al, %dx
        movw    $0xffff, %cx
1:      inb     %dx, %al
        testb   $0x80, %al
        jz      2f
        loop    1b
        stc
        ret
2:      movw    $MPU, %dx
        inb     %dx, %al
        cmpb    $0xfe, %al
        je      3f
        stc
        ret
3:      clc
        ret

send:   lodsb                           # cx bytes at si to the data port, each when the MPU is ready
        movb    %al, %ah
        movw    $MPU + 1, %dx
1:      inb     %dx, %al
        testb   $0x40, %al
        jnz     1b
        movb    %ah, %al
        decw    %dx
        outb    %al, %dx
        loop    send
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

note_on:  .byte 0xf0, 0x41, 0x10, 0x16, 0x12, 0x20, 0x00, 0x00, 0x4d, 0x49, 0x44, 0x49, 0x54, 0x45, 0x53, 0x54, 0x7d, 0xf7
          .byte 0xb1, 0x00, 0x08, 0xc1, 0x50, 0xb1, 0x07, 0x7f, 0x91, 0x45, 0x7f
note_off: .byte 0x81, 0x45, 0x00
note_end:
msg_ok:    .ascii "MIDITEST: MPU-401 ok\r\n$"
msg_done:  .ascii "MIDITEST: tone done\r\n$"
msg_nompu: .ascii "MIDITEST: no MPU-401\r\n$"
