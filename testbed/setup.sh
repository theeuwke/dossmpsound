#!/bin/sh
# Builds dos.img from the official FreeDOS 1.4 Lite USB image:
# the installer is switched off, and boot ends by calling D:\AUTORUN.BAT if it exists.
set -e
cd "$(dirname "$0")"
url=https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/distributions/1.4/FD14-LiteUSB.zip
sum=857dcd2ebf9d3d094320154db5fb5b830acba6fb98f981a95a0ca7ab3350338b
mkdir -p dl
[ -f dl/FD14-LiteUSB.zip ] || curl -fsSL -o dl/FD14-LiteUSB.zip "$url"
echo "$sum  dl/FD14-LiteUSB.zip" | sha256sum -c --quiet
unzip -p dl/FD14-LiteUSB.zip FD14LITE.img > dos.img
img=dos.img@@32256  # partition 1 starts at sector 63
mren -i "$img" ::/SETUP.BAT ::/SETUP.OFF
{ mtype -i "$img" ::/FDAUTO.BAT; printf 'if exist D:\\AUTORUN.BAT call D:\\AUTORUN.BAT\r\n'; } > dl/FDAUTO.BAT
mcopy -o -i "$img" dl/FDAUTO.BAT ::/FDAUTO.BAT
rm dl/FDAUTO.BAT
mkdir -p share
echo "dos.img ready"
