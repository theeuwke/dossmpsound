/* Sound Blaster 2.0 on core 0, at the port, IRQ and 8-bit DMA channel in cfg. hv.c maps the port range
   to 220h-22Fh and the channel's address, count and page ports to those of channel 1.
   The DMA is run in TSC time here; the samples go to the hidden core through pcm_ring. */
#include "hv.h"

struct ring pcm_ring;                                   /* (rate << 8) | unsigned 8-bit sample */
volatile int sb_irq;                                    /* a block ended or F2h; hv.c delivers it */

/* the SB's 8237 channel as the guest programs it; the other channels stay on the real controller */
static struct { uint16_t base_addr, base_count, addr, count; uint8_t page, mode, masked, ff, tc; } dma = { .masked = 1 };

static struct {
    uint8_t cmd, need, got, arg[2], out[8], ohead, otail, test, speaker, reset;
    uint8_t playing, autoinit, paused, silent;
    uint32_t rate, left, block;
    uint64_t last, acc;
} dsp;

static const uint8_t nargs[256] = { [0x10] = 1, [0x14] = 2, [0x16] = 2, [0x17] = 2, [0x40] = 1, [0x48] = 2,
                                    [0x74] = 2, [0x75] = 2, [0x76] = 2, [0x77] = 2, [0x80] = 2, [0xe0] = 1, [0xe4] = 1 };

int sb_busy(void) { return dsp.playing || sb_irq; }

static void pcm_push(uint8_t s)
{
    uint32_t h = pcm_ring.head;
    if (h - pcm_ring.tail >= RING_SIZE) { pcm_ring.dropped++; return; }
    pcm_ring.buf[h % RING_SIZE] = dsp.rate << 8 | s;
    __atomic_store_n(&pcm_ring.head, h + 1, __ATOMIC_RELEASE);
}

/* Moves the bytes the DSP would have fetched since the last call; raises the IRQ at the end of a block. */
void sb_update(uint64_t now)
{
    uint64_t dt = now - dsp.last, hz = tsc_khz * 1000;
    dsp.last = now;
    if (!dsp.playing || dsp.paused || (!dsp.silent && dma.masked)) return;
    for (dsp.acc += dt * dsp.rate; dsp.acc >= hz; dsp.acc -= hz) {
        uint8_t s = 0x80;
        if (!dsp.silent) {
            s = *(volatile uint8_t *)(uintptr_t)((uint32_t)dma.page << 16 | dma.addr);
            dma.addr++;
            if (dma.count-- == 0) {                     /* terminal count */
                dma.tc = 1;
                if (dma.mode & 0x10) { dma.addr = dma.base_addr; dma.count = dma.base_count; }
                else dma.masked = 1;
            }
        }
        pcm_push(dsp.speaker ? s : 0x80);
        if (--dsp.left == 0) {
            sb_irq = 1;
            if (!dsp.autoinit) { dsp.playing = 0; break; }
            dsp.left = dsp.block;
        }
        if (!dsp.silent && dma.masked) break;
    }
}

static void dsp_put(uint8_t v) { dsp.out[dsp.ohead++ & 7] = v; }

static void dsp_start(uint32_t len, int autoinit, int silent)
{
    dsp.left = len; dsp.autoinit = autoinit; dsp.silent = silent;
    dsp.playing = 1; dsp.paused = 0; dsp.acc = 0;
}

static void dsp_write(uint8_t v)
{
    static uint8_t seen[32];
    if (dsp.got < dsp.need) { dsp.arg[dsp.got++] = v; if (dsp.got < dsp.need) return; }
    else { dsp.cmd = v; dsp.need = nargs[v]; dsp.got = 0; if (dsp.need) return; }
    uint32_t len = (dsp.arg[0] | dsp.arg[1] << 8) + 1;
    switch (dsp.cmd) {
    case 0x14: dsp_start(len, 0, 0); break;             /* 8-bit single cycle */
    case 0x1c: case 0x90: dsp_start(dsp.block, 1, 0); break;  /* auto-init, also high speed */
    case 0x91: dsp_start(dsp.block, 0, 0); break;       /* high speed single cycle */
    case 0x80: dsp_start(len, 0, 1); break;             /* silence block */
    case 0x40: dsp.rate = 1000000 / (256 - dsp.arg[0]); break;
    case 0x48: dsp.block = len; break;
    case 0xd0: dsp.paused = 1; break;
    case 0xd4: dsp.paused = 0; break;
    case 0xd1: dsp.speaker = 1; break;
    case 0xd3: dsp.speaker = 0; break;
    case 0xd8: dsp_put(dsp.speaker ? 0xff : 0); break;
    case 0xda: dsp.autoinit = 0; break;
    case 0x20: dsp_put(0x80); break;                    /* direct ADC: silence */
    case 0xe0: dsp_put(~dsp.arg[0]); break;
    case 0xe1: dsp_put(2); dsp_put(1); break;           /* DSP 2.01 */
    case 0xe4: dsp.test = dsp.arg[0]; break;
    case 0xe8: dsp_put(dsp.test); break;
    case 0xf2: sb_irq = 1; break;
    default:
        /* shortcut: no direct DAC (10h), ADPCM or recording; add them when a game needs them */
        if (!(seen[dsp.cmd >> 3] & 1 << (dsp.cmd & 7))) print("sb: DSP command %x ignored\n", dsp.cmd);
        seen[dsp.cmd >> 3] |= 1 << (dsp.cmd & 7);
    }
}

uint8_t sb_in(uint16_t port)
{
    switch (port) {
    case 0x22a: { uint8_t v = dsp.out[dsp.otail & 7]; if (dsp.otail != dsp.ohead) dsp.otail++; return v; }
    case 0x22c: return 0x7f;                            /* always ready for a command */
    case 0x22e: return dsp.otail != dsp.ohead ? 0xff : 0x7f;   /* also the IRQ acknowledge */
    case 0x02: case 0x03: {
        sb_update(rdtsc());
        uint16_t v = port == 2 ? dma.addr : dma.count;
        dma.ff ^= 1;
        return dma.ff ? v : v >> 8;
    }
    case 0x83: return dma.page;
    case 0x08: { uint8_t v = (inb(8) & ~(0x11 << cfg.sb_dma)) | (dma.tc ? 1 << cfg.sb_dma : 0); dma.tc = 0; return v; }
    }
    return 0xff;
}

void sb_out(uint16_t port, uint8_t v)
{
    sb_update(rdtsc());
    switch (port) {
    case 0x226:
        if (dsp.reset && !(v & 1)) {
            memset(&dsp, 0, sizeof(dsp));
            dsp.rate = 1000000 / 256;
            dsp_put(0xaa);
        }
        dsp.reset = v & 1;
        break;
    case 0x22c: dsp_write(v); break;
    case 0x02: case 0x03: {
        uint16_t *b = port == 2 ? &dma.base_addr : &dma.base_count;
        *b = dma.ff ? (*b & 0xff) | v << 8 : (*b & 0xff00) | v;
        dma.ff ^= 1;
        if (port == 2) dma.addr = dma.base_addr; else dma.count = dma.base_count;
        break;
    }
    case 0x83: dma.page = v; break;
    case 0x0a: if ((v & 3) == cfg.sb_dma) dma.masked = v >> 2 & 1; else outb(port, v); break;
    case 0x0b: if ((v & 3) == cfg.sb_dma) dma.mode = v; else outb(port, v); break;
    case 0x0c: dma.ff = 0; outb(port, v); break;
    case 0x0d: dma.ff = 0; dma.masked = 1; outb(port, v); break;
    case 0x0e: dma.masked = 0; outb(port, v); break;
    case 0x0f: dma.masked = v >> cfg.sb_dma & 1; outb(port, v); break;
    case 0x08: outb(port, v); break;
    }
}
