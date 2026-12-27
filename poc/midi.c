/* The hidden core's General MIDI synth: TinySoundFont plays the soundfont VMXLOAD put in an XMS block.
   This file alone is built with SSE; only the hidden core runs it, after ap_main enables SSE. */
#include "hv.h"

static uint8_t *heap, *heap_end;
static void *hmalloc(size_t n)                          /* bump allocator; the size sits 16 bytes before each block */
{
    n = (n + 15) & ~(size_t)15;
    if (heap + 16 + n > heap_end) return 0;
    *(size_t *)heap = n;
    heap += 16 + n;
    return heap - n;
}
/* shortcut: freed memory is never reused; TSF allocates only while loading and in midi_init */
static void *hrealloc(void *old, size_t n)
{
    if (old && ((size_t *)old)[-2] >= n) return old;
    void *p = hmalloc(n);
    if (p && old) memcpy(p, old, ((size_t *)old)[-2]);
    return p;
}

/* libm stand-ins on the x87; TSF uses them per note and per 64-sample block, not per sample; mt32.cpp uses them too */
double log2_(double x) { double r; __asm__("fld1\n\tfxch\n\tfyl2x" : "=t"(r) : "0"(x)); return r; }
double exp2_(double x)
{
    if (x < -1000) return 0;
    if (x > 1000) x = 1000;
    long n = (long)x;                                   /* f = x - n stays in (-1, 1), the range of f2xm1 */
    double r, f = x - n;
    __asm__("f2xm1" : "=t"(r) : "0"(f));
    union { uint64_t u; double d; } s = { .u = (uint64_t)(n + 1023) << 52 };
    return (r + 1) * s.d;
}
static double pow_(double x, double y) { return x > 0 ? exp2_(y * log2_(x)) : 0; }
static double tan_(double x) { double r; __asm__("fptan\n\tfstp %%st(0)" : "=t"(r) : "0"(x)); return r; }

#define TSF_IMPLEMENTATION
#define TSF_STATIC
#define TSF_NO_STDIO
#define TSF_MALLOC  hmalloc
#define TSF_REALLOC hrealloc
#define TSF_FREE(p) ((void)(p))
#define TSF_MEMCPY  memcpy
#define TSF_MEMSET  memset
#define TSF_POW     pow_
#define TSF_POWF    (float)pow_
#define TSF_EXPF(x) ((float)exp2_((x) * 1.4426950408889634))
#define TSF_LOG(x)  (log2_(x) * 0.6931471805599453)
#define TSF_LOG10(x) (log2_(x) * 0.3010299956639812)
#define TSF_TAN     tan_
#define TSF_SQRT    __builtin_sqrt
#define TSF_SQRTF   __builtin_sqrtf
#include "tsf/tsf.h"

static tsf *sf;

int midi_init(void *font, uint32_t len, uint32_t blk)
{
    heap = (uint8_t *)font + ((len + 4095) & ~4095u);
    heap_end = (uint8_t *)font + blk;
    if (!(sf = tsf_load_memory(font, len))) return -1;
    tsf_set_output(sf, TSF_STEREO_INTERLEAVED, 48000, -10);  /* at 0 dB a dense GM passage (38 voices) peaked at 1.8x full scale */
    tsf_set_max_voices(sf, 64);                         /* allocated now: the synth never allocates while playing */
    for (int ch = 15; ch >= 0; ch--) tsf_channel_set_presetnumber(sf, ch, 0, ch == 9);   /* 15 first: one allocation */
    return 0;
}

static void midi_msg(int st, int d0, int d1)
{
    int ch = st & 15;
    switch (st >> 4) {
    case 0x8: tsf_channel_note_off(sf, ch, d0); break;
    case 0x9: if (d1) tsf_channel_note_on(sf, ch, d0, d1 / 127.0f); else tsf_channel_note_off(sf, ch, d0); break;
    case 0xb: tsf_channel_midi_control(sf, ch, d0, d1); break;
    case 0xc: tsf_channel_set_presetnumber(sf, ch, d0, ch == 9); break;
    case 0xe: tsf_channel_set_pitchwheel(sf, ch, d0 | d1 << 7); break;
    }                                                   /* aftertouch (A, D) is ignored */
}

/* shortcut: SysEx is skipped, so GS/GM resets do nothing; add them when a game needs them */
static void midi_byte(uint8_t b)
{
    static uint8_t st, d[2], n, sysex;
    if (b >= 0xf8) return;                              /* real time */
    if (b & 0x80) {
        sysex = b == 0xf0;
        st = b < 0xf0 ? b : 0;                          /* system common cancels running status */
        n = 0;
        return;
    }
    if (sysex || !st) return;
    d[n++] = b;
    if (n < ((st & 0xe0) == 0xc0 ? 1 : 2)) return;      /* C and D carry one data byte */
    n = 0;
    midi_msg(st, d[0], d[1]);
}

void midi_render(int16_t *buf, int frames)
{
    uint32_t t;
    if (midi_ok == 2) { mt32_render(buf, frames); return; }
    while ((t = midi_ring.tail) != __atomic_load_n(&midi_ring.head, __ATOMIC_ACQUIRE)) {
        midi_byte(midi_ring.buf[t % RING_SIZE]);
        __atomic_store_n(&midi_ring.tail, t + 1, __ATOMIC_RELEASE);
    }
    tsf_render_short(sf, buf, frames, 0);
}
