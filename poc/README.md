# OPL3, Sound Blaster, General MIDI and MT-32 on a hidden core: proof of concept

DOS runs as a VT-x guest. Port accesses to the OPL (388h, 228h), the Sound Blaster 2.0 (220h, DMA 1) and the MPU-401 (330h) exit to a thin hypervisor on core 0. A second core, unknown to DOS, runs Nuked OPL3 and a SoundFont synth or Munt (MT-32), mixes in the SB samples and plays through Intel HDA.

```
DOS game ──out 388h──▶ VM exit (core 0) ──ring──▶ hidden core: Nuked OPL3 ──▶ HDA DMA
          ◀─in 388h── OPL timer status from core 0 (TSC, calibrated on the PIT)
DOS game ──DSP 22Ch, DMA 02h..──▶ core 0 runs the DMA in TSC time ──ring──▶ hidden core: resample, mix
          ◀─INT 0Fh── IRQ 7 injected at the end of each block (VMX preemption timer, 1 ms)
DOS game ──out 330h──▶ core 0: MPU-401, UART mode ──ring──▶ hidden core: TinySoundFont or Munt ──▶ mix
```

| File | Role |
|---|---|
| `loader.S` | `VMXLOAD.COM`: XMS blocks for the hypervisor and the synth files (soundfont or MT-32 ROMs), the settings file, long mode, trampoline (also starts the hidden core) |
| `entry.S`, `hv.c` | Hypervisor: VMCS, EPT, port trap, OPL timers, CPUID/CR exits, hidden core start-up |
| `hda.c` | Hidden core: HDA set-up, OPL3 synthesis, SB resampling and mixing |
| `sb.c` | Core 0: SB 2.0 DSP, 8237 channel 1, samples to the hidden core |
| `mpu.c` | Core 0: MPU-401 in UART mode, MIDI bytes to the hidden core |
| `midi.c` | Hidden core: MIDI parser, TinySoundFont, heap and x87 math for it; built with SSE |
| `mt32.cpp` | Hidden core: Munt with its heap and the few libc calls it makes; built with SSE |
| `opltest.S` | `OPLTEST.COM`: AdLib detection, timer rates, then 2 s of 440 Hz |
| `sbtest.S` | `SBTEST.COM`: DSP reset and version, IRQ by F2h, 2 s of 440 Hz by auto-init DMA |
| `miditest.S` | `MIDITEST.COM`: MPU-401 reset and UART mode, an MT-32 display message, then 2 s of the GS Sine Wave at 440 Hz on channel 2 |
| `loadfix.S` | `LOADFIX.COM`: runs a program above the first 64 KB, for EXEPACK-packed games ("Packed file is corrupt"); reserves only what is free below it, as FreeDOS lacks LOADFIX |
| `hvlog.S` | `HVLOG.COM`: prints the hypervisor's log (also sent to COM1) through CPUID leaf `HVLG`; for PCs without a serial port |
| `nuked/` | Nuked OPL3 (LGPL-2.1), unchanged |
| `tsf/` | TinySoundFont (MIT), unchanged |
| `munt/` | libmt32emu 2.8.6 from Munt (LGPL-2.1+), the files the synth needs, unchanged; `config.h` written by hand |

## Run

Needs the test bed in `../testbed` (`setup.sh` once) and the GeneralUser GS soundfont in `../testbed/dl/GeneralUser-GS.sf2` (github.com/mrbumpy409/GeneralUser-GS, free licence).

```bash
./test.sh          # build, boot headless, record to ../testbed/qemu.wav, expect three clean 440 Hz tones
NOHV=1 ./test.sh   # control: without the hypervisor there is no OPL, no DSP, no MPU-401 and no sound
ALT=1 ./test.sh    # BLASTER=A240 I5 D3 P300, with the tests built for it
CFG="$(sed 's/C:.HV/D:/; s/\r$//' HV.CFG)" ./test.sh   # the default settings file, soundfont on D:
MT32='ctrl.rom pcm.rom' ./test.sh   # MIDITEST on Munt; that tone is checked for pitch only (no MT-32 sine)
```

To listen: `make`, then `../testbed/run.sh` and copy the soundfont to `../testbed/share/GUGS.SF2`, type `D:\VMXLOAD D:\HV.BIN D:\GUGS.SF2`, then `D:\OPLTEST`, `D:\SBTEST` or `D:\MIDITEST`. For the MT-32, give the control and PCM ROMs instead of the soundfont. Without either there is no MPU-401. Games that read `BLASTER` want `SET BLASTER=A220 I7 D1 T3`.

## Settings

- **`BLASTER`** sets the SB port, IRQ and DMA and the MPU-401 port (`A`, `I`, `D`, `P`). Games read the same variable, so set it before VMXLOAD; without it the defaults are `A220 I7 D1 P330`.
- **The settings file** has the hypervisor's name with extension `.CFG` (`HV.CFG`), in its folder: `[mpu] soundfont=` or `mt32=` (control ROM, then PCM ROM; it wins over `soundfont=`) and `[mixer] opl= sb= midi=` in percent, 0–200. `HV.CFG` is the commented default; `make` copies it to `../testbed/share`.
- The log shows the BLASTER it read, each setting it used, unknown keys and rejected values.

## Verified (QEMU 10.2, nested KVM)

- DOS resumes as a guest and powers off normally afterwards.
- AdLib detection passes through the trapped status port.
- OPL timers run at their rates: 53 and 13 overflows in 20 BIOS ticks, 5 of 5 runs.
- The TSC calibration matches the host kernel: 3302 MHz.
- Wolfenstein 3D 1.4 detects the AdLib, plays its music and runs level 1 (checked by screenshots and recording).
- The recording holds a 440 Hz tone for 1.99 s; the control run is silent.
- SBTEST: DSP 2.01, IRQ 7 by F2h, 21 auto-init blocks in 2 s, a 440 Hz tone without clicks; also 3 of 3 runs through PulseAudio (QEMU's own stream).
- Wolfenstein 3D 1.4 detects the Sound Blaster and plays its digitized sounds (gunshots) through it.
- Doom 1.9 (protected mode, DOS/4GW) detects the SB and plays its effects, with OPL or MPU-401 music. Before the PIC overlay below it reported "SB isn't responding".
- MIDITEST: the MPU-401 answers reset and UART mode, and the GS Sine Wave plays at 440 Hz without clicks; also 2 of 2 runs through PulseAudio.
- Without a soundfont, MIDITEST finds no MPU-401 and OPL and SB still pass.
- The x87 stand-ins for pow, exp, log, log10 and tan match glibc within 1e-14 (checked on the host).
- MT-32 (Munt 2.8.6, control ROM 1.07; CM-32L 1.02 too): the ROMs are recognised, the display message arrives by SysEx, and MIDITEST's note plays at 441 Hz, in QEMU from the command line and from `mt32=`.
- Stunts 1.1 through `LOADFIX`: MT-32 music. Its driver sends SysEx without F7 and with a status byte inside; the MT-32 feed ends a SysEx at any status byte, as a real MT-32 and DOSBox do.

## Test-bed quirks

QEMU's VGA status port (3DA) never shows vertical blanking apart from sync, so Wolfenstein 3D hangs at start-up, with or without the hypervisor. When the hypervisor finds it is a guest itself (CPUID hypervisor bit), it traps 3DA and sets the retrace bits from VGA 70 Hz timing. On real hardware 3DA is not trapped.

QEMU's HDA codec model clicks on PulseAudio/PipeWire with its default `use-timer=on`: its own 2048-frame buffer overruns (149 in 2 s, about 5 clicks a second). `run.sh` sets `use-timer=off`; the 440 Hz tone, captured from the speaker output, then has no clicks and 50 s of Wolfenstein 3D no overruns. `wavcheck.py` counts clicks in the tone; the hidden core logs `hda: underrun` if the DMA ever overtakes it. It reads the DMA position only every 250 µs: each read takes QEMU's global lock, and reading nonstop starved QEMU's audio thread into 21 ms bursts.

KVM's default PIT policy replays missed timer ticks back to back. Doom's timer handler then nests, and IRQ 0 stays in service: the game freezes within 30 s in most runs once its SB plays. `run.sh` sets `kvm-pit.lost_tick_policy=discard`, which drops missed ticks as a real PIT does; 0 of 7 runs froze, against 6 of 6 without it.

## Shortcuts

Each is marked `shortcut:` in the code.

- The hidden core is APIC ID 1 (QEMU); real PCs need the IDs from the ACPI MADT.
- HDA: bus 0 only; the first codec; each connected line-out, speaker or headphone pin gets a path to a DAC (depth 4, range entries in connection lists not expanded); on Intel controllers DMA snooping is switched on and IDT codecs get their pin power map cleared, both as Linux does; fixed 0 dB, no volume control.
- The guest can still see the hypervisor's memory; 3–4 GB is assumed to be the MMIO hole.
- No PAE PDPTE reload on emulated CR writes; string I/O to the OPL ports halts.
- If VT-x set-up fails the PC halts; there is no way back to plain DOS.
- About 21 ms latency; writes are applied when the hidden core sees them, without timestamps.
- SB: 2.0 only (no SB Pro stereo or mixer, no SB16); no direct DAC, ADPCM or recording; IRQ 3, 5 or 7 (master PIC), DMA 0, 1 or 3.
- SB IRQ: vector 08h + IRQ assumes the DOS PIC base. Port 20h is trapped so ISR/IRR reads show the injected IRQ and EOIs end it; Doom found no SB without it. No AEOI, poll or special mask mode.
- SB samples start 31 ms after the DMA; TSC and HDA clocks are not locked, so a long stream drifts slowly.
- MPU-401: UART mode only; intelligent-mode commands are only acknowledged; no IRQ, no MIDI input.
- MIDI: SysEx is skipped (no GS/GM reset; the MT-32 gets it); aftertouch is ignored; fixed gain of −10 dB.
- MT-32: full ROM images only, not the split halves; the debug messages from Munt stop after 32 lines.
- The synth's heap never frees; TSF keeps the samples as floats, so the soundfont takes 3× its size in XMS.
