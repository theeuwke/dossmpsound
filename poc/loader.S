# VMXLOAD.COM [file [synth file [synth file]]]: loads the hypervisor (default HV.BIN) into an XMS block, and the synth's
# files into another: a soundfont, or the MT-32 control and PCM ROMs. It then switches to long mode, and comes back here
# as a VT-x guest. The same trampoline later starts the hidden core.
# The settings file is the hypervisor's file name with extension CFG; its mt32= or else its soundfont= is used when the
# command line names no synth file.
# The hypervisor reads that file and BLASTER from our memory before DOS resumes.
        .code16
        .text
        .globl _start

HV_KB   = 10240                 # 8 MB block + 2 MB to align it
BUF     = 0x8000                # file read buffer in our segment
CHUNK   = 0x7000
PT_OFF  = 0x700000              # hv.h
BSP_STACK = 0x700000            # hv.h
P       = 0xE00                 # params in the trampoline page; struct params in hv.h
P_CR3 = 0; P_RSP = 8; P_ENTRY = 16; P_HVPHYS = 24; P_AP = 32; P_TRAMP = 36
P_CS = 40; P_IP = 44; P_SS = 48; P_SP = 52; P_DS = 56; P_ES = 60; P_FS = 64; P_GS = 68
P_FLAGS = 72; P_CR0 = 76; P_CR4 = 80; P_GDT = 84; P_IDT = 90; P_SF = 96; P_SFLEN = 100; P_SFBLK = 104
P_CFG = 108; P_CFGLEN = 112; P_ENV = 116; P_SF2LEN = 120
CFGBUF  = 0x4000                # settings file text, after the trampoline page and before BUF
CFGMAX  = 0x3800

_start:
        smsw    %ax
        testb   $1, %al
        jnz     err_v86                 # EMM386 or similar: we cannot leave V86 mode
        movl    $1, %eax
        cpuid
        testl   $0x20, %ecx
        jz      err_vmx
        movw    $0x4300, %ax
        int     $0x2f
        cmpb    $0x80, %al
        jne     err_xms
        movw    $0x4310, %ax
        int     $0x2f
        movw    %bx, xms
        movw    %es, xms+2
        movw    %ds, %ax
        movw    %ax, %es
        movb    $0x09, %ah
        movw    $HV_KB, %dx
        lcall   *xms
        testw   %ax, %ax
        jz      err_xms
        movw    %dx, handle
        movb    $0x0c, %ah
        lcall   *xms
        testw   %ax, %ax
        jz      err_xms
        movw    %bx, lockaddr
        movw    %dx, lockaddr+2
        movb    $0x03, %ah              # A20 on
        lcall   *xms
        movl    lockaddr, %eax
        addl    $0x1fffff, %eax
        andl    $0xffe00000, %eax
        movl    %eax, hvphys
        subl    lockaddr, %eax
        movl    %eax, mv_dst
        movw    handle, %ax
        movw    %ax, mv_dh
        movw    %ds, mv_src+2

        movw    $0x81, %si              # command line: hypervisor file, then up to two synth files
        movw    $fname, %di
        call    word
        movw    $sfname, %di
        call    word
        movw    $sfname2, %di
        call    word

        movw    $fname, %si             # settings file: the same name with extension CFG
        movw    $cfgname, %di
        xorw    %bx, %bx                # bx: just past the last '.' of the file name
1:      lodsb
        stosb
        cmpb    $'\\', %al
        jne     2f
        xorw    %bx, %bx                # that '.' was in a folder name
2:      cmpb    $'.', %al
        jne     3f
        movw    %di, %bx
3:      testb   %al, %al
        jnz     1b
        testw   %bx, %bx
        jnz     4f
        movw    %di, %bx                # no extension: add one
        movb    $'.', -1(%bx)
4:      movl    $0x474643, (%bx)        # "CFG"
        movw    $0x3d00, %ax
        movw    $cfgname, %dx
        int     $0x21
        jc      7f                      # none: the defaults
        movw    %ax, %bx
        movb    $0x3f, %ah
        movw    $CFGMAX - 1, %cx
        movw    $CFGBUF, %dx
        int     $0x21
        jc      err_file
        movw    %ax, cfglen
        movw    %ax, %si
        movb    $0, CFGBUF(%si)
        movb    $0x3e, %ah
        int     $0x21

        cmpb    $0, sfname              # no synth file on the command line: mt32= or soundfont= from the settings file
        jne     7f
        movw    $key_mt32, %di
        movw    $4, %cx
        call    cfgkey
        cmpb    $0, sfname
        jne     7f
        movw    $key_sf, %di
        movw    $9, %cx
        call    cfgkey
7:
        movw    $fname, %dx
        call    openf
        call    readf

        cmpb    $0, sfname
        je      6f
        cmpb    $0, sfname2             # a second file: its size now, it is read after the first
        je      8f
        movw    $sfname2, %dx
        call    openf
        movl    %eax, sf2len
        movb    $0x3e, %ah
        movw    fh, %bx
        int     $0x21
8:      movw    $sfname, %dx
        call    openf
        movl    %eax, sflen
        addl    $0xfff, %eax            # the second file starts at the next 4 KB boundary
        andl    $0xfffff000, %eax
        movl    %eax, sf2off
        addl    sf2len, %eax
        leal    (%eax,%eax,2), %edx     # the files, a soundfont's samples as floats (twice the file), and 4 MB
        shrl    $10, %edx
        addl    $4097, %edx
        movl    %edx, %eax
        shll    $10, %eax
        movl    %eax, sfblk
        movb    $0x89, %ah              # XMS 3.0: blocks over 64 MB
        lcall   *xms
        testw   %ax, %ax
        jz      err_xms
        movw    %dx, sfhandle
        movb    $0x0c, %ah
        lcall   *xms
        testw   %ax, %ax
        jz      err_xms
        movw    %bx, sfphys
        movw    %dx, sfphys+2
        movw    sfhandle, %ax
        movw    %ax, mv_dh
        movl    $0, mv_dst
        call    readf
        cmpb    $0, sfname2
        je      6f
        movw    $sfname2, %dx
        call    openf
        movl    sf2off, %eax
        movl    %eax, mv_dst
        call    readf
6:
        movw    %cs, %ax                # trampoline page: first 4 KB boundary after our image
        movzwl  %ax, %eax
        shll    $4, %eax
        movl    %eax, %edx
        addl    $image_end + 0xfff, %eax
        andl    $0xfffff000, %eax
        movl    %eax, tphys
        subl    %edx, %eax
        movw    %ax, %bx                # bx = its offset in our segment
        movw    %ax, %di
        movw    $tramp_start, %si
        movw    $(tramp_end - tramp_start), %cx
        rep movsb
        leaw    P(%bx), %di
        movw    $0x100, %cx
        xorb    %al, %al
        rep stosb

        movl    $BSP_STACK + 0x80000000, P+P_RSP(%bx)  # HV_BASE + BSP_STACK
        movl    $0xffffffff, P+P_RSP+4(%bx)
        movl    $0x80000000, P+P_ENTRY(%bx)           # HV_BASE
        movl    $0xffffffff, P+P_ENTRY+4(%bx)
        movl    hvphys, %eax
        movl    %eax, P+P_HVPHYS(%bx)
        movl    tphys, %eax
        movl    %eax, P+P_TRAMP(%bx)
        movl    sfphys, %eax
        movl    %eax, P+P_SF(%bx)
        movl    sflen, %eax
        movl    %eax, P+P_SFLEN(%bx)
        movl    sfblk, %eax
        movl    %eax, P+P_SFBLK(%bx)
        movl    sf2len, %eax
        movl    %eax, P+P_SF2LEN(%bx)
        movw    %cs, %ax
        movzwl  %ax, %eax
        shll    $4, %eax
        addl    $CFGBUF, %eax
        movl    %eax, P+P_CFG(%bx)
        movzwl  cfglen, %eax
        movl    %eax, P+P_CFGLEN(%bx)
        movzwl  0x2c, %eax              # our environment segment, from the PSP
        shll    $4, %eax
        movl    %eax, P+P_ENV(%bx)
        movw    %cs, P+P_CS(%bx)
        movw    $resume, P+P_IP(%bx)
        movw    %ss, P+P_SS(%bx)
        movw    %ds, P+P_DS(%bx)
        movw    %es, P+P_ES(%bx)
        movw    %fs, P+P_FS(%bx)
        movw    %gs, P+P_GS(%bx)
        movl    %cr0, %eax
        movl    %eax, P+P_CR0(%bx)
        movl    %cr4, %eax
        movl    %eax, P+P_CR4(%bx)
        sgdtl   P+P_GDT(%bx)
        sidtl   P+P_IDT(%bx)
        pushfw
        popw    P+P_FLAGS(%bx)
        movw    %sp, P+P_SP(%bx)
        cli
        movl    tphys, %eax
        shrl    $4, %eax
        pushw   %ax
        pushw   $0
        lret                            # into the trampoline as the boot CPU

resume:                                 # now a VT-x guest; the hypervisor owns the CPU
        movw    $msg_ok, %dx
        movb    $9, %ah
        int     $0x21
        movw    $0x4c00, %ax
        int     $0x21

err_v86: movw   $msg_v86, %dx
        jmp     fail
err_vmx: movw   $msg_vmx, %dx
        jmp     fail
err_xms: movw   $msg_xms, %dx
        jmp     fail
err_file: movw  $msg_file, %dx         # "cannot read", then the file's name
        movb    $9, %ah
        int     $0x21
        movw    curname, %si
1:      lodsb
        testb   %al, %al
        jz      2f
        movb    %al, %dl
        movb    $2, %ah
        int     $0x21
        jmp     1b
2:      movw    $msg_crlf, %dx
fail:   movb    $9, %ah
        int     $0x21
        movw    handle, %dx
        call    xfree
        movw    sfhandle, %dx
        call    xfree
        movw    $0x4c01, %ax
        int     $0x21
xfree:  testw   %dx, %dx                # unlock and free XMS block dx, if any
        jz      1f
        pushw   %dx
        movb    $0x0d, %ah
        lcall   *xms
        popw    %dx
        movb    $0x0a, %ah
        lcall   *xms
1:      ret

word:   lodsb                           # next word at si -> C string at di (80 characters at most), if there is one;
        cmpb    $' ', %al               # a word ends at a blank, a ';' or the end of the line
        je      word
        cmpb    $9, %al
        je      word
        cmpb    $' ', %al
        jb      2f
        cmpb    $';', %al
        je      2f
        movw    $80, %cx
1:      stosb
        lodsb
        cmpb    $' ', %al
        jbe     3f
        cmpb    $';', %al
        loopne  1b
3:      movb    $0, %al
        stosb
2:      decw    %si                     # back on what ended it, for the next call
        ret

cfgkey: movw    $CFGBUF, %si            # key di (cx characters, lower case) in the settings file: its value's
        movw    %di, %bp                # first two words -> sfname, sfname2
        movw    %cx, %dx
10:     lodsb                           # start of a line: skip blanks
        cmpb    $' ', %al
        je      10b
        cmpb    $9, %al
        je      10b
        decw    %si
        movw    %bp, %di
        movw    %dx, %cx
11:     lodsb
        orb     $0x20, %al              # lower case
        cmpb    (%di), %al
        jne     13f
        incw    %di
        loop    11b
17:     lodsb                           # blanks, then '='
        cmpb    $' ', %al
        je      17b
        cmpb    $9, %al
        je      17b
        cmpb    $'=', %al
        jne     13f
        movw    $sfname, %di
        call    word
        movw    $sfname2, %di
        jmp     word
13:     movb    -1(%si), %al            # no match: on to the next line
16:     cmpb    $10, %al
        je      10b
        testb   %al, %al
        jz      18f
        lodsb
        jmp     16b
18:     ret

openf:  movw    %dx, curname            # open file dx: handle in fh, size in eax
        movw    $0x3d00, %ax
        int     $0x21
        jc      err_file
        movw    %ax, fh
        movw    %ax, %bx
        movw    $0x4202, %ax            # seek to the end for the size, then back
        xorw    %cx, %cx
        xorw    %dx, %dx
        int     $0x21
        pushw   %dx
        pushw   %ax
        movw    $0x4200, %ax
        xorw    %cx, %cx
        xorw    %dx, %dx
        int     $0x21
        popl    %eax
        ret

readf:  movb    $0x3f, %ah              # read fh to its end into XMS block mv_dh at offset mv_dst, then close it
        movw    fh, %bx
        movw    $CHUNK, %cx
        movw    $BUF, %dx
        int     $0x21
        jc      err_file
        testw   %ax, %ax
        jz      1f
        movw    %ax, %cx
        incw    %ax
        andw    $0xfffe, %ax            # XMS moves need an even length
        movzwl  %ax, %eax
        movl    %eax, mv_len
        movb    $0x0b, %ah
        movw    $mv, %si
        pushw   %cx
        lcall   *xms
        popw    %cx
        testw   %ax, %ax
        jz      err_xms
        movzwl  %cx, %eax
        addl    %eax, mv_dst
        cmpw    $CHUNK, %cx
        je      readf
1:      movb    $0x3e, %ah
        movw    fh, %bx
        int     $0x21
        ret

# ---- trampoline: copied to a 4 KB page, entered at offset 0 in real mode by the boot CPU or by SIPI ----
tramp_start:
        cli
        cld
        movw    %cs, %ax
        movw    %ax, %ds
        movw    %ax, %ss
        movw    $P, %sp
        movzwl  %ax, %ebx
        shll    $4, %ebx                # ebx = physical address of this page
        leal    (tgdt - tramp_start)(%ebx), %eax
        movl    %eax, tgdtr - tramp_start + 2
        lgdtl   tgdtr - tramp_start
        movl    %cr0, %eax
        orb     $1, %al
        movl    %eax, %cr0
        pushl   $0x08
        leal    (t32 - tramp_start)(%ebx), %eax
        pushl   %eax
        lretl
        .code32
t32:    movw    $0x10, %ax
        movw    %ax, %ds
        movw    %ax, %es
        movw    %ax, %ss
        movw    %ax, %fs
        movw    %ax, %gs
        leal    P(%ebx), %esp
        cmpl    $0, P+P_CR3(%ebx)
        jne     have_pt
        movl    P+P_HVPHYS(%ebx), %esi  # first entry: build the page tables
        leal    PT_OFF(%esi), %edi
        pushl   %edi
        xorl    %eax, %eax
        movl    $8*1024, %ecx
        rep stosl
        popl    %edi
        leal    0x1003(%edi), %eax
        movl    %eax, (%edi)            # PML4[0] -> identity PDPT
        leal    0x6003(%edi), %eax
        movl    %eax, 511*8(%edi)       # PML4[511] -> high PDPT
        leal    0x2003(%edi), %eax
        xorl    %ecx, %ecx
1:      movl    %eax, 0x1000(%edi,%ecx,8)
        addl    $0x1000, %eax
        incl    %ecx
        cmpl    $4, %ecx
        jb      1b
        movl    $0x83, %eax             # 2 MB pages: 0..4 GB identity
        xorl    %ecx, %ecx
2:      movl    %eax, 0x2000(%edi,%ecx,8)
        addl    $0x200000, %eax
        incl    %ecx
        cmpl    $2048, %ecx
        jb      2b
        leal    0x7003(%edi), %eax
        movl    %eax, 0x6000+510*8(%edi)
        leal    0x83(%esi), %eax        # HV_BASE -> the 8 MB block
        xorl    %ecx, %ecx
3:      movl    %eax, 0x7000(%edi,%ecx,8)
        addl    $0x200000, %eax
        incl    %ecx
        cmpl    $4, %ecx
        jb      3b
        movl    %edi, P+P_CR3(%ebx)
have_pt:
        movl    %cr4, %eax
        orl     $0x20, %eax             # PAE
        movl    %eax, %cr4
        movl    P+P_CR3(%ebx), %eax
        movl    %eax, %cr3
        movl    $0xc0000080, %ecx
        rdmsr
        orl     $0x100, %eax            # EFER.LME
        wrmsr
        movl    %cr0, %eax
        orl     $0x80000000, %eax
        movl    %eax, %cr0
        pushl   $0x18
        leal    (t64 - tramp_start)(%ebx), %eax
        pushl   %eax
        lretl
        .code64
t64:    movl    %ebx, %ebx
        movq    P+P_RSP(%rbx), %rsp
        leaq    P(%rbx), %rdi
        movq    P+P_ENTRY(%rbx), %rax
        jmp     *%rax
        .align  8
tgdt:   .quad   0
        .quad   0x00cf9a000000ffff      # 0x08 code32
        .quad   0x00cf92000000ffff      # 0x10 data
        .quad   0x00af9a000000ffff      # 0x18 code64
tgdtr:  .word   31
        .long   0
tramp_end:
        .code16

xms:    .long   0
handle: .word   0
sfhandle: .word 0
sfphys: .long   0
sflen:  .long   0
sfblk:  .long   0
sf2len: .long   0
sf2off: .long   0
lockaddr: .long 0
hvphys: .long   0
tphys:  .long   0
fh:     .word   0
cfglen: .word   0
mv:                                     # XMS move: conventional buffer -> block
mv_len: .long   0
        .word   0
mv_src: .word   BUF, 0
mv_dh:  .word   0
mv_dst: .long   0
msg_ok:   .ascii "VMXLOAD: hypervisor running\r\n$"
msg_v86:  .ascii "VMXLOAD: CPU is in V86 mode, remove EMM386\r\n$"
msg_vmx:  .ascii "VMXLOAD: no VT-x\r\n$"
msg_xms:  .ascii "VMXLOAD: XMS error\r\n$"
msg_file: .ascii "VMXLOAD: cannot read $"
msg_crlf: .ascii "\r\n$"
curname: .word  cfgname
fname:  .asciz  "HV.BIN"
        .space  80
sfname: .space  81
sfname2: .space 81
cfgname: .space 88
key_sf: .ascii  "soundfont"
key_mt32: .ascii "mt32"
image_end:
