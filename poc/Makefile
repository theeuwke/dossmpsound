VERSION = 0.1.0
CFLAGS = -DVERSION='"$(VERSION)"' -O2 -m64 -ffreestanding -fno-pic -mcmodel=kernel -mno-red-zone -mgeneral-regs-only \
         -fno-stack-protector -fcf-protection=none -fno-asynchronous-unwind-tables \
         -fno-tree-loop-distribute-patterns -Wall
CXXFLAGS = $(filter-out -mgeneral-regs-only -ffreestanding -Wall,$(CFLAGS)) -fno-exceptions -fno-rtti -fno-threadsafe-statics \
           -fno-use-cxa-atexit -fno-math-errno -U_FORTIFY_SOURCE
MUNT = $(addprefix munt/,$(addsuffix .o,Analog BReverbModel Display File LA32FloatWaveGenerator LA32Ramp LA32WaveGenerator \
         MidiStreamParser Part Partial PartialManager Poly ROMInfo Synth Tables TVA TVF TVP sha1/sha1))
OUT = ../testbed/share

all: $(OUT)/VMXLOAD.COM $(OUT)/HV.BIN $(OUT)/OPLTEST.COM $(OUT)/SBTEST.COM $(OUT)/MIDITEST.COM $(OUT)/HVLOG.COM $(OUT)/LOADFIX.COM $(OUT)/HV.CFG

$(OUT)/VMXLOAD.COM: loader.o
$(OUT)/OPLTEST.COM: opltest.o
$(OUT)/SBTEST.COM: sbtest.o
$(OUT)/MIDITEST.COM: miditest.o
$(OUT)/HVLOG.COM: hvlog.o
$(OUT)/LOADFIX.COM: loadfix.o
$(OUT)/%.COM:
	ld -m elf_x86_64 -Ttext 0x100 --oformat binary --no-warn-rwx-segments -o $@ $<

$(OUT)/HV.CFG: HV.CFG
	cp $< $@

$(OUT)/HV.BIN: hv.elf
	objcopy -O binary $< $@

hv.elf: entry.o hv.o hda.o sb.o mpu.o midi.o opl3.o mt32.o $(MUNT) hv.ld
	ld -m elf_x86_64 -T hv.ld -nostdlib --no-warn-rwx-segments -o $@ $(filter %.o,$^)

%.o: %.S
	as --64 -o $@ $<
hv.o hda.o sb.o mpu.o: hv.h
midi.o: midi.c hv.h tsf/tsf.h
	$(CC) $(filter-out -mgeneral-regs-only,$(CFLAGS)) -fno-math-errno -Wno-unused-function -c -o $@ $<
opl3.o: nuked/opl3.c nuked/opl3.h
	$(CC) $(CFLAGS) -w -c -o $@ $<
mt32.o: mt32.cpp hv.h $(wildcard munt/*.h)
	$(CXX) $(CXXFLAGS) -Wall -c -o $@ $<
munt/%.o: munt/%.cpp $(wildcard munt/*.h)
	$(CXX) $(CXXFLAGS) -w -c -o $@ $<

# the release zip: unzipped to C:\ it gives C:\GO.BAT and the folder C:\HV
dist:
	$(MAKE) clean
	$(MAKE) all
	rm -rf ../dist/tmp && mkdir -p ../dist/tmp/HV
	cp $(addprefix $(OUT)/,VMXLOAD.COM HV.BIN HV.CFG HVLOG.COM LOADFIX.COM OPLTEST.COM SBTEST.COM MIDITEST.COM) ../dist/tmp/HV/
	cp GO.BAT README.TXT ../dist/tmp/
	sed 's/$$/\r/' ../LICENSE > ../dist/tmp/LICENSE.TXT
	rm -f ../dist/dossmpsound-$(VERSION).zip
	cd ../dist/tmp && zip -qrX ../dossmpsound-$(VERSION).zip .
	rm -rf ../dist/tmp

clean:
	rm -f *.o munt/*.o munt/sha1/*.o hv.elf

.PHONY: all dist clean
