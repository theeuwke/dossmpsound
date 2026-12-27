#!/bin/sh
# ./mkstick.sh [device]: builds dossmpsound-stick.img, a FreeDOS 1.4 boot stick with dossmpsound in C:\HV
# and the GeneralUser GS soundfont. Both are downloaded once into testbed/dl and checked.
# With a device, e.g. /dev/disk/by-id/usb-..., it then writes the image to that USB stick (sudo; asks first).
# MB=1024 ./mkstick.sh makes the FAT16 partition bigger, for games (64-2047, default 256).
# Needs: make, gcc, binutils, zip, unzip, curl, mtools, sfdisk.
set -e
cd "$(dirname "$0")"
MB=${MB:-256}
[ "$MB" -ge 64 ] && [ "$MB" -le 2047 ] || { echo "MB must be 64 to 2047"; exit 1; }
fd_url=https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/distributions/1.4/FD14-LiteUSB.zip
fd_sum=857dcd2ebf9d3d094320154db5fb5b830acba6fb98f981a95a0ca7ab3350338b
sf_url=https://raw.githubusercontent.com/mrbumpy409/GeneralUser-GS/97049183643d5fc5a9322a69c5b09efb667c6c3a/GeneralUser-GS.sf2
sf_sum=9575028c7a1f589f5770fccc8cff2734566af40cd26ed836944e9a5152688cfe
dl=testbed/dl
img=dossmpsound-stick.img

mkdir -p $dl
[ -f $dl/FD14-LiteUSB.zip ] || curl -fL -o $dl/FD14-LiteUSB.zip "$fd_url"
[ -f $dl/GeneralUser-GS.sf2 ] || curl -fL -o $dl/GeneralUser-GS.sf2 "$sf_url"
printf '%s  %s\n%s  %s\n' $fd_sum $dl/FD14-LiteUSB.zip $sf_sum $dl/GeneralUser-GS.sf2 | sha256sum -c --quiet

make -C poc -s dist
zip=$(ls -t dist/dossmpsound-*.zip | head -n 1)
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
unzip -q $dl/FD14-LiteUSB.zip FD14LITE.img -d "$t"
mkdir "$t/fd" "$t/hv"
mcopy -s -n -i "$t/FD14LITE.img@@32256" '::*' "$t/fd/"
unzip -q -j "$t"/fd/packages/base/choice.zip BIN/CHOICE.EXE -d "$t"/fd/freedos/bin   # menus need it; Lite lacks it
unzip -q "$zip" -d "$t/hv"
cp "$t"/hv/HV/LOADFIX.COM "$t"/fd/freedos/bin   # also on the PATH; Lite lacks it
cp $dl/GeneralUser-GS.sf2 "$t/hv/HV/GUGS.SF2"

# one FAT16 partition from sector 63, with FreeDOS's MBR and boot sector code
rm -f $img
truncate -s ${MB}M $img
echo 'start=63, type=6, bootable' | sfdisk -q $img
dd if="$t/FD14LITE.img" of=$img bs=446 count=1 conv=notrunc status=none
dd if="$t/FD14LITE.img" of="$t/vbr.bin" bs=512 skip=63 count=1 status=none
size=$(sfdisk -d $img | sed -n 's/.*size= *\([0-9]*\).*/\1/p')
p=$img@@32256
mformat -i $p -B "$t/vbr.bin" -T "$size" -h 16 -s 63 -H 63 -v DOSSMPSOUND ::
mcopy -s -i $p "$t"/fd/* "$t"/hv/* ::/
mren -i $p ::/SETUP.BAT ::/SETUP.OFF                  # no installer at boot
{ mtype -i $p ::/FDAUTO.BAT; printf 'echo Type GO to start dossmpsound.\r\n'; } > "$t/FDAUTO.BAT"
mcopy -o -i $p "$t/FDAUTO.BAT" ::/FDAUTO.BAT
echo "$img ready: $MB MB, $(mdir -i $p :: | grep "bytes free" | tr -s " ")"

[ -n "$1" ] || { echo "To write it to a USB stick: ./mkstick.sh /dev/disk/by-id/usb-..."; exit 0; }
dev=$(readlink -f "$1")
[ -b "$dev" ] && [ "$(lsblk -dno TYPE "$dev")" = disk ] || { echo "$1 is not a whole disk"; exit 1; }
[ "$(lsblk -dno TRAN "$dev")" = usb ] || { echo "$1 is not a USB disk; nothing written"; exit 1; }
[ "$(lsblk -bdno SIZE "$dev")" -ge "$(stat -c %s $img)" ] || { echo "$1 is smaller than $MB MB"; exit 1; }
echo "$dev: $(lsblk -dno VENDOR,MODEL,SIZE,SERIAL "$dev" | tr -s ' ')"
printf 'Erase everything on %s and write %s? Type yes: ' "$dev" "$img"
read -r answer
[ "$answer" = yes ] || { echo "Nothing written."; exit 1; }
for part in $(lsblk -lnpo NAME,MOUNTPOINTS "$dev" | awk 'NF > 1 { print $1 }'); do udisksctl unmount -b "$part"; done
sudo wipefs -aq "$dev"
sudo dd if=$img of="$dev" bs=4M conv=fsync status=progress
sudo cmp -n "$(stat -c %s $img)" $img "$dev"
echo "Written and verified. Boot from the stick and type GO."
