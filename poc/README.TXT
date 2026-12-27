dossmpsound - a sound card for DOS on a spare CPU core
======================================================

DOS sees an OPL3 (AdLib), a Sound Blaster 2.0 and an MPU-401 General MIDI
synth. A small VT-x hypervisor traps their ports. A second CPU core, hidden
from DOS, makes the sound and plays it through the PC's HD Audio.

Status: proof of concept. Works in QEMU/KVM. On real PCs it boots and games
detect the card, but HD Audio output is still being worked on.

Needs
- Intel CPU with VT-x "unrestricted guest" (2010 or later), 2+ cores
- BIOS or CSM boot, HD Audio, XMS (HIMEM), no EMM386 loaded before GO
- For MIDI, a General MIDI SoundFont such as GeneralUser GS,
  https://github.com/mrbumpy409/GeneralUser-GS, saved as C:\HV\GUGS.SF2

Install
  Unzip to C:\ so you get C:\GO.BAT and C:\HV\.

Run
  GO                            starts it; sets BLASTER=A220 I7 D1 P330 T3
  C:\HV\OPLTEST                 test tone on the OPL3
  C:\HV\SBTEST                  test tone on the Sound Blaster
  C:\HV\MIDITEST                test tone on the MPU-401
  C:\HV\HVLOG > C:\HV\LOG.TXT   saves the log
  JEMM386 LOAD works after GO, if a game needs EMS.

Settings
  BLASTER in GO.BAT: port A220/240/260/280, IRQ I3/5/7, DMA D0/1/3,
  MPU-401 P300-340. Games read the same variable.
  C:\HV\HV.CFG: the soundfont, and volumes for OPL, SB and MIDI.

Problems: please open an issue with LOG.TXT attached at
  https://github.com/theeuwke/dossmpsound/issues

License: GNU LGPL 2.1 or later, see LICENSE.TXT. Source code:
  https://github.com/theeuwke/dossmpsound
Includes Nuked OPL3 (LGPL 2.1 or later) and TinySoundFont (MIT).
