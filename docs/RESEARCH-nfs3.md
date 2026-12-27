# RESEARCH: Need for Speed III: Hot Pursuit (PC, 1998)

Facts about the original program, its files and formats (method: the porting kit's
[`docs/preparation.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/preparation.md)). What the port does with them:
[PORTING-nfs3.md](PORTING-nfs3.md). Measured facts are marked as such; unverified items say so. No game bytes here: names, sizes,
hashes, addresses only.

## 1. Identity (measured)

### Disc image

| | |
|---|---|
| Image | one ISO9660 data track, 484,501,504 B (946,292 sectors of 512), 1,367 entries. SHA-1 `5370bb9e0d671fd97cacd008c6ff5ffdcfd28bac`. Volume label `07_06_2022`: a rebuilt image, not a Redump dump (not cross-checked) |
| Edition | root binaries dated 1998-08/09; `FEDATA`, `GAMEDATA`, `MANUAL` (PDF) and Acrobat 4 (1999) dated 1999-11: a 1999 re-release pressing with the 1998 game build (which one, unverified) |
| Build strings | `Aug 27 1998`, `Sep 03 1998`, `Copyright (C) 1998 Electronic Arts Inc.`, `Build: %s %s %s E.A. Seattle` |
| Layout | root: game binaries; `FEDATA/` (front end), `GAMEDATA/` (race), `SETUP/` (InstallShield, 3DSETUP, 3Dfx Glide 2 driver installer), `REDIST/DIRECTX5/`, `UTILITY/`, `AUTORUN/`, `MANUAL/` |

A `.bin/.cue` sometimes filed as "NFS III" is the PlayStation disc (`SLUS_006.20`), not this game.

### Executables and DLLs on the disc

All EA binaries: Watcom C/C++32 (linker 2.18, sections `AUTO`/`DGROUP`/`.bss`, `.reloc` present, no Rich header).

| File | Size | SHA-1 | PE | Imports (count) | Exports |
|---|---|---|---|---|---|
| `NFS3.EXE` | 1,589,248 | `87872783b8d09a27ae5a1b2a7de4f69b7fbb4a39` | EXE, base 0x400000, entry 0x4f7fa0, ts 1998-09-03, subsystem GUI, OS 1.0 | kernel32 113, user32 50, wsock32 25 (by ordinal), winmm 5, advapi32 4, version 3, ddraw 2 (`DirectDrawCreate`, `DirectDrawEnumerateA`), gdi32 2, ole32 1 (`CoCreateGuid`), shell32 1, dinput 1 (`DirectInputCreateA`): 207 | - |
| `D3DA.DLL` | 98,641 | `5ea83548f099d8850c7049743ec4da818caa89fb` | DLL, base 0x60000000, ts 1998-08-10 | kernel32 56, user32 9, ddraw 2: 67 | 34 `_THRASH_*` |
| `SOFTTRIA.DLL` | 304,482 | `cabff72e9074b594f15c85383141e9b44b47b69f` | DLL, ts 1998-08-26 | kernel32 58, user32 7, ddraw 2: 67 | 34 `_THRASH_*` |
| `VOODOOA.DLL` | 93,858 | `89800f7c5ff685485b201e985cdf9ede83cdc16f` | DLL, ts 1998-08-10 | kernel32 56, user32 4, ddraw 1: 61; loads `glide2x.dll` at run time | 34 `_THRASH_*` |
| `VOODOO2A.DLL` | 93,382 | `a746041bc486f50c44f7326feb5a9391143ab874` | DLL, ts 1998-07-31 | as VOODOOA | 34 `_THRASH_*` |
| `EACSND.DLL` | 42,496 | `78c229d8eeb481c6dc5ba8bc0c3afa6f39ddb1ab` | DLL, ts 1998-08-04, no DllMain entry | kernel32 46, user32 1, dsound 1 (`DirectSoundCreate`): 48 | 16 `_iSNDdirect*` (incl. `create3dbuf`, `play3d`, `pos3d`, `record*`) |
| `AUTORUN.EXE` | 28,672 | `cf721f6c2240702cdca28fcf2d3578518a7a8767` | Watcom launcher | kernel32 49, user32 5 | - |
| `AR2.EXE` | 131,072 | `6f97af395fd05b56ce7754a5fafcf1cd912141b7` | MSVC (linker 5.0), autorun menu | 172 | - |
| `EAUNINST.DLL` | 35,328 | `8e93b9f6f6f1c77123bd5143d510a66c000ea8c4` | MSVC (linker 5.10) | kernel32 55 | 2 |
| `SETUP/3DSETUP/D3DA.DLL` | 92,514 | `61b846c6b7dc1f520fded55212a21c8a33a3d1c5` | older thrash D3D driver (ts 1998-04-03) of the 3D Device Setup tool | 67 | 34 `_THRASH_*` |
| `SETUP/3DSETUP/D3DTEST.DLL`, `3DSETUP.EXE`, `3DSETUPM.EXE`, `3DDATA.EXE` | | | 3D Device Setup (chooses the renderer) | | |

No `dplay.dll` import (network play is Winsock direct, plus IPX/serial/modem code: `win\ipx.c`, `win\comm.c`, TAPI strings). No
`dsound.dll` import in the game itself: all DirectSound goes through `EACSND.DLL`.

**Debug info in the renderer DLLs (measured).** `D3DA.DLL`, `SOFTTRIA.DLL`, `VOODOOA.DLL` and `VOODOO2A.DLL` carry 23-28 KB of
Watcom debug info appended after the image (a `TIS` trailer; inside, an ELF32 container with DWARF 2
`.debug_info`/`.debug_abbrev`/`.debug_aranges`). It names the global functions and variables (for example `D3D_createdevice_`,
`SOFTTRI_setrasterizer_`, `VOODOO2_opendll_`) and source files (`C:\3rash\cmn\stub.c`, `C:\nfs3\sdon\softtri\*.c`).
`llvm-dwarfdump` does not parse Watcom's abbreviations. `NFS3.EXE` has none.

### How the renderer is chosen (from strings and the installer)

- The game is written against **THRASH**, EA's renderer interface (`3rash\inithal.c`, `3rash\initgrf.c`). A renderer is a DLL
  exporting 34 stdcall functions `_THRASH_about@0` ... `_THRASH_writerect@20` (init, setvideomode,
  window/lock/unlock/flush/pageflip, talloc/tupdate/treset/settexture, setstate, draw point/line/tri/quad and their
  strip/fan/mesh forms, clip, read/writerect, sync, idle, restore, about, is, selectdisplay). The game loads it with
  `LoadLibraryA` and resolves the names with `GetProcAddress`. Interface version check:
  `THRASH_opendll - DRIVER VERSION MISMATCH. LIBRARY WANTS 104`.
- Driver table in the exe: `nulla.dll`, `softtria.dll`, `softlina.dll`, `voodooa.dll`, `voodoo2a.dll`, `ragea.dll`, `d3da.dll`,
  `powervra.dll` (only softtri, voodoo, voodoo2 and d3d ship on this disc). Command-line overrides: `-softtri -softlin -voodoo
  -voodoo2 -ragepro -d3d (-D3D0, -D3D1 ...) -pvr -pvr2 -verite -verite2`.
- Default: registry `HKLM\SOFTWARE\Electronic Arts\Need For Speed III`, values `Thrash Driver`, `D3D Device`,
  `3D Device Description`, written by "3D Device Setup" (`SETUP/3DSETUP/3DDATA.DAT` maps cards to voodoo/voodoo2/d3d).
- Other debug switches: `-nomovie`, `-window` ("Run in a window (DEBUG)"), `-modes`, `-fpuerrors`, `-EnableFKey`,
  `-CreateConsole`, `-ScreenCapture`, `-caredit`, `-aituner`, `-lotsomem` and more.

### DirectX level

DirectX 5 (`The Microsoft DirectX 5 drivers must be installed`; `REDIST/DIRECTX5`). DirectDraw (front end 2D and the software
renderer's surfaces), Direct3D Immediate Mode through `D3DA.DLL` only, Glide 2 through `VOODOO*A.DLL` only, DirectSound (incl. 3D
buffers, which interfaces unverified) through `EACSND.DLL`, DirectInput 5 (keyboard, joysticks, force feedback: SideWinder FF
wheel strings, README "FORCE FEEDBACK SUPPORT"). No DirectPlay.

### A copy with VEG's Modern Patch (read and hashed only)

The disc's `FEDATA`/`GAMEDATA` with **VEG's NFS3 Modern Patch v1.5.3** applied (exe string `Modern Patch v1.5.3 [2016/05/03]`,
`nfs3.ini`); the patch's own page lists v1.6.1 (2016-10-28) as the last release.

| File | Size | SHA-1 | What |
|---|---|---|---|
| `nfs3.exe` | 1,696,768 | `93d46b5561d30ff74243facd5a2a608dc7f3e7d9` | VEG's build of the disc exe (Watcom 2.18, ts 2016-05-03, sections renamed `.code/.data`, manifest in a larger `.rsrc`) |
| `eacsnd.dll` | 44,032 | `49dfa7157cd829cc175691bb9a4bad6fa910ae4a` | disc DLL re-linked (same exports) |
| `drivers/dx5/dx5a.dll` | 72,704 | `846e80c4e64c93dca9c930e87f175926199c1563` | patched disc `d3da.dll` |
| `drivers/dx6/dx6a.dll` | 94,208 | `0940a4a4adbd6d77904a22a1ff6e64803f5364f3` | MSVC 6 thrash driver (internal name `dx6z.dll`, 37 exports, string dated 1999-01) |
| `drivers/dx7/dx7a.dll` | 110,592 | `201f751a165dfdc48d556cfcef48329c08efe0f2` | MSVC 6 thrash driver (`dx7z.dll`, 45 exports incl. `createwindow`, `drawsprite`, `tfree`, `getstate`; dated 2001-01) |
| `drivers/dx8/dx8a.dll` | 135,168 | `bce67ab138df59c4a2444eaf8bb0b557949835b5` | MSVC 6 thrash driver on `d3d8.dll` (`dx8z.dll`, 47 exports; dated 2001-08; contains IJG libjpeg) |
| `drivers/softtri/softtria.dll` | 277,504 | `f050926eda630f3b62f4d58be55b964eb2a47a21` | patched disc softtri |
| `drivers/{glide3x,nglide,dgvoodoo}/voodoo2a.dll` | 69,120 | `dd100a327329ab9c7b8dd33ab3e3a1fdd9b1a62f` | patched disc voodoo2 driver, no ddraw import |
| `drivers/nglide/glide3x.dll` | 1,425,408 | `70e17c1386ecf4e3007a865425485de107829b48` | nGlide (third-party Glide wrapper on D3D9) |
| `drivers/dgvoodoo/glide3x.dll`, `dgvoodooconf.exe` | 83,456 / 95,744 | `fb4db60563f7f5f1d4e7a0cf39ec774650356a0c` / `b48603b852abcf861ed41dac9725ea9aaa1d72a8` | dgVoodoo (MPRESS-packed) |

- The dx6/dx7/dx8 drivers look like EA's later thrash drivers (from later EA titles, which ones unverified); dx7/dx8 export a
  newer, larger thrash interface.
- Each `drivers/<name>/thrash.ini` names the DLL (`File=`), its `Type=` (`voodoo`, `d3d`, `software`) and options (`FogSupport`,
  `DirectDrawLagFix`, `[ENV]` Glide variables). `nfs3.ini`: `ThrashDriver=nglide`, `Language`, `NoMovies`, `Hide16bitModes`,
  `AllowHugeTextures`, `OwnHeapLimitMb`, `SingleProcAffinity`, screenshot options.
- Data: 784 files identical to the disc; 63 differ (53 `FEDATA/MENUS/*.mnu`, 6 `FEDATA/TEXT/text.*`, 2 player `.spc`,
  `GAMEDATA/DASHHUD/hud98.fsh`, plus exe and eacsnd); extra car folders `456G`, `JXKR`, `LSTM`, `SR42` and car files in `WALM`,
  `CORV` (appear to be EA's downloadable bonus cars; unverified); `fedata/config/config.dat` (a player's settings). Missing
  against the disc: non-English speech VIVs, some ambience banks, `SHOW8`/`SRV2` music, `DASHHUD/*.pos`, a few front-end
  pictures, `PLATCFG.DAT`, and everything outside `FEDATA`/`GAMEDATA`.

## 2. Install files

- The game runs installed, not from the CD (`To play Need For Speed III you must first install it on your computer.`). The
  InstallShield script writes `install.win` (string in `SETUP.INS` and the exe), a path table, and the registry key above. Its
  layout is in the comment in `games/nfs3/nfs3.c`.
- The race and front-end data are read from the CD in a normal install: movies `FEDATA/MOVIES/*.MAD`, music
  `GAMEDATA/AUDIO/PC/*.MUS`, tracks and cars. The port uses one folder as the install folder and as drive `D:` (a CD-ROM).

## 3. Engine evidence and formats

- Source paths: `c:\nfs3\game\common\{bworld,mrc,packet}.c`, `c:\nfs3\frontend\common\feWint.c`, EA library `cmn\*.c` (loadfile,
  locatbig, locatshp, unpack, sound `s*.c`, `cdstream.c`) and `win\*.c` (ddraw, key, lowtimer, file, ipx, comm, cpuspeed,
  movdfl). The same EA Seattle NFS II code base as the PS1 NFS3 (kit
  [`docs/engines/ea-seattle-nfs2.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/engines/ea-seattle-nfs2.md),
  [`docs/games/nfs3-ps1.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/games/nfs3-ps1.md)), not NFS SE's code. Car
  physics constants are text fields (`mass [kg]`, `torque curve (size 41) in 256rpm increments`, `gear shift delay (ticks)`).
- **Floating point everywhere** (measured): 406,922 instructions, 188 jump tables, **35,488 x87 instructions (8.7 %)**, unlike
  NFS SE (0.04 %). Also MMX (`movq` 298, `pmaddwd`, `punpck*`, `emms` 8), `rdtsc` 6, `cpuid` 1, `cmovnp` 2, `in`/`out` 15/9
  (port I/O in a Win32 exe: likely dead or CPU-speed code, unverified). Renderer DLLs: 240-290 functions, 10-11 k instructions
  each.
- x87 precision: the port computes in double precision. Races run and the simulation is the same at every setting; no 80-bit
  option was needed.
- Formats (magic bytes measured): `.QFS` (RefPack-compressed FSH, `10 FB`), `.FSH` (`SHPI`), `.VIV` (`BIGF`), `.BNK` (`BNKl`),
  music `.MUS` (`SCHl` EA stream, with `.MAP` "pathfinder" maps and `.LIN`), movies `.MAD` (`MADk`, EA MAD video), tracks per
  `TRKnnn/`: `TRnn.FRD` (geometry), `.COL` (`COLL`), `.CCM`, `.HRZ` (text), `.CAN` (cameras), `SIMHTS.DAT`, `SPEEDS*.BIN`,
  `SKY.FSH`; cars `CAR.VIV` (+ `.BNK` engine sounds); `RENDER/PC/*.FCE` (cop and cone models), `.MNU` front-end scripts,
  `FEDATA/TEXT/TEXT.*` languages. Movies and music are decoded by the game's own code.
- Timing: `win\lowtimer.c` drives a WinMM multimedia timer (`timeSetEvent`; `inittimer - BAD TIMER FREQUENCY`); the sound library
  requires it (`SNDinit - EAC TIMER MUST BE INITIALIZED`). The race's clocks: [PORTING-nfs3.md](PORTING-nfs3.md#how-a-race-runs).

## 4. Other projects (ideas and facts only; no code taken)

| Project | What it is |
|---|---|
| motor-dev/nfs-recompiled (BSD-3-Clause) | static recompilation of NFS II SE and NFS3 to C++, SDL2 + OpenGL; needs 80-bit x87 for software-renderer glitches |
| Buyukcaglar/NFS3 (MIT) | static recompiler, needs the Modern Patch 1.6.1 exe, native thrash renderer, widescreen, LAN; lists supported discs |
| melroy89/nfs3-re (Apache-2.0) | Ghidra project of the Modern Patch 1.6.1 exe, 4,046 functions named; most addresses equal the disc exe's (verify each) |
| OpenNFS / LibOpenNFS (MIT), TheXDS/Vivianne (MIT) | track, car and file formats |
| FFmpeg (LGPL) | behaviour reference for EA MAD and SCHl |
| VEG's Modern Patch | widescreen 5:4-16:9 with HUD adaption, high resolutions, ini instead of registry, multi-core, DX6/7/8 drivers, fog and light beams, Alt+Tab, 2048 px textures; no licence stated; its page lists no frame-rate change |
| SilentPatchNFS90s (MIT, CookiePLMonster) | single-core affinity for NFS3 threads, mouse and DirectInput polling fixes: the game's threads are not safe on several cores (the port runs one guest thread at a time) |
