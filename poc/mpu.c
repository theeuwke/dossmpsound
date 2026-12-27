/* MPU-401 at 330h on core 0, in UART mode: MIDI bytes go to the hidden core's synth over midi_ring. */
#include "hv.h"

struct ring midi_ring;
static uint8_t uart, q[4], qn;                          /* q: bytes waiting for the game to read */

/* shortcut: intelligent-mode commands are only acknowledged, data written outside UART mode is dropped,
   and there is no IRQ or MIDI input; enough for UART-mode games, until intelligent mode is added */
static void reply(uint8_t v) { if (qn < sizeof(q)) q[qn++] = v; }

uint8_t mpu_in(uint16_t port)
{
    if (port & 1) return 0x3f | (qn ? 0 : 0x80);       /* bit 6 clear: ready for a byte; bit 7 clear: a byte to read */
    if (!qn) return 0xff;
    uint8_t v = q[0];
    for (int i = 1; i < qn; i++) q[i - 1] = q[i];
    qn--;
    return v;
}

void mpu_out(uint16_t port, uint8_t v)
{
    if (!(port & 1)) {
        if (!uart) return;
        uint32_t h = midi_ring.head;
        if (h - midi_ring.tail >= RING_SIZE) { midi_ring.dropped++; return; }
        midi_ring.buf[h % RING_SIZE] = v;
        __atomic_store_n(&midi_ring.head, h + 1, __ATOMIC_RELEASE);
        return;
    }
    if (uart) { if (v == 0xff) uart = 0; return; }      /* in UART mode only reset counts, and it is not acknowledged */
    if (v == 0xff) qn = 0;
    reply(0xfe);
    if (v == 0x3f) uart = 1;
    else if (v == 0xac) reply(0x15);                    /* version 1.5 */
    else if (v == 0xad) reply(0x01);                    /* revision */
}
