#include <stdint.h>
#include <stddef.h>

/* Memory map of the 8 MB hypervisor block, shared with loader.S */
#define HV_BASE     0xFFFFFFFF80000000ULL   /* virtual address of the block */
#define AP_STACK    0x6F0000                /* top of the hidden core's stack */
#define BSP_STACK   0x700000                /* top of the boot and VM-exit stack */
#define PT_OFF      0x700000                /* page tables built by the trampoline */

/* Filled by loader.S in the trampoline page; offsets must match P_* there */
struct params {
    uint64_t cr3, rsp, entry, hv_phys;
    uint32_t ap, tramp_phys;
    uint32_t cs, ip, ss, sp, ds, es, fs, gs, flags, cr0, cr4;
    uint16_t gdt_lim; uint32_t gdt_base;
    uint16_t idt_lim; uint32_t idt_base;
    uint32_t sf_phys, sf_len, sf_blk;   /* soundfont XMS block: address, file length, block length; 0 if none */
    uint32_t cfg_phys, cfg_len, env_phys;   /* settings file text (NUL-terminated) and environment, in the loader's memory */
    uint32_t sf2_len;                   /* a second synth file in the same block, at the next 4 KB after the first: MT-32 ROMs */
} __attribute__((packed));

/* settings from BLASTER and the settings file (hv.c), fixed before DOS starts */
struct cfg { uint16_t sb_port, mpu_port; uint8_t sb_irq, sb_dma; int opl, sb, midi; };
extern struct cfg cfg;

struct regs { uint64_t r[16]; };  /* rax rcx rdx rbx rsp rbp rsi rdi r8..r15: VMX GPR numbering */

/* hv.c */
void print(const char *fmt, ...);  /* %s %x %lx %d, to COM1 */
void udelay(unsigned us);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
extern uint64_t tsc_khz;
static inline uint64_t rdtsc(void) { uint32_t lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return (uint64_t)hi << 32 | lo; }
uint64_t virt_to_phys(const void *p);
static inline void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outl(uint16_t p, uint32_t v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }
static inline uint32_t inl(uint16_t p) { uint32_t v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }

/* ring of OPL register writes, core 0 -> hidden core: (bank << 16) | (reg << 8) | value */
#define RING_SIZE 4096
struct ring { volatile uint32_t head, tail, dropped; uint32_t buf[RING_SIZE]; };
extern struct ring opl_ring;

/* sb.c: Sound Blaster 2.0 on core 0; pcm_ring carries (rate << 8) | 8-bit sample to the hidden core */
extern struct ring pcm_ring;
extern volatile int sb_irq;
int sb_busy(void);
void sb_update(uint64_t now);
uint8_t sb_in(uint16_t port);
void sb_out(uint16_t port, uint8_t v);

/* mpu.c: MPU-401 on core 0; midi_ring carries MIDI bytes to the hidden core */
extern struct ring midi_ring;
uint8_t mpu_in(uint16_t port);
void mpu_out(uint16_t port, uint8_t v);

/* midi.c: the hidden core's soundfont synth; midi_ok is 1 for it, 2 for the MT-32 */
extern volatile int midi_ok;
int midi_init(void *font, uint32_t len, uint32_t blk);
void midi_render(int16_t *buf, int frames);  /* stereo, overwrites buf */

/* mt32.cpp: the hidden core's MT-32 (Munt) */
int mt32_init(uint8_t *blk, uint32_t len1, uint32_t len2, uint32_t blk_len);
void mt32_render(int16_t *buf, int frames);

/* hda.c */
int hda_init(void);
void audio_loop(void);
