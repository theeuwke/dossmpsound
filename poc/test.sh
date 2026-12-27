#!/bin/sh
# Builds the PoC, boots the test bed headless, runs VMXLOAD, OPLTEST, SBTEST and MIDITEST, and checks the timers, the SB, the MPU and the sound.
# NOHV=1 skips VMXLOAD: the negative control, which must stay silent.
# ALT=1 sets BLASTER=A240 I5 D3 P300 and builds the tests for it. CFG='lines' becomes the settings file HV.CFG, which then names the soundfont.
# MT32='control.rom pcm.rom' copies them as D:\CTRL.ROM and D:\PCM.ROM and plays MIDITEST on Munt; that tone is checked for pitch only.
set -e
cd "$(dirname "$0")"
make -s
T=../testbed
rm -rf $T/.poc && mkdir $T/.poc
cp $T/share/VMXLOAD.COM $T/share/HV.BIN $T/share/OPLTEST.COM $T/share/SBTEST.COM $T/share/MIDITEST.COM $T/.poc/
cp $T/dl/GeneralUser-GS.sf2 $T/.poc/GUGS.SF2
if [ -n "$ALT" ]; then
  as --64 --defsym SB=0x240 --defsym IRQ=5 --defsym DMA=3 -o $T/.poc/sb.o sbtest.S
  as --64 --defsym MPU=0x300 -o $T/.poc/midi.o miditest.S
  for f in sb:SBTEST midi:MIDITEST; do
    ld -m elf_x86_64 -Ttext 0x100 --oformat binary --no-warn-rwx-segments -o $T/.poc/${f#*:}.COM $T/.poc/${f%:*}.o
  done
fi
SF=' D:\\GUGS.SF2'
if [ -n "$MT32" ]; then set -- $MT32; cp "$1" $T/.poc/CTRL.ROM; cp "$2" $T/.poc/PCM.ROM; SF=' D:\\CTRL.ROM D:\\PCM.ROM'; fi
[ -z "$CFG" ] || { printf '%s\n' "$CFG" | sed 's/$/\r/' > $T/.poc/HV.CFG; SF=; }
{ printf '@echo off\r\n'
  [ -z "$ALT" ] || printf 'SET BLASTER=A240 I5 D3 P300 T3\r\n'
  [ -n "$NOHV" ] || printf 'D:\\VMXLOAD.COM D:\\HV.BIN%s > COM1\r\n' "$SF"
  printf 'D:\\OPLTEST.COM > COM1\r\nD:\\SBTEST.COM > COM1\r\nD:\\MIDITEST.COM > COM1\r\nfdapm poweroff\r\n'; } > $T/.poc/AUTORUN.BAT
rm -f $T/qemu.wav
SHARE=.poc AUDIO=wav timeout 90 $T/run.sh -display none | tr -d '\r' | tee $T/.poc/serial.log || true
python3 -I wavcheck.py $T/qemu.wav 3 ${MT32:+1}
grep -q '^OPLTEST: timers ok' $T/.poc/serial.log || { echo 'FAIL: OPL timers'; exit 1; }
grep -q '^SBTEST: IRQ [0-9] ok' $T/.poc/serial.log && grep -q '^SBTEST: playback ok' $T/.poc/serial.log || { echo 'FAIL: SB'; exit 1; }
grep -q '^MIDITEST: MPU-401 ok' $T/.poc/serial.log || { echo 'FAIL: MPU-401'; exit 1; }
[ -z "$MT32" ] || { grep -q '^mt32: ready' $T/.poc/serial.log && grep -q '^mt32: LCD "MIDITEST' $T/.poc/serial.log; } || { echo 'FAIL: MT-32'; exit 1; }
[ -z "$ALT" ] || grep -q 'Sound Blaster at 240, IRQ 5, DMA 3; MPU-401 at 300' $T/.poc/serial.log || { echo 'FAIL: BLASTER'; exit 1; }
