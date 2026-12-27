#!/bin/sh
# Headless check of the test bed: builds TBCHECK.COM, boots, and expects VT-x and an HDA in the guest.
set -e
cd "$(dirname "$0")"
as --32 -o tbcheck.o tbcheck.S
ld -m elf_i386 -Ttext 0x100 --oformat binary -o share/TBCHECK.COM tbcheck.o
rm tbcheck.o
rm -rf .smoke && mkdir .smoke && cp share/* .smoke/
printf '@echo off\r\nD:\\TBCHECK.COM > COM1\r\nfdapm poweroff\r\n' > .smoke/AUTORUN.BAT
SHARE=.smoke AUDIO=none timeout 60 ./run.sh -display none | tr -d '\r' | tee .smoke/out.txt || true
grep -q '^VMX: yes' .smoke/out.txt && grep -q '^HDA: dev' .smoke/out.txt && echo PASS || { echo FAIL; exit 1; }
