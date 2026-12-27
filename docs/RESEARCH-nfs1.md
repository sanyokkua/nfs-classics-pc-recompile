# RESEARCH: The Need for Speed: Special Edition (PC, 1996)

Facts gathered before the port, and the choice of build. Measured facts are marked as such; everything from the web says where it came from. How the port works today: [the log](PORTING-nfs1.md).

## Identity and disc facts (measured)

| | |
|---|---|
| Disc image | ISO, 1 data track MODE1/2048, no CD audio, 1,666 entries (not checked against Redump) |
| Windows build | `NFS_WIN.EXE` 1,069,056 B, PE32 i386, Watcom (linker 2.18), timestamp 1996-06-17, `.reloc` present. Imports: DirectDraw (2D only), DirectSound, WinMM joystick/timer/waveOut, `iforce.dll` (force feedback), WSOCK32/DPLAY, serial. No Direct3D, no DirectInput |
| DOS build | `NFS_DOS.EXE` 1,254,591 B: MZ stub + LE (DOS/4GW), Watcom C/C++32 1995. 4 objects: code 0x10000 (0xaa9fd B), 16-bit code 0xc0000 (0x3c B), data 0xd0000 (0x18 B), data 0xe0000 (0x89a10 B incl. stack). Entry 0x94444. 27,304 32-bit offset fixups + 4 16:32 pointer fixups |
| Builds side by side | 35 % of the DOS code's 16-byte windows occur byte for byte in the Windows code (addresses differ): one code base, two builds |
| Input (disc README) | keyboard, mouse, Thrustmaster T1, CH pedals, Gravis GamePad, any analog joystick |

## The DOS build (not ported)

The lifter's LE loader reads it. Measured on `NFS_DOS.EXE`: 3,126 functions, 219,235 instructions, 110 jump tables (1,708 targets). The race code is integer and fixed point (x87 is 90 instructions, 0.04 %). It does its own hardware work: `in` 239, `out` 323, `int` 116, `cli` 82, `iretd` 20 (interrupt handlers), `rep movs/stos` 172.

A DOS runtime would need: DOS file I/O (`int 21` AH 3C-43, 4E/4F), memory (48/49/4A), vectors (25/35), date and time (2A/2C), DPMI (`int 31`), VESA mode set and 64 KB bank switching (`int 10` 4F02/4F05), text and VGA BIOS calls, mouse (`int 33`), and ports: PIT 40/43, PIC 20/21/A0/A1, keyboard 60/61/64, VGA 3C4/3C7-3C9/3CE/3D4, DMA, Sound Blaster, game port 201.

## References (web search)

| # | Search | Result |
|---|---|---|
| 1 | This game: recomp/decomp/port | Spirited Drive (github.com/BytesNRust/spirited-drive, GPL-3.0): clean-room C rewrite of NFS SE for macOS/Windows/Linux, reads tables from `NFS_WIN.EXE`. A rewrite, not the original code: reference only. No decomp or Ghidra project of the executables found. OpenNFS (MIT) has NFS1 at 0 %. OpenNFS1 (C# remake, track notes) |
| 2 | Same game elsewhere | PS1 version: `nfs-classics-ps1-recompile` (EA ORIGAMI engine, kit `engines/ea-origami-nfs1.md`); 3DO original. No 3dfx/Rendition build of NFS1 found |
| 3 | Same engine / toolchain | motor-dev/nfs-recompiled (no licence; recompiles NFS2 SE and NFS3 Win32): design reference only |
| 4 | Symbols, formats | No symbols or prototypes found. Formats: Auroux "Unofficial NFS file format specifications" (1995-96), LibOpenNFS |
| 5 | Platform tooling | sp00nznet/pcrecomp (MIT; x86 lifters, LE/PE loaders, Win32 HLE), M-HT/SR (x86 to asm/LLVM), DOSBox Staging (GPL-2.0-or-later, hardware behaviour), Wine (LGPL, Win32 behaviour): ideas and references only, no code taken |

## Engine evidence

Watcom runtime strings; EA tool strings shared with the PS1 build (`loadfile - REQUIRED CRC NOT FOUND`, `locateshape`, `findmemblock`, `delstream`); same data formats (QFS/FSH, TRI, BNK). Same EA Canada code family as PS1 NFS1 (unverified in detail).

## Choices

- Own platform: our own x86 lifter and Windows runtime, now the porting kit's shared code; other projects are references only.
- The port is built from the Windows build. The DOS build needs its own hardware runtime and is refused by the installer.
- Players use their own disc image or game folder. The installer recompiles their executable; a build is accepted when its SHA-1 is known.
- Gameplay unchanged: no physics changes.
- No disc patching: the runtime serves the game's files from the imported folder.
- Gamepad: an SDL3 gamepad presented as the game's joystick, with a calibration the port writes.
