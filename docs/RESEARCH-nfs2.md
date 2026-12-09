# RESEARCH: Need for Speed II: Special Edition (PC, 1997)

Dossier, 2026-12-06 (phase 0/1). Measured facts come from the disc image and an unpacked copy, read with our own
tools (`recomp/pe.py`, `recomp/x86scan.py`, capstone); no executable was run. Facts from the web say where they came
from. Unverified items are marked.

## Identity and disc facts (measured)

| | |
|---|---|
| Disc image | ISO 9660, volume `NFSIISE`, 592,379,904 B, SHA-1 `07beaf879ce3f5a33c2d96fa4783bf9fad34f751`, 1,543 files (not checked against Redump). Top level: `FEDATA/` (226 MB), `GAMEDATA/` (298 MB), `REDIST/` (DirectX 5 redistributable), `SETUP/` (InstallShield, two Glide driver sets), `UTILITY/` (ThrustMaster ProPanel, force-feedback drivers, multiplayer setup, EA patcher DLL), `AUTORUN.*`, `INSTALL.NFS` |
| Main game, 3D-card build | `NFS2SEA.EXE` 975,360 B, SHA-1 `b71687d01966171bcdd5d653a9beaaf028fc1e2d`. PE32 i386 GUI, Watcom (linker 2.18, sections `AUTO`/`.idata`/`DGROUP`/`.bss`/`.reloc`, "WATCOM C/C++32 Run-Time system ... 1988-1995"), timestamp 1997-09-23, base 0x400000, entry 0x49aa10, 26,846 base relocations, 166 imports |
| Main game, software build | `NFS2SEN.EXE` 900,096 B, SHA-1 `1201cf16b98670e88324b09e63bbf59b578e3305`. Same toolchain and date, entry 0x48b370, 23,063 relocations, 165 imports |
| Sound DLL | `EACSND.DLL` 9,216 B, SHA-1 `1d46eac05c8a474d40b3d2db3c60852e45432f29`. Watcom PE DLL (base 0x400000, same as the exe: must be relocated), 5 KB code. Exports (Watcom register calls): `iSNDdllversion_`, `iSNDdirectsetfunctions_`, `iSNDdirectcaps_`, `iSNDdirectstart_`, `iSNDdirectstop_`, `iSNDdirectserve_`. One import: `DSOUND!DirectSoundCreate` (one primary + one streamed secondary buffer, from its error strings) |
| Other disc executables (not game) | `AUTORUN.EXE` (MSVC 5, 1997-09-03), `IP.EXE` (MSVC, interactive preview), `SHELL.DLL`, `DSETUP.DLL` (DirectX setup, used by the game for `DirectXSetupGetVersion`), `UTILITY/PATCHW32.DLL`, `UTILITY/PROPANEL.EXE` (DOS-stub self-extractor), InstallShield 16-bit NE `SETUP.EXE`/`_ISDEL.EXE`/`_SETUP.DLL` (English, Spanish, multiplayer setup), `SETUP/GLIDENR/GLIDE2X.DLL` (389,632 B, 3Dfx Voodoo Graphics) and `SETUP/GLIDERSH/GLIDE2X.DLL` (413,184 B, Voodoo Rush, imports DDRAW) with `FXMEMMAP.VXD` each; `REDIST/DIRECTX/*` (Microsoft DirectX 5 files) |
| `NFS2SER.ICO` | an icon for a third build ("R", probably Rendition Vérité) is on the disc but no such executable (unverified what it was) |

Imports of the two game builds (identical except `VirtualProtect`, only in `NFS2SEA`):

| DLL | Functions | Notes |
|---|---|---|
| KERNEL32 | 101 / 100 | files, find, threads, events, critical sections, TLS, file mapping, Virtual*, comm port (serial play), console (Watcom CRT), `GetDriveTypeA`, `GetVolumeInformationA`, `GetLogicalDrive*`, `GetDiskFreeSpaceA`, `GlobalMemoryStatus` |
| USER32 | 39 | window, messages, `SetWindowsHookExA`/`CallNextHookEx`/`UnhookWindowsHookEx`, `keybd_event`, `GetAsyncKeyState`, `SetCursorPos`, `PostThreadMessageA`, `wsprintfA` |
| WSOCK32 | 12 (ordinals 2,3,6,9,12,17,18,20,21,23,115,116) | network play (IPX/TCP) |
| WINMM | 6 | `timeSetEvent`/`timeKillEvent`/`timeBeginPeriod`/`timeEndPeriod`/`timeGetDevCaps`, `joyGetNumDevs` (no waveOut, no joyGetPos) |
| ADVAPI32 | 4 | registry: only `HKEY_DYN_DATA\PerfStats\StatData` (Win9x memory stats); no install path or settings in the registry |
| DDRAW | 2 | `DirectDrawCreate`, `DirectDrawEnumerateA` |
| DINPUT | 1 | `DirectInputCreateA` |
| GDI32 | 1 | `GetStockObject` |

Loaded at run time (LoadLibraryA + GetProcAddress, found in code): `dsetup.dll` (`DirectXSetupGetVersion`, the
"DirectX 5.0 must be installed" check), `eacsnd.dll` (the six `iSND*` exports), `TAPI32.DLL` (modem play),
`USER32.DLL!GetActiveWindow`; in `NFS2SEA` also `glide2x.dll` (50 entry points, below) and `sgl.dll` (NEC PowerVR,
16 `sgl_*`/`sgltri_*` entry points).

COM interfaces whose IIDs are in both executables: `IID_IDirectDraw2`, `IID_IDirectDrawSurface2`,
`IID_IDirectInputDevice2A`, `GUID_SysMouse`, `GUID_ConstantForce` (DirectInput 5 force feedback). No Direct3D, no
DirectPlay interface (the strings "DirectPlay IPX/TCP" are menu names; play goes through WSOCK32, serial and TAPI).

**DirectX use:** DirectDraw (IDirectDraw2/Surface2, DirectX 5 level), DirectInput 5 (mouse, joysticks, force
feedback), DirectSound only inside `EACSND.DLL`. **No Direct3D build exists on this disc.**

### Renderers and how they are chosen

Two executables, chosen by the Start-menu shortcut (`AUTORUN.INF` names both, `name2=nfs2sea`, `name3=nfs2sen`):

| Build | Renderer | Evidence |
|---|---|---|
| `NFS2SEN.EXE` | software, DirectDraw | source paths `game\vga\platform.c`, `vga\hrzsku.c`, `vga\weather.c`, `pc\lighting.c`; no Glide or PowerVR strings |
| `NFS2SEA.EXE` | 3D card: 3Dfx Glide 2.x and NEC PowerVR (SGL) | source paths `game\3rash\initgrf.c`, `3rash\platform.c`, `3rash\texture.c`, `3rash\hrzsku.c`, `pc\dash.c`; strings "3Dfx Voodoo", "NEC PowerVR", `POWERVR_*` asserts. Start-up (0x42e990) LoadLibrary-checks `glide2x.dll` and fails with "the file glide2x.dll must be installed"; `sgl.dll` is loaded at 0x49d48c. How Glide vs PowerVR is picked at run time: not verified |

`NFS2SEA` uses accelerated art variants on disc (`*A.QFS` car textures such as `CALAA.QFS`, `fxtext.fsh`, `sky.fsh`).
The two builds share 40 % of their 16-byte code windows (`NFS2SEA` windows found in `NFS2SEN`): one code base, two
platform layers.

Glide entry points `NFS2SEA` resolves (50, stdcall): `grGlideInit/Shutdown/GetVersion`, `grSstQueryHardware`,
`grSstSelect`, `grSstWinOpen/WinClose`, `grSstIdle/IsBusy/Status`, `grBufferClear/Swap`, `grRenderBuffer`,
`grClipWindow`, `grColorCombine`, `grAlphaCombine`, `grAlphaBlendFunction`, `grAlphaTestFunction/ReferenceValue`,
`grChromakeyMode/Value`, `grCullMode`, `grDepthBufferMode/Function`, `grDepthMask`, `grDepthBiasLevel`,
`grDitherMode`, `grFogMode/ColorValue/Table`, `guFogGenerateExp`, `grGammaCorrectionValue`, `grDrawTriangle/Line/Point`,
`grLfbLock/Unlock/ReadRegion/WriteRegion`, `grTexCalcMemRequired`, `grTexMinAddress/MaxAddress`,
`grTexDownloadMipMap`, `grTexDownloadTable`, `grTexSource`, `grTexCombine`, `grTexCombineFunction`,
`grTexFilterMode`, `grTexClampMode`, `grTexMipMapMode`.

### The unpacked third-party copy (untrusted; read and hashed only)

| File | Finding |
|---|---|
| `nfs2sea.exe` (SHA-1 `e7e03d8a945607fe825dff3a4571d91100ac3247`), `nfs2sen.exe` (SHA-1 `8878968406f651069e6559779f00af913b8e08cb`) | the disc executables with 7 bytes changed each, same layout; one of the changes always skips the `titleav.dct` intro movie (`NFS2SEN` 0x408529, `NFS2SEA` 0x4081e6). Other builds of the two executables |
| `EACSND.DLL`, `DSETUP.DLL`, `SHELL.DLL`, `patchw32.dll` | identical to the disc |
| Game data | 1,051 files; 953 identical to the disc. **All 36 music files (`GameData/Audio/pc/*.ASF`, `*.MUS`) are 252-byte text stubs and all 17 movies (`FeData/pc/movies/*.DCT`) are 3-byte stubs**: this copy has no music and no FMV. `config.dat`, `platcfg.dat`, `hudcon.dat`, `TmpTrk/main.trk`, `temp.mus` and 8 `stats/*.stf` differ (player state) |
| `install.win` | the disc's `INSTALL.NFS` with audio and movies marked local (an installed copy) |
| Wrappers and extras (not on disc) | dgVoodoo 1.50 Beta 2 (2007 Glide-to-DirectX wrapper: `glide.dll`, `glide2x.dll`, `glide2x.ovl`, `dgVoodoo.vxd`, `dgVesa.com`, setup, and its zip), Windows compatibility shim databases (`*.sdb` + `PatchInstall.bat` calling `sdbinst`), EA updater `patch.exe` (MSVC, 1997-08-22), `replay.rpy`, readmes in English and Hungarian, InstallShield uninstall log, a shortcut, a web link to a download site, and two `.ini` files naming remote "game room" servers plus a 13.8 MB `HookApi.log` (a third-party API-hooking network client: it logged `LoadLibraryA`, `GetProcAddress`, `socket`, `bind`, `sendto` calls of `nfs2sen.exe`) |

Consequence: an unpacked copy can supply both executables (known patched layout) and all data except music and
movies; those come only from a disc image.

## The CD check and what the runtime must serve (read from code, `NFS2SEN` 0x471cc0; `NFS2SEA` 0x42e310)

1. The game builds `<current directory>\INSTALL.WIN`. If the drive of that path is a CD-ROM (`GetDriveTypeA` = 5),
   it stops with "you must first install it on your computer" (the game may not run from the disc).
2. It compares a 6-character option (decoded at run time from an obfuscated string: `remote`) with a value read
   earlier, probably from `install.win` (unverified); on a match the CD test is skipped.
3. Otherwise it scans drives A: to Y: for a CD-ROM drive whose root holds `NFS2SEN.EXE` (`NFS2SEA.EXE` in the 3D build).
   None found: "To play Need For Speed II SE you must have the game CD in the CD-ROM drive".

No disc-sector, volume-label or subchannel check was found (`GetVolumeInformationA` sits in the generic file layer,
0x447b60). As in NFS1, the runtime passes with no patch by reporting one drive letter as a CD-ROM mapped to the
imported disc folder (whose root has the executable), and the game folder elsewhere.

`install.win` (template on disc: `INSTALL.NFS`, 32 lines): line 1 language (`english`), line 2 `local`, then one line
per data folder: a digit (install size level 0-4), two flags (`r`/`n`, `n`/`l`), and the folder (`.\GameData\Sim\AI\`
...). The installer writes it with a CD path for folders left on the disc (per the motor-dev README: paths starting
with a drive letter are read there). Exact flag meanings: unverified. Our installer can write an all-local
`install.win` and copy `FEDATA`/`GAMEDATA` into the game folder, so no file is read through the CD path.

Other start-up checks: DirectX ≥ 5 through `dsetup.dll!DirectXSetupGetVersion`; `GetDiskFreeSpaceA` (< 1 MB free
fails); `GlobalMemoryStatus` and the PerfStats registry key.

## Engine evidence

- **Formats (on disc, by header):** `.QFS` (294, EA RefPack-compressed `SHPI` shapes), `.FSH` (`SHPI`), `.VIV`
  (`BIGF` archives: `CARDATA.VIV`, `HUDDATA.VIV`, speech `ENGLISH.VIV`/`SPANISH.VIV`), `.BNK` (`BNKl` sound banks, 142),
  music `.ASF` / `.MUS` (EA `SCHl`/`SCCl`/`SCDl`/`SCLl`/`SCEl` audio streams) with `.MAP` (`PFDx`, interactive music
  maps), movies `.DCT` (EA `SCHl` audio interleaved with `mTCD` video chunks; ffmpeg's EA demuxer lists `MTCD` as an
  MDEC-style codec: unverified), tracks `.TRK` / `.COL` (`COLL`) / `.CAN` (camera) / `.HRZ` (horizon) / `.QFS`,
  per-car `.QDA`/`.QPS`/`.QAS`/`.QAL`/`.QPL`/`.SPx`, AI `.STF`/`.SSF`/`.DES`, `DEMO.0-2` replays. No `.FRD`
  (that is NFS3).
- **Config and save files** (no registry): `FEDATA/PC/CONFIG/CONFIG.DAT`, `PLATCFG.DAT`, `HUDCON.DAT`, `prsonal.dat`,
  `trafcfg.dat`, `JOYCAL.CFG`, `FEDATA/PC/SAVE/`, `FEDATA/PC/STATS/`.
- **Source module names** (assert paths, 53 in `NFS2SEA`): `game\common\` (`nfs2.c`, `newton.c`, `physics.c`,
  `cars.c`, `colrdr.c`, `simrdr.c`, `stmrd.c`, `R3DCar.c`, `Transfmr.c`, `bworld.c`, `aispeeds.c`, `schedule.c`,
  `simqueue.c`, `packet.c`, `serial.c`, `udff.c`, ...), `game\pc\` (`audio.c`, `hud.c`, `loading.c`, `net.c`,
  `palette.c`, `skidmark.c`, `stmrdpc.c`, ...), `frontend\common\` and `frontend\pc\` (`movilite.c`, `eaInput.c`,
  `tapipkt.c`, `ModemReg.c`).
- **Against NFS1 (`NFS_WIN.EXE`):** 265 strings of 8+ characters are shared, almost all EA's PC library (`initgraphics`,
  `inittimer` (multimedia timer), `galloc`/`gfree`, `initcdstream`, `delstream`, `convertshapetype`, `createwindow`,
  `addsystemtask`, packet/IPX layer) and the Watcom runtime; only 1.6 % of `NFS2SEN`'s 16-byte code windows occur in
  `NFS_WIN.EXE`. Shared platform library, different game code (EA Seattle, not ORIGAMI).
- **Against PS1 NFS II** (kit `engines/ea-seattle-nfs2.md`): the same `game\common` modules (`colrdr`, `newton`,
  `r3dcar`, `simrdr`, `stmrd`) and `GameSetup_k*` names: the PC SE is the same engine as the PS1 game.
- **Timing hints:** EA library `inittimer` as in NFS1: a one-shot `timeSetEvent` re-armed in its own callback
  (0x477b48 in `NFS2SEN`) with a 16.16 ms accumulator and a `GetTickCount` catch-up; `rdtsc` in `getcpuspeed`. The
  simulation step rate on PC is not measured yet (PS1: 63.8 steps per second).
- **Code size and instruction mix** (`recomp/x86scan.py`): `NFS2SEN` 3,211 functions, 245,598 instructions, 78 jump
  tables; `NFS2SEA` 3,339 functions, 258,987 instructions, 95 jump tables. x87: 2,196 (`SEN`) and 6,297 (`SEA`)
  instructions (NFS1: 90). MMX: about 370 instructions in 19-25 functions per build (mixer/decoder-like routines;
  which ones and whether a non-MMX path exists: unverified), one `cpuid`, two `rdtsc`.

## References (searches run 2026-12-06)

Other projects are references only; no code or data is copied from them.

| # | Search | Result |
|---|---|---|
| 1 | This game: recomp / decomp / source ports | **motor-dev/nfs-recompiled** (BSD-3-Clause now; the NFS1 dossier noted no licence): capstone-based static recompile of `nfs2sen.exe` + `eacsnd.dll` (and NFS3) to C++ on SDL2/OpenGL, 18 Win32 modules incl. DirectDraw, DirectInput, DirectSound and a Glide 2.x-to-OpenGL layer. **eriken/nfs2sea-recomp** (BSD-3-Clause, 2026-11/12): Apple Silicon port of the 3Dfx build (`nfs2sea.exe`), based on motor-dev, launcher DMG takes the player's disc image, enhanced resolutions and widescreen. **gromilicx/nfs2se-apple-silicon** (MIT; macOS build of motor-dev, software renderer). **username0x0a/nfs2se-apple** (no licence; Metal port built on NFSIISE's translation). **zaps166/NFSIISE** (MIT, 806 stars): cross-platform "wrapper" around a translated `nfs2sea` with Glide-to-OpenGL and TCP; its repository carries code derived from EA's binary: do not take anything from it. zaps166/NFSIISEN (no licence, patched software build). veitorman/nfs2se-vita (MIT, from NFSIISE). OpenNFS (MIT) recreation. No source release by EA |
| 2 | Same game elsewhere | PS1 Need for Speed II (not SE) ported in this kit (`games/nfs2-ps1.md`, engine `ea-seattle-nfs2.md`); PC first edition (1997) and its demo; the PowerVR and (by icon) Rendition variants of SE. No Mac release found |
| 3 | Same engine / toolchain | PS1 NFS II (same `game\common` code); NFS III PC (motor-dev recompiles it; same `eacsnd.dll` interface per thiekus); NFS1 PC (same EA PC library, `games/nfs1`) |
| 4 | Symbols, formats | **thiekus/nfs2-demo-dumps** (no licence): Watcom debug symbols of the first-edition demo `NFSW.EXE` dumped with `wdump` (globals, module locals, types, line numbers; EA library functions missing). thiekus/re-nfs2 (GPL-3.0, reconstruction on that demo). Names can be matched to SE by signature (unverified how well). Formats: LibOpenNFS (MIT), OpenNFS (MIT), Auroux's unofficial NFS format notes |
| 5 | Platform tooling | Glide wrappers for behaviour reference: OpenGlide (LGPL-2.1, voyageur/openglide and forks), dgVoodoo 1 sources (dege-diosg/dgVoodoo, LGPL-2.1), d2gl (GPL-3.0); Wine (LGPL) for Win32/DirectInput behaviour; sp00nznet/pcrecomp (MIT) as in NFS1. Ideas only |

## Feasibility on our stack

The lifter loads both executables already (`recomp/pe.py`: 5 sections, relocations and imports parse; `x86scan.py`
finds the numbers above). Gaps:

**Lifter**
- MMX (`movq`/`movd`, `padd*`, `pmulhw`, `pmaddwd`, `pack*`, `punpck*`, shifts, `pxor`, `emms`): about 370
  instructions. Either lift them (64-bit SIMD in C, mechanical) or have `cpuid` report no MMX if every MMX routine has
  a scalar twin (unverified).
- `cpuid`, `rdtsc` (feed from the host clock).
- x87 is 25-70 times more frequent than in NFS1; the lifter computes x87 in 64-bit doubles. Differential tests on the
  physics (`newton.c`, `physics.c`) before trusting replays. motor-dev offers an 80-bit mode because NFS3's software
  renderer glitched without it (their README).
- A second module: `EACSND.DLL` (or an HLE of its six exports, below).

**Win32 runtime** (imports not yet registered in `runtime/win32`; both builds need the same set, `SEA` adds
`VirtualProtect`):

| Module | Missing | Effort |
|---|---|---|
| KERNEL32 (36) | `Initialize/Enter/Leave/DeleteCriticalSection`, `VirtualAlloc/Free/Protect/Query`, `CreateFileMappingA`/`MapViewOfFile`/`UnmapViewOfFile`, `GetFullPathNameA`, `GetLogicalDrives`, `GetLogicalDriveStringsA`, `GetVolumeInformationA`, `GetWindowsDirectoryA`, `GetSystemInfo`, `SetEndOfFile`, `FlushFileBuffers`, `MoveFileA`, `SetFileAttributesA`, `FreeLibrary`, `SetLastError`, code pages (`GetACP`, `GetOEMCP`, `GetCPInfo`, `MultiByteToWideChar`, `WideCharToMultiByte`), `GetCommandLineW`, `GetModuleFileNameW`, `SetEnvironmentVariableA/W`, `SetConsoleCtrlHandler`, `Set/UnhandledExceptionFilter`, `GetCommProperties` | small each; drive letters must agree with the CD answer above |
| USER32 (9) | `SetWindowsHookExA`/`CallNextHookEx`/`UnhookWindowsHookEx` (accept, maybe never call the hook), `PostThreadMessageA` (used to talk to the window thread, like NFS1's `initgraphics`), `FindWindowA`, `SetActiveWindow`, `GetKeyboardType`, `CharUpperA`, `CharUpperBuffA` | small |
| ADVAPI32 (4) | `RegOpenKeyExA` etc.: fail (only PerfStats is read) | trivial |
| DDRAW | `DirectDrawEnumerateA`; `QueryInterface` for `IDirectDraw2` and `IDirectDrawSurface2` (now `E_NOINTERFACE`): v2 vtables with the extra methods | small/medium |
| DINPUT | all: `DirectInputCreateA` → `IDirectInput` (`CreateDevice`, `EnumDevices`), `IDirectInputDevice2A` for the mouse (`SetDataFormat`, `SetCooperativeLevel`, `Acquire`, `GetDeviceState`/`GetDeviceData`), joysticks with axes/ranges for an SDL3 gamepad, force-feedback effects (stub: "no FF device") | medium; replaces NFS1's `joystick.cfg` trick with a DirectInput joystick |
| Run-time DLLs | `dsetup.dll!DirectXSetupGetVersion` (answer DirectX 5); `eacsnd.dll` (lift it relocated, or HLE six Watcom-register entry points on our `dsound.c`); `tapi32.dll` and `sgl.dll` fail cleanly; `glide2x.dll` (3D build only) | small, small/medium, trivial |
| WSOCK32 / WINMM | already stubbed (same ordinals as NFS1) / `timeSetEvent` etc. present | none |

**Glide (only for `NFS2SEA`).** The good-looking renderer (bilinear filtering, alpha, fog, 16-bit colour) is the 3Dfx
one; the software build is 8-bit-era quality (resolution not measured yet). A Glide layer on our Vulkan host would
implement the 50 stdcall entry points as host functions returned by `GetProcAddress`:
- `grDrawTriangle/Line/Point` take screen-space `GrVertex` (x, y, ooz, oow, r, g, b, a, per-TMU sow/tow/oow): batch
  them into a vertex buffer; x/y scale freely, which gives higher resolutions and (with care) widescreen.
- Texture memory: the game manages TMU addresses itself (`grTexMinAddress/MaxAddress`, `grTexCalcMemRequired`,
  `grTexDownloadMipMap`, `grTexSource`); keep a host texture per start address and format, invalidated on overwrite;
  `grTexDownloadTable` for palettised (P8) formats.
- State: colour/alpha/texture combine modes, alpha blend/test, chroma key, depth (w-buffer or z) and bias, cull, fog
  table (64 entries) and fog colour, gamma, clip window: a small set of pipelines or one uber-shader with push
  constants.
- `grLfbLock/WriteRegion/ReadRegion` for 2D (front end, HUD, movies are likely drawn this way: unverified): a CPU
  16-bit buffer uploaded and composited at `grBufferSwap`.
- `grSstWinOpen` (resolution, refresh, colour format), `grSstQueryHardware` (report one Voodoo with 4 MB TMU),
  `grBufferSwap` (present, frame pacing).
Size estimate: comparable to our `ddraw.c` plus the Vulkan pipelines (unverified). OpenGlide/dgVoodoo sources and the
3Dfx Glide 2.4 SDK documentation describe the semantics.

## Recommended route

1. Import: a disc image (both executables, `EACSND.DLL`, `FEDATA`, `GAMEDATA`, music, movies) is the full source. An
   unpacked copy is accepted as a known layout (the 7-byte patched executables lift the same) but has no music and no
   FMV; say so in the installer. Write an all-local `install.win`; serve the disc folder as a CD drive with the
   executable at its root, so the unpatched executables pass the CD test without patching.
2. Boot `NFS2SEN.EXE` first: its gap is only the kernel/user32 list, DirectDraw 2, DirectInput, `dsetup` and
   `eacsnd`, all close to the NFS1 runtime. MMX/`cpuid`/`rdtsc` in the lifter. Reach the menus and a race, then the
   replay gate (x87 differential tests on the physics first).
3. Then `NFS2SEA.EXE` on a Glide-to-Vulkan layer as the shipping renderer (higher internal resolution, widescreen as a
   setting), keeping `NFS2SEN` as the fallback. Both come from the same disc, so the installer can build both.
4. Risks: MMX paths, x87 precision in the sim, EA library threads (CD stream reader, timer thread, window thread) as in
   NFS1, `eacsnd` register-call ABI, Glide LFB 2D compositing, and the existing public Apple Silicon ports of this game
   (eriken/nfs2sea-recomp, username0x0a/nfs2se-apple, gromilicx) which a release should acknowledge as prior work.
