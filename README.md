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
- `pcem/nvr/`: the machines' CMOS settings.
- `pcem/pcem.cfg`: PCem's global settings.

## Content

- **A PCem machine configuration (`.cfg`)**, made with standalone PCem: that machine, with its disks, drives, cards and memory. The core options do not change it.
- **A floppy image** (`.img`, `.ima`, `.vfd`, `.flp`, `.fdi`, …): a machine from the core options, with the image in drive A:.
- **No content** (Load Core, Start Core): a machine from the core options. Without a disk it boots to its BIOS.

## Core options

- **Model**: the machine, from those whose ROMs are present.
- **Graphics Card**: for a model without its own graphics.
- **Sound Card**, **Memory**, **CPU Recompiler**.

They make the machine when the content is not a `.cfg`. A change takes effect at Restart, which writes the configuration again and builds the machine anew, as standalone PCem does when its settings change.

## Input

- Keyboard: the frontend's keyboard, as PC scan codes.
- Mouse: the frontend's mouse, as the mouse the configuration names (a serial Microsoft mouse by default).
- Joysticks: the first two gamepads, left stick or D-pad and buttons B, A, Y, X.

## Not supported yet

Save states, networking, MIDI out, host CD-ROM drives (CD images through a `.cfg` work), and changing disks while running.

## License

GPL-2.0, see [COPYING](COPYING).
