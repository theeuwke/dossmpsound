/* The hidden core's MT-32: Munt (munt/, libmt32emu 2.8.6) plays the control and PCM ROMs VMXLOAD put in an XMS block.
   Built with SSE, like midi.c; only the hidden core runs it. Below Munt: an allocator and the few libc calls it makes. */
extern "C" {
#include "hv.h"
double log2_(double x);                                 /* midi.c */
double exp2_(double x);
}
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "munt/Synth.h"
#include "munt/MidiStreamParser.h"
#include "munt/ROMInfo.h"
#include "munt/File.h"

using namespace MT32Emu;

/* heap: the rest of the ROM block. Freed blocks are reused first fit; Munt frees only while opening and on rare
   events, such as a SysEx longer than its parser buffer. The size sits 16 bytes before each block. */
static uint8_t *heap, *heap_end;
static void *free_list;

static void *halloc(size_t n)
{
    n = (n + 15) & ~(size_t)15;
    for (void **p = &free_list; *p; p = (void **)*p)
        if (((size_t *)*p)[-2] >= n) { void *b = *p; *p = *(void **)b; return b; }
    if (heap + 16 + n > heap_end) { print("mt32: out of memory\n"); for (;;) __asm__ volatile("cli; hlt"); }
    *(size_t *)heap = n;
    heap += 16 + n;
    return heap - n;
}
static void hfree(void *b) { if (b) { *(void **)b = free_list; free_list = b; } }

void *operator new(size_t n) { return halloc(n); }
void *operator new[](size_t n) { return halloc(n); }
void operator delete(void *p) noexcept { hfree(p); }
void operator delete[](void *p) noexcept { hfree(p); }
void operator delete(void *p, size_t) noexcept { hfree(p); }
void operator delete[](void *p, size_t) noexcept { hfree(p); }

extern "C" {
/* x87 like midi.c: Munt uses these while building its tables, not per sample */
float expf(float x) { return exp2_(x * 1.4426950408889634); }
float logf(float x) { return log2_(x) * 0.6931471805599453; }
float log10f(float x) { return log2_(x) * 0.3010299956639812; }
float sinf(float x) { double r; __asm__("fsin" : "=t"(r) : "0"((double)x)); return r; }

int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (uint8_t)*a - (uint8_t)*b; }
int rand(void) { static uint32_t s = 1; s = s * 1103515245 + 12345; return s >> 16 & 0x7fff; }
div_t div(int a, int b) { return div_t{ a / b, a % b }; }
int atexit(void (*)(void)) { return 0; }                /* the hypervisor never exits */
void __cxa_pure_virtual(void) { print("mt32: pure virtual call\n"); for (;;) __asm__ volatile("cli; hlt"); }

/* %s %c %d %i %u %x %X %%, with a width and 0 padding: enough for Munt's messages */
int vsnprintf(char *s, size_t n, const char *f, va_list ap)
{
    size_t i = 0;
    auto put = [&](char c) { if (i + 1 < n) s[i] = c; i++; };
    for (; *f; f++) {
        if (*f != '%') { put(*f); continue; }
        char pad = *++f == '0' ? '0' : ' ', b[24];
        int w = 0, k = 0, l = 0;
        while (*f >= '0' && *f <= '9') w = w * 10 + *f++ - '0';
        while (*f == 'l' || *f == 'z' || *f == 'h') l |= *f++ != 'h';
        const char *str = b;
        if (*f == 's') { if (!(str = va_arg(ap, const char *))) str = "(null)"; while (str[k]) k++; }
        else if (*f == 'c') b[k++] = (char)va_arg(ap, int);
        else if (*f == 'd' || *f == 'i' || *f == 'u' || *f == 'x' || *f == 'X') {
            int base = *f == 'x' || *f == 'X' ? 16 : 10;
            long long v = l ? va_arg(ap, long) : *f == 'd' || *f == 'i' ? va_arg(ap, int) : (long long)va_arg(ap, unsigned);
            unsigned long long u = (*f == 'd' || *f == 'i') && v < 0 ? -v : v;
            do { int d = u % base; b[sizeof b - 1 - k++] = d < 10 ? '0' + d : (*f == 'x' ? 'a' : 'A') + d - 10; } while (u /= base);
            if ((*f == 'd' || *f == 'i') && v < 0) b[sizeof b - 1 - k++] = '-';
            str = b + sizeof b - k;
        } else b[k++] = *f;
        for (; w > k; w--) put(pad);
        for (int j = 0; j < k; j++) put(str[j]);
    }
    if (n) s[i < n ? i : n - 1] = 0;
    return (int)i;
}
int snprintf(char *s, size_t n, const char *f, ...) { va_list ap; va_start(ap, f); int r = vsnprintf(s, n, f, ap); va_end(ap); return r; }
int sprintf(char *s, const char *f, ...) { va_list ap; va_start(ap, f); int r = vsnprintf(s, 256, f, ap); va_end(ap); return r; }
FILE *stdout;
int vfprintf(FILE *, const char *f, va_list ap) { char s[160]; int r = vsnprintf(s, sizeof s, f, ap); print("%s", s); return r; }
int vprintf(const char *f, va_list ap) { return vfprintf(stdout, f, ap); }
int printf(const char *f, ...) { va_list ap; va_start(ap, f); int r = vprintf(f, ap); va_end(ap); return r; }
int puts(const char *s) { print("%s\n", s); return 0; }
int putchar(int c) { char s[2] = { (char)c, 0 }; print("%s", s); return c; }
}

/* Munt's messages to the log; debug lines are capped, so a chatty game cannot stall the audio on the serial port */
static struct Report : ReportHandler {
    int lines = 0;                                      /* initialised: a constant, so no constructor call at start-up */
    void printDebug(const char *fmt, va_list ap) override
    {
        char s[160];
        if (lines++ >= 32) return;
        vsnprintf(s, sizeof s, fmt, ap);
        print("mt32: %s\n", s);
    }
    void showLCDMessage(const char *m) override { print("mt32: LCD \"%s\"\n", m); }
} report;

static Synth *synth;
static DefaultMidiStreamParser *parser;

/* rom1 and rom2: the control and PCM ROMs, in either order; the second starts at the next 4 KB boundary */
extern "C" int mt32_init(uint8_t *blk, uint32_t len1, uint32_t len2, uint32_t blk_len)
{
    uint32_t off2 = (len1 + 4095) & ~4095u;
    heap = blk + ((off2 + len2 + 4095) & ~4095u);
    heap_end = blk + blk_len;
    const ROMImage *a = ROMImage::makeROMImage(new ArrayFile(blk, len1));
    const ROMImage *b = ROMImage::makeROMImage(new ArrayFile(blk + off2, len2));
    const ROMInfo *ia = a->getROMInfo(), *ib = b->getROMInfo();
    if (!ia || !ib || ia->type == ib->type || ia->pairType != ROMInfo::Full || ib->pairType != ROMInfo::Full) {
        print("mt32: ROMs not recognised; give a full control ROM and a full PCM ROM\n");
        return -1;
    }
    if (ia->type != ROMInfo::Control) { const ROMImage *t = a; a = b; b = t; }
    synth = new Synth(&report);
    synth->preallocateReverbMemory(true);               /* so reverb changes do not allocate while playing */
    synth->configureMIDIEventQueueSysexStorage(32768);  /* likewise for SysEx */
    if (!synth->open(*a, *b, AnalogOutputMode_ACCURATE)) return -1;   /* ACCURATE: 48 kHz, our output rate */
    parser = new DefaultMidiStreamParser(*synth);
    print("mt32: %s, %s; %d KB free\n", a->getROMInfo()->description, b->getROMInfo()->description, (int)((heap_end - heap) >> 10));
    return 0;
}

extern "C" void mt32_render(int16_t *buf, int frames)
{
    static bool sysex;
    uint8_t bytes[256];
    uint32_t t, n = 0;
    while ((t = midi_ring.tail) != __atomic_load_n(&midi_ring.head, __ATOMIC_ACQUIRE) && n < sizeof bytes - 1) {
        uint8_t b = midi_ring.buf[t % RING_SIZE];
        __atomic_store_n(&midi_ring.tail, t + 1, __ATOMIC_RELEASE);
        if (b >= 0x80 && b < 0xf8) {                    /* an MT-32 ends a SysEx at any status byte (Stunts relies on it); Munt drops it */
            if (sysex && b != 0xf7) bytes[n++] = 0xf7;
            sysex = b == 0xf0;
        }
        bytes[n++] = b;
    }
    if (n) parser->parseStream(bytes, n);
    synth->render(buf, frames);
}
