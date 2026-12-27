VERSION = 0.1.0
CFLAGS = -DVERSION='"$(VERSION)"' -O2 -m64 -ffreestanding -fno-pic -mcmodel=kernel -mno-red-zone -mgeneral-regs-only \
         -fno-stack-protector -fcf-protection=none -fno-asynchronous-unwind-tables \
         -fno-tree-loop-distribute-patterns -Wall
OUT = ../testbed/share

all: $(OUT)/VMXLOAD.COM $(OUT)/HV.BIN $(OUT)/OPLTEST.COM $(OUT)/SBTEST.COM $(OUT)/MIDITEST.COM $(OUT)/HVLOG.COM $(OUT)/HV.CFG

$(OUT)/VMXLOAD.COM: loader.o
$(OUT)/OPLTEST.COM: opltest.o
$(OUT)/SBTEST.COM: sbtest.o
$(OUT)/MIDITEST.COM: miditest.o
$(OUT)/HVLOG.COM: hvlog.o
$(OUT)/%.COM:
	ld -m elf_x86_64 -Ttext 0x100 --oformat binary --no-warn-rwx-segments -o $@ $<

$(OUT)/HV.CFG: HV.CFG
	cp $< $@

$(OUT)/HV.BIN: hv.elf
	objcopy -O binary $< $@

hv.elf: entry.o hv.o hda.o sb.o mpu.o midi.o opl3.o hv.ld
	ld -m elf_x86_64 -T hv.ld -nostdlib --no-warn-rwx-segments -o $@ entry.o hv.o hda.o sb.o mpu.o midi.o opl3.o

%.o: %.S
	as --64 -o $@ $<
hv.o hda.o sb.o mpu.o: hv.h
midi.o: midi.c hv.h tsf/tsf.h
	$(CC) $(filter-out -mgeneral-regs-only,$(CFLAGS)) -fno-math-errno -Wno-unused-function -c -o $@ $<
opl3.o: nuked/opl3.c nuked/opl3.h
	$(CC) $(CFLAGS) -w -c -o $@ $<

# the release zip: unzipped to C:\ it gives C:\GO.BAT and the folder C:\HV
dist:
	$(MAKE) clean
	$(MAKE) all
	rm -rf ../dist/tmp && mkdir -p ../dist/tmp/HV
	cp $(addprefix $(OUT)/,VMXLOAD.COM HV.BIN HV.CFG HVLOG.COM OPLTEST.COM SBTEST.COM MIDITEST.COM) ../dist/tmp/HV/
	cp GO.BAT README.TXT ../dist/tmp/
	sed 's/$$/\r/' ../LICENSE > ../dist/tmp/LICENSE.TXT
	rm -f ../dist/dossmpsound-$(VERSION).zip
	cd ../dist/tmp && zip -qrX ../dossmpsound-$(VERSION).zip .
	rm -rf ../dist/tmp

clean:
	rm -f *.o hv.elf

.PHONY: all dist clean
