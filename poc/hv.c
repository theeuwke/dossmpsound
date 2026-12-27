/* The hypervisor: puts DOS in a VT-x guest that traps the OPL ports, and starts the hidden core. */
#include "hv.h"
#include <stdarg.h>

struct ring opl_ring;
extern char __bss_start[], __bss_end[], isr_stubs[];
extern void vmexit_entry(void);

void *memset(void *d, int c, size_t n) { uint8_t *p = d; while (n--) *p++ = c; return d; }
void *memcpy(void *d, const void *s, size_t n) { uint8_t *p = d; const uint8_t *q = s; while (n--) *p++ = *q++; return d; }

static uint64_t hv_phys;
uint64_t virt_to_phys(const void *p) { return (uint64_t)p - HV_BASE + hv_phys; }

uint64_t tsc_khz;                                /* invariant on every CPU with unrestricted guest */

void udelay(unsigned us) { uint64_t end = rdtsc() + us * tsc_khz / 1000; while (rdtsc() < end) __asm__ volatile("pause"); }

/* Counts TSC ticks over 50 ms of PIT channel 2, as Linux does. */
static int tsc_calibrate(void)
{
    uint8_t spk = inb(0x61);
    outb(0x61, (spk & ~2) | 1);                         /* gate on, speaker off */
    outb(0x43, 0xb0);                                   /* channel 2, mode 0 */
    outb(0x42, 59659 & 0xff); outb(0x42, 59659 >> 8);   /* 1193182 Hz / 20 */
    uint64_t t = rdtsc();
    for (uint32_t n = 0; !(inb(0x61) & 0x20); n++)
        if (n > 10000000) { outb(0x61, spk); print("hv: PIT channel 2 does not count\n"); return -1; }
    tsc_khz = (rdtsc() - t) / 50;
    outb(0x61, spk);
    return 0;
}

static void halt(void) { for (;;) __asm__ volatile("cli; hlt"); }

/* ---- COM1 output, also kept in hvlog for HVLOG.COM (machines without a serial port) ---- */
static volatile int print_lock;
static char hvlog[16384];                               /* shortcut: keeps the first 16 KB, enough for start-up and the codec dump */
static uint32_t hvlog_len;
static void putch(char c)
{
    if (c == '\n') putch('\r');
    if (hvlog_len < sizeof(hvlog)) hvlog[hvlog_len++] = c;
    while (!(inb(0x3fd) & 0x20)) ;
    outb(0x3f8, c);
}

static void puthex(uint64_t v)
{
    int i = 60;
    while (i > 0 && !(v >> i)) i -= 4;
    for (; i >= 0; i -= 4) putch("0123456789abcdef"[(v >> i) & 15]);
}

void print(const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    while (__atomic_exchange_n(&print_lock, 1, __ATOMIC_ACQUIRE)) ;
    for (; *f; f++) {
        if (*f != '%') { putch(*f); continue; }
        switch (*++f) {
        case 's': for (const char *s = va_arg(ap, const char *); *s; s++) putch(*s); break;
        case 'x': puthex(va_arg(ap, unsigned)); break;
        case 'l': f++; puthex(va_arg(ap, uint64_t)); break;
        case 'd': { int v = va_arg(ap, int); char b[12]; int n = 0;
                    if (v < 0) { putch('-'); v = -v; }
                    do b[n++] = '0' + v % 10; while (v /= 10);
                    while (n) putch(b[--n]);
                    break; }
        }
    }
    __atomic_store_n(&print_lock, 0, __ATOMIC_RELEASE);
    va_end(ap);
}

void host_fault(uint64_t *f)
{
    uint64_t cr2;
    __asm__ volatile("mov %%cr2,%0" : "=r"(cr2));
    print("hv: exception %lx error %lx at %lx cr2 %lx\n", f[0], f[1], f[2], cr2);
    halt();
}

/* ---- CPU helpers ---- */
static uint64_t rdmsr(uint32_t m) { uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m)); return (uint64_t)hi << 32 | lo; }
static void wrmsr(uint32_t m, uint64_t v) { __asm__ volatile("wrmsr" :: "c"(m), "a"((uint32_t)v), "d"((uint32_t)(v >> 32))); }
#define RDCR(n) ({ uint64_t _v; __asm__ volatile("mov %%cr" #n ",%0" : "=r"(_v)); _v; })
#define WRCR(n, v) __asm__ volatile("mov %0,%%cr" #n :: "r"((uint64_t)(v)))

static uint64_t vmread(uint64_t f) { uint64_t v; __asm__ volatile("vmread %1,%0" : "=r"(v) : "r"(f) : "cc"); return v; }
static void vmwrite(uint64_t f, uint64_t v)
{
    uint8_t bad;
    __asm__ volatile("vmwrite %2,%1; setna %0" : "=q"(bad) : "r"(f), "rm"(v) : "cc");
    if (bad) print("hv: vmwrite %x failed\n", (unsigned)f);
}
#define VMX_OP(name) static int name(uint64_t pa) { uint8_t bad; \
    __asm__ volatile(#name " %1; setna %0" : "=q"(bad) : "m"(pa) : "cc", "memory"); return bad; }
VMX_OP(vmxon)
VMX_OP(vmclear)
VMX_OP(vmptrld)

/* ---- descriptor tables, shared by both cores ---- */
static uint8_t tss[104] __attribute__((aligned(16)));
static uint64_t gdt[5] = { 0, 0x00af9a000000ffff, 0x00cf92000000ffff };   /* null, code64, data, TSS */
static uint64_t idt[512];
static struct { uint16_t lim; uint64_t base; } __attribute__((packed)) gdtr, idtr;

static void cpu_init(int bsp)
{
    if (bsp) {
        uint64_t t = (uint64_t)tss;
        gdt[3] = (sizeof(tss) - 1) | (t & 0xffffff) << 16 | 0x89ULL << 40 | (t >> 24 & 0xff) << 56;
        gdt[4] = t >> 32;
        for (int i = 0; i < 256; i++) {
            uint64_t a = (uint64_t)isr_stubs + i * 16;
            idt[2 * i] = (a & 0xffff) | 0x08 << 16 | 0x8eULL << 40 | (a >> 16 & 0xffff) << 48;
            idt[2 * i + 1] = a >> 32;
        }
        gdtr.lim = sizeof(gdt) - 1; gdtr.base = (uint64_t)gdt;
        idtr.lim = sizeof(idt) - 1; idtr.base = (uint64_t)idt;
    }
    __asm__ volatile("lgdt %0\n\tpushq $0x08\n\tlea 1f(%%rip),%%rax\n\tpushq %%rax\n\tlretq\n1:\n\t"
                     "mov $0x10,%%eax\n\tmov %%eax,%%ds\n\tmov %%eax,%%es\n\tmov %%eax,%%ss\n\t"
                     "mov %%eax,%%fs\n\tmov %%eax,%%gs\n\tlidt %1" :: "m"(gdtr), "m"(idtr) : "rax", "memory");
    if (bsp) __asm__ volatile("ltr %w0" :: "r"(0x18));
}

/* ---- the OPL ports, as core 0 sees them ---- */
static uint8_t opl_index[2], opl_status, opl_mask;     /* status and mask: bit 6 timer 1, bit 5 timer 2 */
static struct { uint8_t preset, on; uint64_t due; } tmr[2];

/* Timer 1 counts 80 us steps, timer 2 steps of four, from the preset up to 256; one step clock, as on the chip. */
static uint64_t tmr_period(int i) { return (256 - tmr[i].preset) * (i ? 4 : 1) * (tsc_khz * 80 / 1000); }

/* Flags each timer that overflowed since the last look; a running timer reloads and goes on. */
static void tmr_update(uint64_t now)
{
    for (int i = 0; i < 2; i++) {
        if (!tmr[i].on || now < tmr[i].due) continue;
        uint64_t p = tmr_period(i);
        tmr[i].due += ((now - tmr[i].due) / p + 1) * p;
        opl_status |= 0x40 >> i & ~opl_mask;
    }
}

static void opl_out(uint16_t port, uint8_t v)
{
    int bank = port >> 1 & 1;
    if (!(port & 1)) { opl_index[bank] = v; return; }
    uint8_t reg = opl_index[bank];
    if (!bank && (reg == 2 || reg == 3)) tmr[reg - 2].preset = v;
    if (!bank && reg == 4) {
        uint64_t now = rdtsc();
        tmr_update(now);
        if (v & 0x80) opl_status = 0;                   /* IRQ reset: the other bits are ignored */
        else {
            opl_mask = v & 0x60;
            opl_status &= ~opl_mask;
            for (int i = 0; i < 2; i++) {
                if ((v >> i & 1) && !tmr[i].on) tmr[i].due = now + tmr_period(i);
                tmr[i].on = v >> i & 1;
            }
        }
    }
    uint32_t h = opl_ring.head;
    if (h - opl_ring.tail >= RING_SIZE) { opl_ring.dropped++; return; }
    opl_ring.buf[h % RING_SIZE] = (uint32_t)bank << 16 | reg << 8 | v;
    __atomic_store_n(&opl_ring.head, h + 1, __ATOMIC_RELEASE);
}

static uint8_t opl_in(uint16_t port)
{
    if (port & 1) return 0xff;
    tmr_update(rdtsc());
    return opl_status | (opl_status ? 0x80 : 0);
}

/* ---- VGA status, only when we are a guest ourselves ----
   QEMU never shows vertical blanking apart from sync, and Wolf3D waits for five reads of it.
   So the bits follow VGA 70 Hz timing: 449 lines of 31.78 us, blank from line 400, sync on 412-413. */
static uint64_t tsc_per_line;

static uint8_t vga_status(void)
{
    uint64_t t = rdtsc() % (449 * tsc_per_line), line = t / tsc_per_line;
    uint8_t v = inb(0x3da) & ~9;                        /* the real read still resets the attribute flip-flop */
    if (line >= 412 && line < 414) return v | 9;
    if (line >= 400 || t % tsc_per_line >= tsc_per_line * 4 / 5) return v | 1;
    return v;
}

/* ---- settings: BLASTER from the loader's environment, then the settings file ---- */
struct cfg cfg = { .sb_port = 0x220, .mpu_port = 0x330, .sb_irq = 7, .sb_dma = 1, .opl = 100, .sb = 100, .midi = 100 };

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int prefix(const char *s, const char *p) { while (*p) if (lower(*s++) != *p++) return 0; return 1; }
static int eq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static int number(const char *s, int base)              /* up to a blank or the end; -1 if not a number */
{
    int v = 0, n = 0;
    for (; *s > ' ' && n < 6; s++, n++) {
        int c = lower(*s), d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 99;
        if (d >= base) return -1;
        v = v * base + d;
    }
    return n && *s <= ' ' ? v : -1;
}

/* BLASTER=A220 I7 D1 P330 T3: SB port, IRQ, 8-bit DMA, MPU-401 port; other letters are left to the games.
   shortcut: IRQs 3, 5 and 7 only (master PIC); 2, 9 and 10 need the slave PIC. */
static void settings_blaster(const char *e)
{
    const char *end = e + 32768;
    while (e < end && *e && !prefix(e, "blaster=")) while (e < end && *e++) ;
    if (e >= end || !*e) { print("hv: no BLASTER, using A220 I7 D1 P330\n"); return; }
    print("hv: BLASTER=%s\n", e + 8);
    for (const char *s = e + 8; *s; s++) {
        if (s > e + 8 && s[-1] != ' ') continue;
        int c = lower(*s), v = number(s + 1, c == 'a' || c == 'p' ? 16 : 10);
        if (c == 'a' && (v == 0x220 || v == 0x240 || v == 0x260 || v == 0x280)) cfg.sb_port = v;
        else if (c == 'i' && (v == 3 || v == 5 || v == 7)) cfg.sb_irq = v;
        else if (c == 'd' && (v == 0 || v == 1 || v == 3)) cfg.sb_dma = v;
        else if (c == 'p' && v >= 0x300 && v <= 0x340 && !(v & 1)) cfg.mpu_port = v;
        else if (c == 'a' || c == 'i' || c == 'd' || c == 'p') {
            char t[2] = { (char)*s, 0 };
            print("hv: BLASTER %s value not supported, default kept\n", t);
        }
    }
}

static char *trim(char *s, char *e)
{
    while (*s == ' ' || *s == '\t') s++;
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
    return s;
}

/* The settings file: [section] and key=value lines, ';' starts a comment, case is ignored. Edited in place. */
static void settings_file(char *s)
{
    static const struct { const char *sec, *key; int *v; } keys[] = {
        { "mpu", "soundfont", 0 },                      /* read by VMXLOAD */
        { "mpu", "mt32", 0 },
        { "mixer", "opl", &cfg.opl }, { "mixer", "sb", &cfg.sb }, { "mixer", "midi", &cfg.midi } };
    char sec[16] = "";
    while (*s) {
        char *e = s;
        while (*e && *e != '\n') e++;
        char *next = *e ? e + 1 : e;
        *e = 0;
        for (char *c = s; *c; c++) if (*c == ';') { *c = 0; e = c; break; } else *c = lower(*c);
        char *l = trim(s, e), *v = l;
        s = next;
        if (*l == '[') {
            int n = 0;
            for (l++; *l && *l != ']' && n < 15; ) sec[n++] = *l++;
            sec[n] = 0;
            continue;
        }
        if (!*l) continue;
        while (*v && *v != '=') v++;
        if (!*v) { print("cfg: line not understood: %s\n", l); continue; }
        *v = 0;
        char *k = trim(l, v);
        v = trim(v + 1, e);
        unsigned i = 0, n = sizeof(keys) / sizeof(keys[0]);
        while (i < n && !(eq(sec, keys[i].sec) && eq(k, keys[i].key))) i++;
        int x = number(v, 10);
        if (i == n) print("cfg: unknown key %s in [%s]\n", k, sec);
        else if (!keys[i].v) continue;
        else if (x < 0 || x > 200) print("cfg: %s=%s: use 0 to 200\n", k, v);
        else { *keys[i].v = x; print("cfg: %s %s %d\n", sec, k, x); }
    }
}

/* ---- port routing: OPL at 388h and at the SB's base + 8, the SB, its DMA channel, the MPU-401, VGA status ---- */
static const uint8_t dma_page[4] = { 0x87, 0x83, 0x81, 0x82 };

static uint16_t sb_port(uint16_t port)                  /* the SB's port as sb.c knows it (base 220h, channel 1); 0 if not the SB's */
{
    uint8_t ch = cfg.sb_dma;
    if (port >= cfg.sb_port && port < cfg.sb_port + 16) return port - cfg.sb_port + 0x220;
    if (port == ch * 2) return 2;
    if (port == ch * 2 + 1) return 3;
    if (port == dma_page[ch]) return 0x83;
    if (port == 8 || (port >= 0x0a && port <= 0x0f)) return port;
    return 0;
}

/* Master PIC at 20h: the real one, plus request and in-service bits for the SB IRQ we inject.
   Without these bits Doom (DOS/4GW) found no SB: protected-mode code checks them for IRQ 7.
   shortcut: no AEOI, poll or special mask mode; add them if a game uses them. */
static uint8_t pic_isr_sb, pic_ris;                     /* our IRQ is in service; the guest's OCW3 selects the ISR */

static uint8_t pic_real_isr(void)
{
    outb(0x20, 0x0b);
    uint8_t v = inb(0x20);
    outb(0x20, pic_ris ? 0x0b : 0x0a);
    return v;
}

static uint8_t pic_in(void) { return inb(0x20) | ((pic_ris ? pic_isr_sb : sb_irq) ? 1 << cfg.sb_irq : 0); }

static void pic_out(uint8_t v)
{
    if (v & 0x10) pic_isr_sb = pic_ris = 0;             /* ICW1 */
    else if (v & 0x08) { if (v & 2) pic_ris = v & 1; }  /* OCW3 */
    else if (v & 0x20) {                                /* OCW2 with EOI */
        if (v & 0x40) { if ((v & 7) == cfg.sb_irq) pic_isr_sb = 0; }
        else if (pic_isr_sb && !(pic_real_isr() & ((1 << cfg.sb_irq) - 1))) pic_isr_sb = 0;  /* non-specific: ours unless a real IRQ of higher priority is in service */
    }
    outb(0x20, v);
}

static uint8_t port_in(uint16_t port)
{
    if (port == cfg.sb_port + 8 || port == cfg.sb_port + 9) port += 0x388 - cfg.sb_port - 8;
    if (port >= 0x388 && port < 0x38c) return opl_in(port);
    if ((port & ~1) == cfg.mpu_port) return mpu_in(port);
    if (port == 0x20) return pic_in();
    uint16_t sb = sb_port(port);
    return sb ? sb_in(sb) : port == 0x3da ? vga_status() : inb(port);
}

static void port_out(uint16_t port, uint8_t v)
{
    if (port == cfg.sb_port + 8 || port == cfg.sb_port + 9) port += 0x388 - cfg.sb_port - 8;
    uint16_t sb = sb_port(port);
    if (port >= 0x388 && port < 0x38c) opl_out(port, v);
    else if ((port & ~1) == cfg.mpu_port) mpu_out(port, v);
    else if (port == 0x20) pic_out(v);
    else if (sb) sb_out(sb, v);
    else outb(port, v);
}

/* ---- the SB interrupt and the preemption timer that paces the SB ---- */
static uint32_t proc_ctl, timer_shift;

/* Delivers the SB IRQ as INT 08h + IRQ when the guest can take it; otherwise asks to exit once it can.
   While an IRQ is in service, the EOI write to port 20h exits and retries.
   shortcut: assumes the DOS PIC base 08h; read ICW2 if a program remaps the PIC. */
static void sb_deliver(void)
{
    int wait = 0;
    if (sb_irq) {
        if (!(vmread(0x6820) & 0x200) || (vmread(0x4824) & 3)) wait = 1;   /* IF clear, or STI/MOV SS shadow */
        else if (!(inb(0x21) >> cfg.sb_irq & 1) && !pic_isr_sb && !pic_real_isr()) {   /* unmasked, nothing in service */
            vmwrite(0x4016, 0x80000000 | (8 + cfg.sb_irq));   /* inject external interrupt */
            vmwrite(0x4826, 0);                         /* wake the guest from HLT */
            sb_irq = 0;
            pic_isr_sb = 1;
        }
    }
    vmwrite(0x4002, wait ? proc_ctl | 4 : proc_ctl);    /* interrupt-window exiting */
    uint64_t t = (sb_busy() ? tsc_khz : ~0ULL) >> timer_shift;  /* 1 ms ticks while the SB works */
    vmwrite(0x482e, t > 0xffffffff ? 0xffffffff : t);
}

/* ---- VM exits ---- */
static uint64_t cr0_fixed0, cr0_fixed1, cr4_fixed0, cr4_fixed1;
static uint64_t guest_cr0(uint64_t v) { return (v | (cr0_fixed0 & ~0x80000001ULL)) & cr0_fixed1; }  /* PE, PG free: unrestricted guest */
static uint64_t guest_cr4(uint64_t v) { return (v | cr4_fixed0) & cr4_fixed1; }

void vmresume_failed(void) { print("hv: VMRESUME failed, error %d\n", (int)vmread(0x4400)); halt(); }

void vmexit_handler(struct regs *r)
{
    uint32_t reason = vmread(0x4402);
    uint64_t q = vmread(0x6400), rip = vmread(0x681e);

    switch (reason) {
    case 10: {                                          /* CPUID */
        uint32_t a = r->r[0], c = r->r[1], b, d;
        if (a == 0x48564c47) {                          /* 'HVLG' for HVLOG.COM: ECX -1 gives the signature and length, else 12 bytes at ECX */
            uint32_t w[3] = { 0 };
            for (uint32_t i = 0; i < 12 && c + i < hvlog_len; i++) ((char *)w)[i] = hvlog[c + i];
            a = hvlog_len; b = c == ~0u ? 0x48564c47 : w[0]; d = w[2]; c = w[1];
        } else __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
        if ((uint32_t)r->r[0] == 1) c &= ~0x20u;        /* hide VT-x */
        r->r[0] = a; r->r[1] = c; r->r[2] = d; r->r[3] = b;
        break;
    }
    case 30: {                                          /* I/O instruction */
        uint16_t port = q >> 16;
        int size = (q & 7) + 1;
        if (q & 16) goto unhandled;                     /* string I/O */
        for (int i = 0; i < size; i++) {
            if (q & 8) r->r[0] = (r->r[0] & ~(0xffULL << 8 * i)) | (uint64_t)port_in(port + i) << 8 * i;
            else port_out(port + i, r->r[0] >> 8 * i);
        }
        break;
    }
    case 28: {                                          /* CR access */
        int cr = q & 15, type = q >> 4 & 3, gpr = q >> 8 & 15;
        uint64_t v = gpr == 4 ? vmread(0x681c) : r->r[gpr];
        /* shortcut: no PAE PDPTE reload; a guest that turns on PAE paging needs it */
        if (type == 0 && cr == 0) { vmwrite(0x6004, v); vmwrite(0x6800, guest_cr0(v)); }
        else if (type == 0 && cr == 4) { vmwrite(0x6006, v); vmwrite(0x6804, guest_cr4(v)); }
        else if (type == 0 && cr == 3) vmwrite(0x6802, v);
        else if (type == 1 && cr == 3 && gpr != 4) r->r[gpr] = vmread(0x6802);
        else goto unhandled;
        break;
    }
    case 13:                                            /* INVD: skip it */
        break;
    case 7: case 52:                                    /* interrupt window, preemption timer: for the SB below */
        break;
    default:
    unhandled:
        print("hv: unhandled VM exit %x, qualification %lx, at %x:%lx\n", reason, q, (unsigned)vmread(0x802), rip);
        halt();
    }
    if (reason != 7 && reason != 52) vmwrite(0x681e, rip + vmread(0x440c));
    sb_update(rdtsc());
    sb_deliver();
}

/* ---- VT-x set-up ---- */
static uint8_t vmxon_region[4096] __attribute__((aligned(4096)));
static uint8_t vmcs[4096] __attribute__((aligned(4096)));
static uint8_t io_bitmap[2][4096] __attribute__((aligned(4096)));
static uint8_t msr_bitmap[4096] __attribute__((aligned(4096)));
static uint64_t ept_pml4[512] __attribute__((aligned(4096)));
static uint64_t ept_pdpt[512] __attribute__((aligned(4096)));
static uint64_t ept_pd[4][512] __attribute__((aligned(4096)));
static uint64_t ept_pt[512] __attribute__((aligned(4096)));

static uint32_t ctl(uint32_t msr, uint32_t want, const char *name)
{
    uint64_t v = rdmsr(msr);
    uint32_t c = (want | (uint32_t)v) & (uint32_t)(v >> 32);
    if ((c & want) != want) print("hv: %s controls %x not available\n", name, want & ~c);
    return c;
}

/* EPT: identity map of 0-4 GB, write-back except VGA memory and 3-4 GB.
   shortcut: the hypervisor's own memory stays visible to the guest; hide it before trusting guests.
   shortcut: 3-4 GB taken as the MMIO hole; real PCs should take memory types from the MTRRs. */
static void ept_build(void)
{
    ept_pml4[0] = virt_to_phys(ept_pdpt) | 7;
    for (int i = 0; i < 4; i++) {
        ept_pdpt[i] = virt_to_phys(ept_pd[i]) | 7;
        for (int j = 0; j < 512; j++)
            ept_pd[i][j] = (uint64_t)i << 30 | (uint64_t)j << 21 | 7 | (i == 3 ? 0 : 6) << 3 | 1 << 7;
    }
    ept_pd[0][0] = virt_to_phys(ept_pt) | 7;
    for (int k = 0; k < 512; k++)
        ept_pt[k] = (uint64_t)k << 12 | 7 | (k >= 0xa0 && k < 0xc0 ? 0 : 6) << 3;
}

static int vmx_setup(struct params *p)
{
    uint64_t fc = rdmsr(0x3a);
    if (!(fc & 1)) wrmsr(0x3a, fc | 5);
    else if (!(fc & 4)) { print("hv: VT-x is switched off in the BIOS\n"); return -1; }
    cr0_fixed0 = rdmsr(0x486); cr0_fixed1 = rdmsr(0x487);
    cr4_fixed0 = rdmsr(0x488); cr4_fixed1 = rdmsr(0x489);
    WRCR(0, (RDCR(0) | cr0_fixed0) & cr0_fixed1);
    WRCR(4, (RDCR(4) | cr4_fixed0) & cr4_fixed1);

    uint64_t basic = rdmsr(0x480), ept_cap = rdmsr(0x48c);
    if ((rdmsr(0x48b) >> 32 & 0x82) != 0x82) { print("hv: no EPT or unrestricted guest\n"); return -1; }
    if ((ept_cap & (1 << 6 | 1 << 14 | 1 << 16)) != (1 << 6 | 1 << 14 | 1 << 16)) { print("hv: EPT lacks 4 levels, WB or 2 MB pages\n"); return -1; }
    *(uint32_t *)vmxon_region = *(uint32_t *)vmcs = basic & 0x7fffffff;
    if (vmxon(virt_to_phys(vmxon_region))) { print("hv: VMXON failed\n"); return -1; }
    if (vmclear(virt_to_phys(vmcs)) || vmptrld(virt_to_phys(vmcs))) { print("hv: VMCS load failed\n"); return -1; }

    int t = basic >> 55 & 1;                            /* TRUE control MSRs */
    vmwrite(0x4000, ctl(t ? 0x48d : 0x481, 1 << 6, "pin"));                                 /* preemption timer */
    proc_ctl = ctl(t ? 0x48e : 0x482, 1u << 25 | 1u << 28 | 1u << 31, "processor");        /* I/O + MSR bitmaps, secondary */
    vmwrite(0x4002, proc_ctl);
    timer_shift = rdmsr(0x485) & 0x1f;
    vmwrite(0x482e, 0xffffffff);
    vmwrite(0x401e, ctl(0x48b, 1 << 1 | 1 << 7, "secondary"));                              /* EPT, unrestricted guest */
    vmwrite(0x400c, ctl(t ? 0x48f : 0x483, 1 << 9 | 1 << 20 | 1 << 21, "exit"));           /* 64-bit host, save/load EFER */
    vmwrite(0x4012, ctl(t ? 0x490 : 0x484, 1 << 15, "entry"));                              /* load EFER */

    io_bitmap[0][0x388 / 8] = 0x0f;                     /* ports 388h-38Bh */
    io_bitmap[0][0x20 / 8] = 1;                         /* master PIC command port 20h */
    io_bitmap[0][cfg.sb_port / 8] = io_bitmap[0][cfg.sb_port / 8 + 1] = 0xff;  /* SB base to base + 0Fh */
    for (unsigned port = 0; port < 0x100; port++) if (sb_port(port)) io_bitmap[0][port / 8] |= 1 << (port % 8);  /* its DMA ports */
    uint32_t a = 1, b, c = 0, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    if (c >> 31) {                                      /* hypervisor present: we are a test bed guest */
        tsc_per_line = tsc_khz * 31778 / 1000000;
        io_bitmap[0][0x3da / 8] |= 1 << (0x3da % 8);
        print("hv: running as a guest, VGA retrace status emulated\n");
    }
    ept_build();
    vmwrite(0x2000, virt_to_phys(io_bitmap[0]));
    vmwrite(0x2002, virt_to_phys(io_bitmap[1]));
    vmwrite(0x2004, virt_to_phys(msr_bitmap));
    vmwrite(0x201a, virt_to_phys(ept_pml4) | 3 << 3 | 6);
    vmwrite(0x2800, ~0ULL);

    /* host */
    vmwrite(0x6c00, RDCR(0)); vmwrite(0x6c02, RDCR(3)); vmwrite(0x6c04, RDCR(4));
    vmwrite(0xc00, 0x10); vmwrite(0xc02, 0x08); vmwrite(0xc04, 0x10); vmwrite(0xc06, 0x10);
    vmwrite(0xc08, 0x10); vmwrite(0xc0a, 0x10); vmwrite(0xc0c, 0x18);
    vmwrite(0x6c0a, (uint64_t)tss); vmwrite(0x6c0c, (uint64_t)gdt); vmwrite(0x6c0e, (uint64_t)idt);
    vmwrite(0x6c14, HV_BASE + BSP_STACK); vmwrite(0x6c16, (uint64_t)vmexit_entry);
    vmwrite(0x2c02, rdmsr(0xc0000080));

    /* guest: the real-mode state VMXLOAD left at its resume label */
    uint32_t seg[6] = { p->es, p->cs, p->ss, p->ds, p->fs, p->gs };
    for (int i = 0; i < 6; i++) {
        vmwrite(0x800 + 2 * i, seg[i]);
        vmwrite(0x6806 + 2 * i, seg[i] << 4);
        vmwrite(0x4800 + 2 * i, 0xffff);
        vmwrite(0x4814 + 2 * i, i == 1 ? 0x9b : 0x93);
    }
    vmwrite(0x4820, 0x10000);                           /* LDTR unusable */
    vmwrite(0x480e, 0xffff); vmwrite(0x4822, 0x8b);     /* TR: busy TSS, as VM entry demands */
    vmwrite(0x6816, p->gdt_base); vmwrite(0x4810, p->gdt_lim);
    vmwrite(0x6818, p->idt_base); vmwrite(0x4812, p->idt_lim);
    vmwrite(0x6800, guest_cr0(p->cr0)); vmwrite(0x6804, guest_cr4(p->cr4));
    vmwrite(0x6000, (cr0_fixed0 & ~0x80000001ULL) | (~cr0_fixed1 & 0xffffffff)); vmwrite(0x6004, p->cr0);
    vmwrite(0x6002, cr4_fixed0 | (~cr4_fixed1 & 0xffffffff)); vmwrite(0x6006, p->cr4);
    vmwrite(0x681a, 0x400);
    vmwrite(0x681c, p->sp); vmwrite(0x681e, p->ip); vmwrite(0x6820, p->flags | 2);
    return 0;
}

/* ---- the hidden core ---- */
static volatile int ap_state;                           /* 0 starting, 1 running, <0 failed */
volatile int midi_ok;
static uint32_t sf_phys, sf_len, sf_blk, sf2_len;

static void sse_init(void)                              /* for midi.c, the only code built with SSE */
{
    WRCR(0, (RDCR(0) & ~0xcULL) | 0x22);                 /* EM and TS off, MP and NE on */
    WRCR(4, RDCR(4) | 0x600);                           /* OSFXSR, OSXMMEXCPT */
    uint32_t mxcsr = 0x9fc0;                            /* exceptions masked, denormals flushed to zero */
    __asm__ volatile("fninit\n\tldmxcsr %0" :: "m"(mxcsr));
}

static void ap_main(void)
{
    cpu_init(0);
    int e = hda_init();
    if (!e && sf_len) {
        sse_init();
        if (sf2_len) {
            midi_ok = mt32_init((uint8_t *)(uint64_t)sf_phys, sf_len, sf2_len, sf_blk) ? 0 : 2;
            print(midi_ok ? "mt32: ready\n" : "mt32: not usable\n");
        } else {
            midi_ok = !midi_init((void *)(uint64_t)sf_phys, sf_len, sf_blk);
            print(midi_ok ? "midi: soundfont loaded, %d KB\n" : "midi: soundfont not usable\n", (int)(sf_len >> 10));
        }
    }
    ap_state = e ? e : 1;
    if (e) halt();
    audio_loop();
}

static void start_ap(struct params *p)
{
    volatile uint32_t *apic = (volatile uint32_t *)(rdmsr(0x1b) & ~0xfffULL);
    p->ap = 1;
    p->rsp = HV_BASE + AP_STACK;
    /* shortcut: the hidden core is APIC ID 1, as in QEMU; real PCs need the IDs from the ACPI MADT */
    apic[0x310 / 4] = 1u << 24;
    apic[0x300 / 4] = 0x4500;                           /* INIT */
    udelay(10000);
    for (int i = 0; i < 2; i++) {
        apic[0x310 / 4] = 1u << 24;
        apic[0x300 / 4] = 0x4600 | p->tramp_phys >> 12; /* SIPI */
        udelay(200);
    }
}

void hv_main(struct params *p)
{
    if (p->ap) ap_main();
    memset(__bss_start, 0, __bss_end - __bss_start);
    hv_phys = p->hv_phys;
    sf_phys = p->sf_phys; sf_len = p->sf_len; sf_blk = p->sf_blk; sf2_len = p->sf2_len;
    cpu_init(1);
    print("hv: dossmpsound %s, long mode, block at %lx\n", VERSION, hv_phys);
    if (tsc_calibrate()) halt();
    print("hv: TSC %d MHz\n", (int)(tsc_khz / 1000));
    if (p->env_phys) settings_blaster((const char *)(uint64_t)p->env_phys);
    if (p->cfg_len) settings_file((char *)(uint64_t)p->cfg_phys);
    print("hv: Sound Blaster at %x, IRQ %d, DMA %d; MPU-401 at %x\n", cfg.sb_port, cfg.sb_irq, cfg.sb_dma, cfg.mpu_port);
    if (vmx_setup(p)) halt();
    start_ap(p);
    for (int i = 0; i < 10000 && !ap_state; i++) udelay(1000);  /* loading a soundfont takes a while */
    if (midi_ok) io_bitmap[0][cfg.mpu_port / 8] |= 3 << (cfg.mpu_port % 8);   /* MPU-401, only with a synth behind it */
    print("hv: hidden core state %d, launching DOS as guest\n", ap_state);
    __asm__ volatile("vmlaunch" ::: "cc", "memory");
    print("hv: VMLAUNCH failed, error %d\n", (int)vmread(0x4400));
    halt();
}
