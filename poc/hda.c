/* The hidden core's side: Intel HDA output fed by Nuked OPL3, the Sound Blaster stream and the MIDI synth. */
#include "hv.h"
#include "nuked/opl3.h"

#define FRAMES 4096                                     /* cyclic buffer, 48 kHz 16-bit stereo */
#define AHEAD  1024                                     /* frames written ahead of the DMA, about 21 ms */

static volatile uint8_t *hda, *sd;
static uint32_t cad;
static int16_t audio_buf[FRAMES * 2] __attribute__((aligned(128)));
static uint32_t bdl[2][4] __attribute__((aligned(128)));
static opl3_chip chip;

#define R16(b, o) (*(volatile uint16_t *)((b) + (o)))
#define R32(b, o) (*(volatile uint32_t *)((b) + (o)))
#define WAIT(cond) ({ int _n = 0; while (!(cond) && _n++ < 100000) udelay(10); (cond); })

static uint32_t pci_read(int dev, int off) { outl(0xcf8, 0x80000000u | dev << 11 | off); return inl(0xcfc); }
static void pci_write(int dev, int off, uint32_t v) { outl(0xcf8, 0x80000000u | dev << 11 | off); outl(0xcfc, v); }

/* one codec verb over the immediate command interface; v holds the verb and its payload */
static uint32_t verb(uint32_t nid, uint32_t v)
{
    WAIT(!(R16(hda, 0x68) & 1));
    R32(hda, 0x60) = cad << 28 | nid << 20 | v;
    R16(hda, 0x68) = 3;                                 /* busy, and clear the old response */
    if (!WAIT((R16(hda, 0x68) & 3) == 2)) print("hda: no answer to verb %x\n", v);
    return R32(hda, 0x64);
}
#define PARAM(nid, id) verb(nid, 0xf0000 | (id))

static uint32_t amp_in_default, amp_out_default;
static uint32_t amp0(uint32_t nid, uint32_t caps, int out)   /* the 0 dB step of a widget's input or output amp */
{
    return (caps & 8 ? PARAM(nid, out ? 0x12 : 0x0d) : out ? amp_out_default : amp_in_default) & 0x7f;
}

/* entry i of a widget's connection list; shortcut: range entries are read as single nodes */
static uint32_t conn(uint32_t nid, int i)
{
    if (PARAM(nid, 0x0e) & 0x80) return verb(nid, 0xf0200 | (i & ~1)) >> 16 * (i & 1) & 0x7fff;
    return verb(nid, 0xf0200 | (i & ~3)) >> 8 * (i & 3) & 0x7f;
}

/* Follows a pin's connections through mixers and selectors to an output converter (DAC):
   selects or unmutes the input on that path and unmutes each output amp at 0 dB. */
static int path_to_dac(uint32_t nid, int depth)
{
    uint32_t caps = PARAM(nid, 9), type = caps >> 20 & 0xf;
    if (type == 0) return 1;
    if (depth == 4 || (type != 2 && type != 3 && type != 4)) return 0;
    int n = PARAM(nid, 0x0e) & 0x7f;
    for (int i = 0; i < n; i++) {
        if (!path_to_dac(conn(nid, i), depth + 1)) continue;
        verb(nid, 0x70500);                             /* power D0 */
        if (type == 2) { if (caps & 2) verb(nid, 0x37000 | i << 8 | amp0(nid, caps, 0)); }   /* mixer: unmute input i */
        else verb(nid, 0x70100 | i);                    /* pin or selector: connect input i */
        if (caps & 4) verb(nid, 0x3b000 | amp0(nid, caps, 1));
        return 1;
    }
    return 0;
}

int hda_init(void)
{
    int dev = 0;
    /* shortcut: bus 0, function 0 only; enough for QEMU and on-board HDA of most chipsets */
    while (dev < 32 && pci_read(dev, 8) >> 16 != 0x0403) dev++;
    if (dev == 32) { print("hda: no controller\n"); return -1; }
    uint64_t bar = pci_read(dev, 0x10);
    if ((bar & 6) == 4) bar |= (uint64_t)pci_read(dev, 0x14) << 32;
    hda = (volatile uint8_t *)(bar & ~0xfULL);
    pci_write(dev, 4, pci_read(dev, 4) | 6);            /* memory space, bus master */
    uint32_t devc = pci_read(dev, 0x78) & 0xffff;
    /* Intel PCH: clear No Snoop Enable, as Linux does; otherwise the DMA reads RAM and misses the samples in our cache.
       The upper half is write-1-to-clear status, left alone by writing 0. */
    if ((pci_read(dev, 0) & 0xffff) == 0x8086) pci_write(dev, 0x78, devc & ~0x800u);

    R32(hda, 0x08) &= ~1u;                              /* controller reset */
    WAIT(!(R32(hda, 0x08) & 1));
    R32(hda, 0x08) |= 1;
    WAIT(R32(hda, 0x08) & 1);
    udelay(1000);                                       /* codecs announce themselves within 521 us */
    uint16_t codecs = R16(hda, 0x0e);
    if (!codecs) { print("hda: no codec\n"); return -2; }
    cad = __builtin_ctz(codecs);

    uint32_t n = PARAM(0, 4);
    int afg = -1;
    for (int i = 0; i < (int)(n & 0xff); i++)
        if ((PARAM((n >> 16 & 0xff) + i, 5) & 0xff) == 1) { afg = (n >> 16 & 0xff) + i; break; }
    if (afg < 0) { print("hda: no audio function group\n"); return -3; }
    verb(afg, 0x70500);                                 /* power D0 */
    amp_in_default = PARAM(afg, 0x0d);
    amp_out_default = PARAM(afg, 0x12);
    print("hda: pci %x devc %x, codecs %x, codec %x subsystem %x, power %x, amp out %x\n", pci_read(dev, 0), devc,
          codecs, PARAM(0, 0), verb(afg, 0xf2000), verb(afg, 0xf0500), amp_out_default);
    if (PARAM(0, 0) >> 16 == 0x111d) {                  /* IDT: a vendor verb powers down pins 0a-10; Linux resets it */
        print("hda: IDT power map %x, cleared\n", verb(afg, 0xfec00));
        verb(afg, 0x7ec00);
    }
    n = PARAM(afg, 4);
    /* every output converter gets the stream; every connected analog output pin a path to one of them */
    for (uint32_t w = n >> 16 & 0xff; w < (n >> 16 & 0xff) + (n & 0xff); w++) {
        uint32_t caps = PARAM(w, 9), type = caps >> 20 & 0xf, cfg = 0, pc = 0;
        print("hda: node %x type %x caps %x", w, type, caps);
        if (type == 4) { cfg = verb(w, 0xf1c00); pc = PARAM(w, 0x0c); print(" config %x pincaps %x", cfg, pc); }
        int nc = caps & 0x100 ? PARAM(w, 0x0e) & 0x7f : 0;
        if (nc) print(" from");
        for (int i = 0; i < nc; i++) print(" %x", conn(w, i));
        print("\n");
        if (type == 0) {                                /* audio output */
            verb(w, 0x70500);
            verb(w, 0x70610);                           /* stream 1, channel 0 */
            verb(w, 0x20011);                           /* 48 kHz, 16 bit, stereo */
            if (caps & 4) verb(w, 0x3b000 | amp0(w, caps, 1));
            print("hda: dac %x stream %x format %x amp %x power %x\n", w, verb(w, 0xf0600), verb(w, 0xa0000),
                  verb(w, 0xba000), verb(w, 0xf0500));
        } else if (type == 4 && pc & 0x10 && cfg >> 30 != 1 && (cfg >> 20 & 0xf) <= 2) {  /* line out, speaker or headphone */
            verb(w, 0x70500);
            verb(w, (cfg >> 20 & 0xf) == 2 ? 0x707c0 : 0x70740);   /* output, plus headphone amp on headphone pins */
            if (pc & 0x10000) verb(w, 0x70c02);         /* EAPD */
            int ok = path_to_dac(w, 0);
            print("hda: pin %x %s, select %x control %x eapd %x power %x sense %x\n", w, ok ? "connected" : "has no path to a DAC",
                  verb(w, 0xf0100), verb(w, 0xf0700), verb(w, 0xf0c00), verb(w, 0xf0500), verb(w, 0xf0900));
        }
    }

    sd = hda + 0x80 + (R16(hda, 0) >> 8 & 0xf) * 0x20;  /* first output stream */
    sd[0] = 1; WAIT(sd[0] & 1);
    sd[0] = 0; WAIT(!(sd[0] & 1));
    uint64_t pa = virt_to_phys(audio_buf);
    for (int i = 0; i < 2; i++) {
        uint64_t a = pa + i * sizeof(audio_buf) / 2;
        bdl[i][0] = a; bdl[i][1] = a >> 32; bdl[i][2] = sizeof(audio_buf) / 2; bdl[i][3] = 0;
    }
    pa = virt_to_phys(bdl);
    R32(sd, 0x18) = pa; R32(sd, 0x1c) = pa >> 32;
    R32(sd, 0x08) = sizeof(audio_buf);
    R16(sd, 0x0c) = 1;                                  /* last valid BDL entry */
    R16(sd, 0x12) = 0x11;
    sd[2] = 1 << 4;                                     /* stream 1 */
    sd[0] = 2;                                          /* run */
    print("hda: playing, controller at %lx, codec %d\n", bar & ~0xfULL, (int)cad);
    return 0;
}

/* One 48 kHz sample of the SB stream, linearly interpolated. Starts once 31 ms are queued, to ride out
   bursty HDA reads; stops when the queue runs dry.
   shortcut: TSC and HDA clocks are not locked; a long stream drifts by about 6 ms a minute at 100 ppm. */
static int sb_sample(void)
{
    static uint32_t phase, rate, on;
    static int s0, s1;
    uint32_t t = pcm_ring.tail, level = __atomic_load_n(&pcm_ring.head, __ATOMIC_ACQUIRE) - t;
    if (!on) {
        if (!level || level < (pcm_ring.buf[t % RING_SIZE] >> 8) / 32) return 0;
        on = 1; phase = 0; s0 = s1 = 0;
        rate = pcm_ring.buf[t % RING_SIZE] >> 8;
    }
    for (phase += rate; phase >= 48000; phase -= 48000) {
        if (t == __atomic_load_n(&pcm_ring.head, __ATOMIC_ACQUIRE)) {
            static uint32_t dry;
            dry++;
            if (!(dry & (dry - 1))) print("hda: SB stream ran dry %d\n", (int)dry);   /* once per sound is normal */
            on = 0;
            return 0;
        }
        uint32_t e = pcm_ring.buf[t % RING_SIZE];
        __atomic_store_n(&pcm_ring.tail, ++t, __ATOMIC_RELEASE);
        rate = e >> 8; s0 = s1; s1 = ((int)(e & 0xff) - 128) << 6;
    }
    return s0 + (s1 - s0) * (int)phase / 48000;
}

static int16_t clamp(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

void audio_loop(void)
{
    uint32_t wp = 0, writes = 0, prev = 0, underruns = 0, mi = 64;
    static int16_t mbuf[64 * 2];                        /* the synth renders in blocks of 64 frames */
    OPL3_Reset(&chip, 48000);
    for (;;) {
        uint32_t play = R32(sd, 0x04) / 4;              /* DMA position in frames */
        if (((play - prev) & (FRAMES - 1)) > ((wp - prev) & (FRAMES - 1))) {
            wp = play;                                  /* the DMA overtook us: resync, or we would wait a whole lap */
            underruns++;
            if (!(underruns & (underruns - 1))) print("hda: underrun %d\n", (int)underruns);
        }
        static uint32_t still;
        if (play != prev) still = 0;
        else if (++still == 4000) print("hda: DMA stuck at frame %x for 1 s, stream status %x\n", play, sd[3]);
        prev = play;
        while (((wp - play) & (FRAMES - 1)) < AHEAD) {
            uint32_t t;
            while ((t = opl_ring.tail) != __atomic_load_n(&opl_ring.head, __ATOMIC_ACQUIRE)) {
                uint32_t e = opl_ring.buf[t % RING_SIZE];
                __atomic_store_n(&opl_ring.tail, t + 1, __ATOMIC_RELEASE);
                OPL3_WriteReg(&chip, e >> 8, e & 0xff);
                if (!writes++) print("hda: first OPL write %x\n", e);
            }
            OPL3_GenerateResampled(&chip, &audio_buf[wp * 2]);
            int sb = sb_sample() * cfg.sb;              /* volumes in percent */
            int l = audio_buf[wp * 2] * cfg.opl + sb, r = audio_buf[wp * 2 + 1] * cfg.opl + sb;
            if (midi_ok) {
                if (mi == 64) { midi_render(mbuf, 64); mi = 0; }
                l += mbuf[mi * 2] * cfg.midi; r += mbuf[mi * 2 + 1] * cfg.midi; mi++;
            }
            audio_buf[wp * 2] = clamp(l / 100);
            audio_buf[wp * 2 + 1] = clamp(r / 100);
            wp = (wp + 1) & (FRAMES - 1);
        }
        udelay(250);                                    /* under QEMU each position read takes its global lock */
    }
}
