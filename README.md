# PCem libretro core

A libretro core of [PCem](https://github.com/sarah-walker-pcem/pcem), the IBM PC and compatibles emulator: from the IBM 5150 PC and XT clones through the 286, 386 and 486 to Pentium and Pentium II boards, with CGA, EGA, VGA and SVGA cards up to the S3 ViRGE and nVidia RIVA TNT, Sound Blaster, AdLib and Gravis UltraSound sound, and the 3dfx Voodoo. PCem's own README is [README-PCem.md](README-PCem.md), the machines it emulates are in [SYSTEMS.md](SYSTEMS.md).

**Upstream:** PCem v18-rc1 and later, `dev` at aba65f98, merged on 16 December 2026 (`upstream.version`). RetroArch shows the core's version as `v18 aba65f9 (libretro core <commit>)`.

The emulator is upstream PCem as it is; `src/libretro/libretro.c` stands in for its SDL2 and wxWidgets frontends.

## Platforms

`src/Makefile.libretro` builds the core; GitHub Actions builds it for Linux x86-64 and ARM64 and Windows x86-64 (`.github/workflows/libretro.yml`), the buildbot from `.gitlab-ci.yml` for Linux (x86-64, x86, ARM64), Windows (x86-64, x86), macOS (x86-64, ARM64), Android (arm64-v8a, armeabi-v7a, x86, x86_64), iOS, tvOS and Switch. The CPU runs on PCem's recompiler on x86-64, x86, ARM64 and 32-bit ARM hosts. On iOS, tvOS and Switch there is no memory that generated code can run from, so the interpreter emulates the CPU and the CPU Recompiler option is not shown; it is slow, and the machines whose CPUs standalone PCem only runs on the recompiler (Pentium and later) may not work there. Tested in RetroArch on an ARM64 Linux machine (Snapdragon 7c): the AMI XT clone and the AMI 486 (on the recompiler) boot to their BIOS.

## Files

Everything goes under RetroArch's system directory, in `pcem/`:

- `pcem/roms/`: PCem's ROM set, as standalone PCem has it (for example `pcem/roms/ami486/ami486.bin`). Only models whose ROMs are there are offered.
- `pcem/configs/`: machine configurations. The core writes `libretro.cfg` there from its options.
- `pcem/nvr/`: the machines' CMOS settings. `pcem/nvr/default/` gets PCem's default settings of each model from the core at start (the repository's `nvr/`, as standalone PCem ships them), a file already there is kept. On a machine's first start, before it has a CMOS file of its own, the core sets its hard disks (user type 47 with the image's geometry, or none), its memory and a valid clock in the AT CMOS, so that the BIOS does not stop at a CMOS error; IBM's PS/1 and PS/2 models keep their defaults.
- `pcem/pcem.cfg`: PCem's global settings.

## Content

- **A PCem machine configuration (`.cfg`)**, made with standalone PCem: that machine, with its disks, drives, cards and memory. The core options do not change it.
- **A floppy image** (`.img`, `.ima`, `.vfd`, `.flp`, `.fdi`, …): a machine from the core options, with the image in drive A:.
- **A CD image** (`.iso`, `.cue`): a machine from the core options, with the image in its CD-ROM drive (on the secondary IDE channel, as PCem has it by default; the model needs an IDE controller).
- **A hard disk image** (`.vhd`, `.hdd`, or an `.img`/`.ima` bigger than a floppy): a machine from the core options with the image as its hard disk C:, on IDE (XTIDE on an XT). The geometry is the VHD's, else the one the image's partition table was made with, else 16 heads and 63 sectors per track.
- **An `.m3u` playlist** of floppy and CD images, one per line, relative to the playlist: a machine from the core options, with the first floppy in drive A: and the first CD image in the CD-ROM drive.
- **No content** (Load Core, Start Core): a machine from the core options. Without a disk it boots to its BIOS.

## Changing discs

Quick Menu > Disc Control changes discs while the machine runs, as the standalone's Disc and CD-ROM menus do. The list holds the content's images (an `.m3u`'s, or the floppy and CD image of a `.cfg`), and Load New Disc adds one. Eject and Insert act on the drive of the selected image: a floppy image goes into drive A:, a CD image into the CD-ROM drive. A machine made from the core options keeps the discs that are in its drives at Restart.

## MIDI

MIDI out (the MPU-401 and the Sound Blaster's MIDI port) goes to RetroArch's MIDI output device, Settings > Audio > MIDI > Output, for example a General MIDI synthesizer such as FluidSynth or Munt. With the output Off, MIDI music is silent. MIDI in comes from RetroArch's MIDI input device (Settings > Audio > MIDI > Input) to the MPU-401 in UART mode, for a keyboard played into a DOS sequencer; standalone PCem has no MIDI in.

## Core options

- **Model**: the machine, from those whose ROMs are present.
- **Graphics Card**: for a model without its own graphics.
- **CPU Manufacturer**, **CPU Speed**: the model's CPU of that maker that is the fastest at most that clock (Default: the model's first CPU).
- **FPU**: a coprocessor in the CPU's socket (CPUs with one built in always have it).
- **Sound Card**, **Gravis UltraSound**, **Game Blaster**, **Innovation SSI-2001**, **3dfx Voodoo Graphics** (PCI models), **Memory**, **CPU Recompiler**.
- **Host CD-ROM Drive**: one of the host's CD-ROM drives as the machine's, on Linux, Windows and macOS (on macOS only drives with a disc are listed), when the content is no CD image. A `.cfg` names its own drive (`cdrom_drive`, and `cdrom_device_path` on Linux), as standalone PCem writes it.
- **Network Card**: an NE2000 (ISA) or RTL8029AS (PCI) on the host's network through NAT, as standalone PCem's SLiRP (libslirp 4.7.0, in `src/networking/slirp`, BSD licence): the guest gets 10.2.0.15 by DHCP, with 10.2.0.2 as its gateway and 10.2.0.3 as its DNS server. Not on Switch.

They make the machine when the content is not a `.cfg`. A change takes effect at Restart, which writes the configuration again and builds the machine anew, as standalone PCem does when its settings change.

## Input

- Keyboard: the frontend's keyboard, as PC scan codes.
- Mouse: the frontend's mouse, as the mouse the configuration names (a serial Microsoft mouse by default).
- Joysticks: the core option Joystick chooses the gameport's joysticks, as standalone PCem's (two 2-button joysticks by default, 4-, 6- and 8-button ones, CH Flightstick Pro, Microsoft SideWinder Pad, Thrustmaster FCS, or none). Joystick n is RetroPad n: D-pad or left stick for X and Y, right stick for the third and fourth axes, B, A, Y, X, L, R, L2, R2, Select, Start for buttons 1 to 10, D-pad for a hat. A `.cfg` keeps its own joysticks.

## Save states

Save states (and so rewind, run-ahead and netplay) work on these machines; on any other the core reports none, rather than a state that would not load back:

- XT machines: IBM PC (where a tape is in its PZX file is not saved) and XT, the AMI, DTK, Generic, Juko, Phoenix and Hyundai Super-16 XT clones, Atari PC3, Commodore PC-10, Leading Edge Model M, NCR PC4i, Thomson TO16, Compaq Portable Plus and Deskpro, Schneider EuroPC, VTech Laser Turbo XT and Laser XT3, Xi8088, Zenith Data SupersPort, IBM PCjr, Tandy 1000, 1000 HX and 1000 SL/2, Amstrad PC1512, PC1640, PC2086, PC3086 and PPC512/640, Sinclair PC200, Olivetti M24, Toshiba T1000 and T1200, Amstrad PC5086.
- AT boards: IBM AT, IBM XT Model 286, Compaq Portable II, Bull Micral 45, Tulip AT Compact, Epson PC AX, AX2e and AX3, AMI 286 clone and DTK 386SX clone (C&T NEAT), Award 286 clone, Goldstar GDC-212M, GW-286CT GEAR, Hyundai Super-286TR, Samsung SPC-4200P and SPC-4216P, KMX-C-02 (C&T SCAT), Trigem 286M and AMI 386SX clone (Headland), AMI 386DX clone and MR 386DX clone (OPTi 495), AMI 486 clone and AMI WinBIOS 486 (ALi 1429), Award SiS 496/497, Intel Premiere/PCI and Packard Bell PB520R (430LX), Intel Advanced/EV and Advanced/ZP, Itautec Infoway Multimidia and Packard Bell PB570 (430FX), ASUS P/I-P55TVP4 (430VX), ASUS P/I-P55T2P4 (430HX), Epox P55-VA and Shuttle HOT-557 (430VX), Intel VS440FX (440FX), Gigabyte GA-686BX (440BX), FIC VA-503+ (VIA MVP3), Toshiba T3100e, Commodore PC 30, Dell System 200, Compaq Deskpro 386, ECS 386/32 and Samsung SPC-6000A (C&T CS8230), Acermate 386SX/25N, Elonex PC-425X (Symphony SL82C460), Packard Bell Legend 300SX (ACC 2036), Amstrad MegaPC (WD76C10), Commodore SL386SX-25 and Samsung SPC-6033P (VLSI SCAMP), IBM PS/1 models 2011, 2121 and 2133 (with their audio card), IBM PS/2 Model 30-286, IBM PS/2 Model 70 (type 3 and type 4, MCA), Packard Bell PB410A (ACC 2168, with its Headland HT216-32).
- Graphics cards: MDA, Hercules, CGA (composite too), EGA, VGA, Tseng ET4000AX, S3 Vision864 (Paradise Bahamas 64), Trio32 and Trio64 (Phoenix, Number Nine 9FX), ViRGE and ViRGE/DX, Cirrus Logic GD5428, GD5429, GD5430 and GD5434 (also the PB570's and the PB520R's), Trident TVGA8900D, TVGA9000B, TGUI9400CXi and TGUI9440, ATI EGA Wonder 800+, VGA Edge-16 (ATI-18800), VGA Charger (ATI-28800), Graphics Pro Turbo (Mach64 GX), Video Xpression (Mach64 VT2), Oak OTI-067 (also the Acermate's and the AMA-932J's), Matrox Millennium and Mystique, Voodoo Banshee (also the Creative 3D Blaster Banshee) and Voodoo 3 2000 and 3000, Tseng ET4000/w32p, the Korean Trigem and Kasan ET4000AX and ATI VGA cards, AVGA2 (GD5402), IBM 1MB SVGA Adapter/A (GD5428), Oak OTI-037, Paradise PVGA1A (Olivetti GO481), Plantronics ColorPlus, Compaq CGA, Quadram Quadcolor I and II, Genius VHR, Hercules InColor, Sigma Color 400, Wyse 700, Yamaha V6355D; not the Professional Graphics Controller and the ImageManager 1024 (their drawing processor runs on a thread a state cannot catch between commands).
- Sound: none, an AdLib, an AdLib Gold, a Sound Blaster from the 1.0 to the AWE32 (its sample RAM included), a Windows Sound System, an Aztech Sound Galaxy Pro 16 AB or Nova 16 Extra, an Ensoniq AudioPCI or Sound Blaster PCI 128, a Gravis UltraSound, a Mindscape Music Board, a Game Blaster, an SSI-2001 (its SID's registers, oscillators and envelopes; not its filter's internal state) and a Pro Audio Spectrum 16, and on MCA the AdLib, Sound Blaster MCV and Sound Blaster Pro MCV.
- 3dfx Voodoo: Voodoo Graphics, Obsidian SB50 and Voodoo 2, one card or two with SLI.
- Disks: floppy drives; hard disks, CD-ROM and ZIP drives on any of the hard disk controllers (IDE, the board's or XTIDE; MFM: the AT Fixed Disk Adapter, the Xebec and the DTC 5150X; ESDI: the IBM ESDI controller and the WD1007V-SE1; SCSI: the Adaptec AHA-1542C, the BusLogic BT-545S, the IBM SCSI Adapter, the Longshine LCS-6821N, the Rancho RT1000B and the Trantor T130B).
- A serial Microsoft or a PS/2 mouse.
- Network: the NE2000 and the RTL8029AS, their registers and packet memory; the host side's connections are not in a state, so after a load the guest sees them dropped.

A state holds the machine's whole RAM and video memory, so with much memory states are large. It is made for the machine and the configuration it was saved on: one of another model, memory size, CPU or card is refused. Disk images are not in it, they stay as they are on disk; a state loaded after the guest wrote to a disk may not match what is on it.

## License

GPL-2.0, see [COPYING](COPYING).
