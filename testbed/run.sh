#!/bin/sh
# Boots the FreeDOS test bed: 2 vCPUs with nested VT-x, 256 MB (the soundfont needs ~100 MB of XMS), Intel HDA, share/ as drive D:, COM1 on stdout.
# AUDIO=wav writes the guest's sound to qemu.wav; AUDIO=none mutes it. SHARE=dir replaces share/.
# IMG=file boots another C: image, e.g. the stick image from ../mkstick.sh. Extra arguments go to QEMU, e.g. ./run.sh -display none. qmp.sock lets tools inspect the running VM.
# use-timer=off: with it on, QEMU's HDA model overruns its own buffer on PulseAudio/PipeWire and clicks.
# lost_tick_policy=discard: KVM replays missed timer ticks back to back; Doom's timer handler then nests and IRQ 0 stays in service. Real PCs drop them.
cd "$(dirname "$0")"
exec qemu-system-x86_64 -enable-kvm -cpu host -smp 2 -m 256 -machine pc -global kvm-pit.lost_tick_policy=discard \
  -drive file="${IMG:-dos.img}",format=raw,if=ide,index=0 \
  -drive file=fat:"${SHARE:-share}",format=raw,if=ide,index=1,snapshot=on \
  -audiodev "${AUDIO:-pa}",id=snd0 -device intel-hda -device hda-output,audiodev=snd0,use-timer=off \
  -serial stdio -qmp unix:qmp.sock,server=on,wait=off "$@"
