# RESEARCH: The Need for Speed: Special Edition (PC, 1996)

Dossier, 2026-12-06. Measured facts are marked as such; everything from the web says where it came from.

## Identity and disc facts (measured)

| | |
|---|---|
| Disc image | ISO, 1 data track MODE1/2048, no CD audio, 1,666 entries (not checked against Redump) |
| DOS build | `NFS_DOS.EXE` 1,254,591 B: MZ stub + LE (DOS/4GW), Watcom C/C++32 1995. 4 objects: code 0x10000 (0xaa9fd B), 16-bit code 0xc0000 (0x3c B), data 0xd0000 (0x18 B), data 0xe0000 (0x89a10 B incl. stack). Entry 0x94444. 27,304 32-bit offset fixups + 4 16:32 pointer fixups |
| Windows build | `NFS_WIN.EXE` 1,069,056 B, PE32 i386, Watcom (linker 2.18), timestamp 1996-06-17, `.reloc` present. Imports: DirectDraw (2D only), DirectSound, WinMM joystick/timer/waveOut, `iforce.dll` (force feedback), WSOCK32/DPLAY, serial. No Direct3D, no DirectInput |
| Builds side by side | 35 % of the DOS code's 16-byte windows occur byte for byte in the Windows code (addresses differ): one code base, two builds |
| A downloaded "unpacked" copy | `NFS.EXE` = `NFS_DOS.EXE` with 6 bytes changed: another build of the DOS executable. The rest of its folder is the disc's `FRONTEND/`, `GAMEDATA/`, `SIMDATA/` plus `CONFIG/NFS_n.CFG` sound presets |
| Input (disc README) | keyboard, mouse, Thrustmaster T1, CH pedals, Gravis GamePad, any analog joystick |

## References (searches run 2026-12-06)

| # | Search | Result |
|---|---|---|
| 1 | This game: recomp/decomp/port | Spirited Drive (github.com/BytesNRust/spirited-drive, GPL-3.0): clean-room C rewrite of NFS SE for macOS/Windows/Linux, reads tables from `NFS_WIN.EXE`. A rewrite, not the original code: reference only. No decomp or Ghidra project of the executables found. OpenNFS (MIT) has NFS1 at 0 %. OpenNFS1 (C# remake, track notes) |
| 2 | Same game elsewhere | PS1 version: `nfs-classics-ps1-recompile` (EA ORIGAMI engine, kit `engines/ea-origami-nfs1.md`); 3DO original. No 3dfx/Rendition build of NFS1 found |
| 3 | Same engine / toolchain | motor-dev/nfs-recompiled (no licence; recompiles NFS2 SE and NFS3 Win32): design reference only |
| 4 | Symbols, formats | No symbols or prototypes found. Formats: Auroux "Unofficial NFS file format specifications" (1995-96), LibOpenNFS |
| 5 | Platform tooling | sp00nznet/pcrecomp (MIT; x86 lifters, LE/PE loaders, Win32 HLE), M-HT/SR (x86 to asm/LLVM), DOSBox Staging (GPL-2.0-or-later, hardware behaviour), Wine (LGPL, Win32 behaviour): ideas and references only, no code taken |

## Engine evidence

Watcom runtime strings; EA tool strings shared with the PS1 build (`loadfile - REQUIRED CRC NOT FOUND`, `locateshape`,
`findmemblock`, `delstream`); same data formats (QFS/FSH, TRI, BNK). Same EA Canada code family as PS1 NFS1 (unverified
in detail).

## Decision (owner, 2026-12-06)

- Own platform: our own x86 lifter (`recomp/`) and DOS/Windows runtime (`runtime/`); other projects are references only.
- Support the copies players have: disc images and unpacked/patched folders. The installer recompiles the player's own
  executable; a build is accepted when its layout matches a known one (patched bytes are lifted as they are).
- NFS1 target: the **DOS build** (`NFS_DOS.EXE` / an unpacked `NFS.EXE`), present in both kinds of copy. The Windows
  build (disc only) may follow on the same lifter.
- Gameplay unchanged: no physics changes; the race code is integer/fixed point (x87 is 90 of 219,235 instructions).
- No disc patching: the runtime serves the game's files from the imported folder.
- Gamepad: SDL3 gamepad presented as the game's analog joystick (port 0x201) with a shipped calibration.
