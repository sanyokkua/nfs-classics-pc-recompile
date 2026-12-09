# RESEARCH: Need for Speed III: Hot Pursuit (PC, 1998)

Dossier, 2026-12-06 (phase 0 and 1; method: the porting kit's [`docs/preparation.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/preparation.md) §1-§5). Measured facts are marked as such;
everything from the web says where it came from. Unverified items say so. No game bytes here: names, sizes, hashes,
addresses only.

## 1. Identity (measured)

### Disc image

| | |
|---|---|
| Image | one ISO9660 data track, 484,501,504 B (946,292 sectors of 512), 1,367 entries. SHA-1 `5370bb9e0d671fd97cacd008c6ff5ffdcfd28bac`. Volume label `07_06_2022`: a rebuilt image, not a Redump dump (not cross-checked) |
| Edition | root binaries dated 1998-08/09; `FEDATA`, `GAMEDATA`, `MANUAL` (PDF) and Acrobat 4 (1999) dated 1999-11: a 1999 re-release pressing with the 1998 game build (which one, e.g. "Classics", unverified) |
| Build strings | `Aug 27 1998`, `Sep 03 1998`, `Copyright (C) 1998 Electronic Arts Inc.`, `Build: %s %s %s E.A. Seattle` |
| Layout | root: game binaries; `FEDATA/` (front end), `GAMEDATA/` (race), `SETUP/` (InstallShield, 3DSETUP, 3Dfx Glide 2 driver installer), `REDIST/DIRECTX5/`, `UTILITY/` (ThrustMaster ProPanel, `NONETMSG.BAT`), `AUTORUN/`, `MANUAL/` |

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
| `SETUP/3DSETUP/D3DA.DLL` | 92,514 | `61b846c6b7dc1f520fded55212a21c8a33a3d1c5` | older thrash D3D driver (ts 1998-04-03) used by the 3D Device Setup tool | 67 | 34 `_THRASH_*` |
| `SETUP/3DSETUP/D3DTEST.DLL`, `3DSETUP.EXE`, `3DSETUPM.EXE`, `3DDATA.EXE` | | | 3D Device Setup (chooses the renderer) | | |

No `dplay.dll` import (network play is Winsock direct, plus IPX/serial/modem code: `win\ipx.c`, `win\comm.c`, TAPI
strings). No `dsound.dll` import in the game itself: all DirectSound goes through `EACSND.DLL`.

**Debug info in the renderer DLLs (measured).** `D3DA.DLL`, `SOFTTRIA.DLL`, `VOODOOA.DLL` and `VOODOO2A.DLL` carry
23-28 KB of Watcom debug info appended after the image (a `TIS` trailer; inside, an ELF32 container with DWARF 2
`.debug_info`/`.debug_abbrev`/`.debug_aranges`). It names the global functions and variables (for example
`D3D_createdevice_`, `D3D_renderindexedtris_`, `SOFTTRI_setrasterizer_`, `VOODOO2_opendll_`) and source files
(`C:\3rash\cmn\stub.c`, `C:\nfs3\sdon\softtri\*.c`). `llvm-dwarfdump` does not parse Watcom's abbreviations; a small
own reader is needed to get addresses. `NFS3.EXE` has none.

### How the renderer is chosen (measured from strings and the installer)

- The game is written against **THRASH**, EA's renderer interface (`3rash\inithal.c`, `3rash\initgrf.c`). A renderer
  is a DLL exporting 34 stdcall functions `_THRASH_about@0` ... `_THRASH_writerect@20` (init, setvideomode,
  window/lock/unlock/flush/pageflip, talloc/tupdate/treset/settexture, setstate, draw point/line/tri/quad and their
  strip/fan/mesh forms, clip, read/writerect, sync, idle, restore, about, is, selectdisplay). The game loads it with
  `LoadLibraryA` and resolves the names with `GetProcAddress` (the names are strings in `NFS3.EXE`). Interface version
  check: `THRASH_opendll - DRIVER VERSION MISMATCH. LIBRARY WANTS 104`.
- Driver table in the exe: `nulla.dll`, `softtria.dll`, `softlina.dll`, `voodooa.dll`, `voodoo2a.dll`, `ragea.dll`,
  `d3da.dll`, `powervra.dll` (only softtri, voodoo, voodoo2 and d3d ship on this disc). Command-line overrides:
  `-softtri -softlin -voodoo -voodoo2 -ragepro -d3d (-D3D0, -D3D1 ...) -pvr -pvr2 -verite -verite2`.
- Default: registry `HKLM\SOFTWARE\Electronic Arts\Need For Speed III`, values `Thrash Driver`, `D3D Device`,
  `3D Device Description`, written by "3D Device Setup" (`SETUP/3DSETUP/3DDATA.DAT` maps cards to voodoo/voodoo2/d3d).
- Other debug switches in the exe: `-nomovie`, `-window` ("Run in a window (DEBUG)"), `-modes`, `-fpuerrors`,
  `-EnableFKey`, `-CreateConsole`, `-ScreenCapture`, `-caredit`, `-aituner`, `-lotsomem` and more.

### DirectX level

DirectX 5 (`The Microsoft DirectX 5 drivers must be installed`; `REDIST/DIRECTX5`). DirectDraw (front end 2D and the
software renderer's surfaces), Direct3D Immediate Mode through `D3DA.DLL` only, Glide 2 through `VOODOO*A.DLL` only,
DirectSound (incl. 3D buffers, unverified which interfaces) through `EACSND.DLL`, DirectInput 5 (keyboard,
joysticks, force feedback: SideWinder FF wheel strings, README "FORCE FEEDBACK SUPPORT"). No DirectPlay.

### The "unpacked" third-party copy (untrusted; read and hashed only)

It is the disc's `FEDATA`/`GAMEDATA` with **VEG's NFS3 Modern Patch v1.5.3** applied (exe string
`Modern Patch v1.5.3 [2016/05/03]`, `nfs3.ini`); the patch's own page lists v1.6.1 (2016-10-28) as the last release.

| File | Size | SHA-1 | What |
|---|---|---|---|
| `nfs3.exe` | 1,696,768 | `93d46b5561d30ff74243facd5a2a608dc7f3e7d9` | the disc exe, patched and relinked (Watcom 2.18, ts 2016-05-03, sections renamed `.code/.data`, manifest in a larger `.rsrc`) |
| `eacsnd.dll` | 44,032 | `49dfa7157cd829cc175691bb9a4bad6fa910ae4a` | disc DLL re-linked (same exports) |
| `drivers/dx5/dx5a.dll` | 72,704 | `846e80c4e64c93dca9c930e87f175926199c1563` | patched disc `d3da.dll` |
| `drivers/dx6/dx6a.dll` | 94,208 | `0940a4a4adbd6d77904a22a1ff6e64803f5364f3` | MSVC 6 thrash driver (internal name `dx6z.dll`, 37 exports, string dated 1999-01) |
| `drivers/dx7/dx7a.dll` | 110,592 | `201f751a165dfdc48d556cfcef48329c08efe0f2` | MSVC 6 thrash driver (`dx7z.dll`, 45 exports incl. `createwindow`, `drawsprite`, `tfree`, `getstate`; dated 2001-01) |
| `drivers/dx8/dx8a.dll` | 135,168 | `bce67ab138df59c4a2444eaf8bb0b557949835b5` | MSVC 6 thrash driver on `d3d8.dll` (`dx8z.dll`, 47 exports; dated 2001-08; contains IJG libjpeg) |
| `drivers/softtri/softtria.dll` | 277,504 | `f050926eda630f3b62f4d58be55b964eb2a47a21` | patched disc softtri |
| `drivers/{glide3x,nglide,dgvoodoo}/voodoo2a.dll` | 69,120 | `dd100a327329ab9c7b8dd33ab3e3a1fdd9b1a62f` | patched disc voodoo2 driver, no ddraw import |
| `drivers/nglide/glide3x.dll` | 1,425,408 | `70e17c1386ecf4e3007a865425485de107829b48` | nGlide (third-party Glide wrapper on D3D9) |
| `drivers/dgvoodoo/glide3x.dll`, `dgvoodooconf.exe` | 83,456 / 95,744 | `fb4db60563f7f5f1d4e7a0cf39ec774650356a0c` / `b48603b852abcf861ed41dac9725ea9aaa1d72a8` | dgVoodoo (MPRESS-packed) |

- The dx6/dx7/dx8 drivers look like EA's later thrash drivers (from later EA titles, which ones unverified); the
  dx7/dx8 ones export a newer, larger thrash interface.
- Each `drivers/<name>/thrash.ini` names the DLL (`File=`), its `Type=` (`voodoo`, `d3d`, `software`) and options
  (`FogSupport`, `DirectDrawLagFix`, `[ENV]` Glide variables). `nfs3.ini`: `ThrashDriver=nglide`, `Language`,
  `NoMovies`, `Hide16bitModes`, `AllowHugeTextures`, `OwnHeapLimitMb`, `SingleProcAffinity`, screenshot options.
- Exe diff (images at their RVAs): 34,227 code bytes differ in 453 runs; 11,358 data bytes. Imports removed:
  `DirectDrawCreate`, `DirectDrawEnumerateA`, `GetDriveTypeA`, `GetVolumeInformationA`, `GetLogicalDrives`,
  `GetLogicalDriveStringsA`, `GetFileTime`, `CompareFileTime`, `GetVersionExA`, `_lopen/_lclose`, version.dll (3).
  Added: `GetPrivateProfile*` (ini), `Heap*`, resource functions, `timeGetTime`, `PlaySoundA`. So: no drive queries, no
  registry for the renderer, own heap. Code addresses are unchanged (same section layout), so most functions sit at
  the same address as on the disc.
- Data: 784 files identical to the disc; 63 differ (53 `FEDATA/MENUS/*.mnu`, 6 `FEDATA/TEXT/text.*`, 2 player `.spc`,
  `GAMEDATA/DASHHUD/hud98.fsh`, plus exe and eacsnd); extra car folders `456G`, `JXKR`, `LSTM`, `SR42` and car files in
  `WALM`, `CORV` (appear to be EA's downloadable bonus cars; unverified); `fedata/config/config.dat` (a player's
  settings). Missing vs the disc: non-English speech VIVs, some ambience banks, `SHOW8`/`SRV2` music, `DASHHUD/*.pos`,
  a few front-end pictures, `PLATCFG.DAT`, and everything outside `FEDATA`/`GAMEDATA`.
- No other build of the executable in this copy.

## 2. CD check

- No copy protection: normal Watcom sections, code entropy 6.6. (measured)
- Installed game, not run from CD: `To play Need For Speed III you must first install it on your computer.` The
  InstallShield script writes `install.win` (string in `SETUP.INS` and the exe) and the registry key above. Like
  NFS1's `paths.dat`, `install.win` is a path table; the motor-dev README (below) says paths starting with a drive
  letter point at the CD. Format: to be read from the code (unverified).
- CD check (measured at the call sites): `GetDriveTypeA` on a drive letter returns 1 only for `DRIVE_CDROM` (5);
  `GetVolumeInformationA` is called with no volume-name buffer (it reads file-system flags only, used for case
  handling), so no label check was seen there. Message: `you must have the game CD in the CD-ROM drive`. A file
  presence test on the CD path is likely (unverified). README: the disc must stay in the drive unless the "Remote"
  install was chosen.
- What the runtime serves "from the disc": `FEDATA/` and `GAMEDATA/` (movies `FEDATA/MOVIES/*.MAD`, music
  `GAMEDATA/AUDIO/PC/*.MUS`, tracks and cars are read from the CD in a normal install). Route as NFS1: one imported
  folder is both the install folder and drive `D:` (reported as a CD-ROM), `install.win` and the registry values
  written by our game setup. No exe patch needed (to be confirmed at boot).
- Buyukcaglar/NFS3 notes that the USA OEM "try before you buy" disc keeps its game files encrypted (not this disc).

## 3. Engine evidence and formats

- Source paths: `c:\nfs3\game\common\{bworld,mrc,packet}.c`, `c:\nfs3\frontend\common\feWint.c`, EA library
  `cmn\*.c` (loadfile, locatbig, locatshp, unpack, sound `s*.c`, `cdstream.c`) and `win\*.c` (ddraw, key, lowtimer,
  file, ipx, comm, cpuspeed, movdfl). The same EA Seattle NFS II code base as the PS1 NFS3 (kit
  [`docs/engines/ea-seattle-nfs2.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/engines/ea-seattle-nfs2.md), [`docs/games/nfs3-ps1.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/games/nfs3-ps1.md)), not NFS1's code. Car physics constants are text
  fields (`mass [kg]`, `torque curve (size 41) in 256rpm increments`, `gear shift delay (ticks)`).
- **Floating point everywhere** (measured, `recomp/x86scan.py`): 4,935 functions, 406,922 instructions, 188 jump
  tables; **35,488 x87 instructions (8.7 %)**, unlike NFS1 (0.04 %). Also MMX (`movq` 298, `pmaddwd`, `punpck*`,
  `emms` 8), `rdtsc` 6, `cpuid` 1, `cmovnp` 2, `in`/`out` 15/9 (port I/O in a Win32 exe: likely dead or CPU-speed
  code, unverified). Renderer DLLs: 240-290 functions, 10-11 k instructions each; EACSND 166 functions.
- Formats (magic bytes measured): `.QFS` (RefPack-compressed FSH, `10 FB`), `.FSH` (`SHPI`), `.VIV` (`BIGF`), `.BNK`
  (`BNKl`), music `.MUS` (`SCHl` EA stream, with `.MAP` "pathfinder" maps and `.LIN`), movies `.MAD` (`MADk`, EA
  MAD video), tracks per `TRKnnn/`: `TRnn.FRD` (geometry), `.COL` (`COLL`), `.CCM`, `.HRZ` (text), `.CAN` (cameras),
  `SIMHTS.DAT`, `SPEEDS*.BIN`, `SKY.FSH`; cars `CAR.VIV` (+ `.BNK` engine sounds); `RENDER/PC/*.FCE` (cop/cone models),
  `.MNU` front-end scripts, `FEDATA/TEXT/TEXT.*` languages. Format references: OpenNFS / LibOpenNFS (MIT), FFmpeg
  (EA MAD and SCHl demuxers/decoders; LGPL) as behaviour references.
- Timing: `win\lowtimer.c` drives a WinMM multimedia timer (`timeSetEvent`; `inittimer - BAD TIMER FREQUENCY`); the
  sound library requires it (`SNDinit - EAC TIMER MUST BE INITIALIZED`). Sim rate, render cap and the 60 fps route:
  unverified (to measure in phase 5, as on PS1 NFS3 where the sim runs at a fixed 64 Hz).
- Community patches as references: VEG's Modern Patch (widescreen 5:4-16:9 with HUD adaption, high resolutions, ini
  instead of registry, multi-core, DX6/7/8 drivers, fog and light beams, Alt+Tab, 2048 px textures; no licence stated;
  page lists no fps change). SilentPatchNFS90s (MIT, CookiePLMonster): single-core affinity for NFS3 threads, mouse
  polling and DirectInput polling fixes: hints that the game's threads are not safe on several cores.

## 4. The five phase-0 searches (2026-12-06, `gh api search/repositories`, web)

| # | Search | Result |
|---|---|---|
| 1 | This game: recomp/decomp/port | **motor-dev/nfs-recompiled** (BSD-3-Clause on 2026-12-06; the NFS1 dossier saw no licence earlier): static recompilation of NFS II SE and NFS3 Win32 to C++, SDL2 + OpenGL; it recompiles `nfs3.exe` **with** `softtria.dll`, `voodoo2a.dll`, `eacsnd.dll` and implements Glide 2 in OpenGL; option `WITH_PEDANTIC_FPU` (80-bit x87) "required for NFS3 software renderer glitches". **Buyukcaglar/NFS3** (MIT): own static recompiler, Modern Patch v1.6.1 exe required, native thrash renderer (`src/thrash`) on OpenGL 2.1/RSX/GXM, widescreen, LAN; lists the supported PC discs. **melroy89/nfs3-re** (Apache-2.0): Ghidra project of the Modern Patch 1.6.1 exe, 4,046 functions named. Android/web forks of nfs-recompiled (ZloiKILLER/nfs3recompiled-android, codepdbh/NFS3-HP-AndroidEvolved, mrz944/nfs3-web: no or unclear licence). OpenNFS (MIT, partial NFS3 track/car loading). References only; no code copied |
| 2 | Same game elsewhere | PS1 NFS3: `nfs-classics-ps1-recompile` (done, porting kit: [`docs/games/nfs3-ps1.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/games/nfs3-ps1.md)); gutster95/nfs3-psp-recomp (MIT, PS1 to PSP) |
| 3 | Same engine / toolchain | NFS II SE (PC) in motor-dev; NFS4 High Stakes PC uses thrash too (Modern Patch by VEG, unverified details); our NFS1 Win32 port (Watcom PE, same lifter) |
| 4 | Symbols, formats | Thrash DLLs on the disc carry DWARF names (§1). melroy89/nfs3-re names (Modern Patch exe; most addresses equal the disc exe's, verify per function). Formats: LibOpenNFS, OpenNFS, TheXDS/Vivianne (MIT, NFS3/4 modding) |
| 5 | Platform tooling | as NFS1: sp00nznet/pcrecomp (MIT), Wine (LGPL) for Win32/DDraw/D3D/DInput behaviour, 3dfx Glide 2 SDK docs, FFmpeg for MAD/SCHl behaviour |

## 5. Feasibility on our stack

### Lifter

- `NFS3.EXE` is the same kind of binary as `NFS_WIN.EXE` (Watcom PE, relocations, `call cs:[IAT]`): loader and scan
  work today (4,935 functions found, 188 jump tables, 110 pointer seeds rejected).
- Gaps: **MMX** (about 400 instructions: `movq`, `punpck*`, `pack*`, `pmaddwd`, `pmulhw`, `psr*`, `emms`), `cpuid`,
  `rdtsc`, `cmovnp`, `in`/`out` in user code. A `cpuid` that reports no MMX may keep the MMX paths unused (unverified).
- **x87 precision:** `runtime/x86/x87.h` is double precision and says race code was integer; NFS3's race and physics
  are float. Risk: results differ from an 80-bit x87 (motor-dev needed 80-bit emulation for software-renderer glitches).
  Plan: measure with the difftest oracle; keep a soft-float 80-bit option for the fallbacks that need it.

### Win32/DirectX gap (computed: runtime/win32 export table vs the imports)

`NFS3.EXE`: 207 imports, 117 implemented, **90 missing**:

- advapi32 (4): `RegOpenKeyExA`, `RegQueryValueExA`, `RegCloseKey`, `RegFlushKey` (serve the renderer/install keys).
- ddraw (1): `DirectDrawEnumerateA`. dinput (1): `DirectInputCreateA` (a DirectInput 5 COM layer: keyboard,
  joystick devices, effects stubbed). version (3). ole32 `CoCreateGuid`. shell32 `ShellExecuteA`. gdi32
  `GetDeviceCaps`.
- kernel32 (48): critical sections (4), `VirtualAlloc/Free/Query`, file mapping (`CreateFileMappingA`,
  `MapViewOfFile`, `UnmapViewOfFile`), `CreateDirectoryA`, `RemoveDirectoryA`, `MoveFileA`, `SetEndOfFile`,
  `SetFileAttributesA`, `GetFileTime`, `CompareFileTime`, `GetFullPathNameA`, `GetLogicalDrives`,
  `GetLogicalDriveStringsA`, `GetVolumeInformationA`, `GetWindowsDirectoryA`, `GetVersionExA`, `GetSystemInfo`,
  `ResetEvent`, `PulseEvent`, `SetLastError`, `SetErrorMode`, code pages (`GetACP`, `GetOEMCP`, `GetCPInfo`,
  `MultiByteToWideChar`, `WideCharToMultiByte`), Watcom CRT start-up (`GetCommandLineW`, `GetModuleFileNameW`,
  `SetEnvironmentVariableA/W`, `FreeEnvironmentStringsA`, `SetConsoleCtrlHandler`, `PeekConsoleInputA`,
  `SetUnhandledExceptionFilter`, `UnhandledExceptionFilter`, `RtlUnwind`), `_lopen`, `_lclose`, `FreeLibrary`,
  `GetCommProperties`, `FlushFileBuffers`.
- user32 (18): DDE (7, can fail), hooks (`SetWindowsHookExA`, `CallNextHookEx`, `UnhookWindowsHookEx`),
  `FindWindowA`, `GetWindowDC`, `SetActiveWindow`, `PostThreadMessageA`, `CharUpperA`, `CharUpperBuffA`,
  `GetKeyboardType`, `SwapMouseButton`.
- wsock32 (12 ordinals) beyond the NFS1 stubs (network play out of scope: fail them).

Each DLL adds about 20-29 more of the same kernel32 CRT set; `D3DA.DLL` also `SetRect`, `OffsetRect`. DirectSound:
EACSND creates 3D buffers (`iSNDdirectcreate3dbuf`); `runtime/win32/dsound.c` has no 3D buffer/listener interfaces
(unverified which ones EACSND queries). DirectDraw: `ddraw.c` is DirectDraw 1 with 8/16-bit primaries; the software
renderer needs 16-bit back buffers (it has 8-to-16 span fillers), `D3DA.DLL` would need DDraw2+/Direct3D 5 (large).

### Renderer: options

| Route | Work | Result |
|---|---|---|
| A. Lift `SOFTTRIA.DLL` with the exe (it draws into DirectDraw surfaces) | lifter loads a second PE at 0x60000000 (with relocation if needed), `LoadLibraryA` maps it, `GetProcAddress` returns its exports; 16-bit DDraw path | first picture with no new GPU code; 640x480-class software look, slow-ish, x87 precision sensitive |
| B. Lift `VOODOO2A.DLL` + native Glide 2 on the Vulkan host | about 30-40 Glide 2 calls (motor-dev's route, on OpenGL) | hardware look; two layers (thrash in lifted code, Glide native) |
| C. **Native THRASH driver** (host C code registered as `d3da.dll!_THRASH_*`, exactly how `GetProcAddress` already resolves names in `runtime/win32/kernel32.c`) on the Vulkan host | 34 functions; vertex/state/texture formats read from the lifted callers and the DWARF names in the disc DLLs; host gains a triangle path (textured, z-buffer, alpha, fog) next to `host_present*` | cleanest: no DirectDraw/D3D/Glide emulation, any resolution, 16:9 by projection, MSAA; same route as Buyukcaglar/NFS3 (`src/thrash`) |
| D. Lift `D3DA.DLL` + DirectDraw 2/Direct3D 5 emulation | largest API surface | not recommended |

Front-end 2D: whether the menus and movies also go through thrash (`writerect`, `lockwindow`) or through the exe's own
`win\ddraw.c` is unverified; the exe still imports `DirectDrawCreate`, so keep the DDraw 1 layer.

### Recommended route

1. Target the **disc `NFS3.EXE`** (SHA-1 above) and the disc's `EACSND.DLL`; accept other retail discs by layout
   check later. The Modern Patch exe is third-party work with no stated licence and 34 KB of changed code: support it
   only as "lifted as it is" if the owner wants it (Buyukcaglar requires it; we would not).
2. Boot: `install.win` + registry values from game setup, `D:` as a CD-ROM, the kernel32/user32/advapi32 gap, a
   minimal DirectInput 5, EACSND lifted (DirectSound 3D buffers mixed in 2D first).
3. Renderer: route A only as a short-lived bring-up check if it is cheap; the real target is **C, a native THRASH
   driver on Vulkan**, selected by setting `Thrash Driver` to `d3da.dll` (or `-d3d`).
4. Lifter: MMX, `cpuid` (no MMX at first), `rdtsc`, `cmov`; an 80-bit x87 option to compare against.
5. Movies (`.MAD`) and music (`.MUS`) are decoded by the game's own code (lifted); nothing native needed.

Risks: x87 precision in physics and AI (replay determinism gate); thread safety (SilentPatch pins NFS3 to one core:
our guest lock serialises threads, as in NFS1); the THRASH structures are undocumented (read from code and DWARF);
frame-rate/60 fps behaviour unmeasured.

## 6. Decision (2026-12-07, after boot and first races)

- **Build: the disc's `NFS3.EXE`** (SHA-1 `87872783…`) with the disc's `VOODOO2A.DLL` (`a746041b…`) and
  `EACSND.DLL` (`78c229d8…`), all three lifted (the DLLs as modules at 0x10a00000 and 0x10800000). The unpacked
  third-party copy is not used (its exe is the Modern Patch's, other code).
- **Renderer: route B, not C.** `VOODOO2A.DLL` lifted as it is, over the repo's CPU Glide 2.x layer (`runtime/glide`,
  from the NFS2 port; about 12 more Glide 2.4 calls were added). Why: it reuses a finished, tested layer (scale 1x-4x,
  16:9 bias, LFB, worker thread), needs no THRASH structures, and the game ran its first race the same day. Route C
  stays possible later (a GPU path), not needed for the goals.
- **Copy protection:** none; the CD check finds `D:NFS3.EXE` on the runtime's `D:` (the game folder). `install.win`
  line 1 must not be "remote": that type skips the CD check but also the title movie (measured, §PORTING).
- **x87 precision:** double precision is enough so far: races run, and the simulation is the same at every setting
  (the car log every 100 steps; PORTING-nfs3.md). No 80-bit option was needed.
- **MMX, `cpuid`, `rdtsc`:** still runtime stops in the lifter (about 400 instructions in NFS3.EXE); one would end the
  game with a fatal "unhandled instruction". None was reached in any run (boot, movies, menus, races, 2026-12-07).
- **Frame rate:** measured, the race draws one picture per simulation step, 64 a second (no 60 fps blending needed).
