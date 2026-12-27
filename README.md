# dossmpsound

A sound card for DOS that runs on an idle core of a multi-core PC. DOS sees an OPL3, a Sound Blaster 2.0 and an MPU-401 with a General MIDI or MT-32 synth, which behave like real hardware.

A small VT-x hypervisor traps the card's I/O ports. A second core, hidden from DOS, synthesises the sound and plays it through the PC's HD Audio.

**Status:** proof of concept. Wolfenstein 3D and Doom play with sound in the QEMU/KVM test bed. On real hardware (HP ProBook 6760b) it boots and games detect the card; HD Audio output is being worked on.

**Needs:** an Intel CPU with VT-x unrestricted guest (2010 or later), BIOS or CSM boot, HD Audio.

## Use it

- **Release zip** (Releases page): unzip to `C:\` on the DOS PC, add a General MIDI SoundFont as `C:\HV\GUGS.SF2`, type `GO`. For the MT-32, name your own control and PCM ROMs in `C:\HV\HV.CFG`. `README.TXT` inside explains the rest.
- **USB stick:** `./mkstick.sh` builds `dossmpsound-stick.img`: FreeDOS 1.4, dossmpsound and the GeneralUser GS soundfont, downloaded and checked. `./mkstick.sh /dev/disk/by-id/usb-...` also writes it to that stick, after asking. Boot from the stick and type `GO`.

## Source

| Folder | Contents |
|---|---|
| `poc/` | Hypervisor, loader, DOS test programs; see [poc/README.md](poc/README.md) |
| `testbed/` | Scripts for the QEMU/KVM FreeDOS test bed |

## License

GNU LGPL, version 2.1 or (at your option) any later version; see [LICENSE](LICENSE). Bundled: Nuked OPL3 (`poc/nuked`, LGPL-2.1-or-later), TinySoundFont (`poc/tsf`, MIT) and libmt32emu from Munt (`poc/munt`, LGPL-2.1-or-later).
