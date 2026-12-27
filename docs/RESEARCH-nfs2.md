# RESEARCH: Need for Speed II: Special Edition (PC, 1997)

Research on the disc and on other work. Measured facts come from the disc image, read with `tools/recomp/pe.py`,
`tools/recomp/x86scan.py` and capstone; no executable was run. Facts from the web say where they came from. Unverified
items are marked. How the port works: [PORTING-nfs2.md](PORTING-nfs2.md).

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

## Start-up files and checks

`install.win` (template on disc: `INSTALL.NFS`, 32 lines): line 1 language (`english`), line 2 `local`, then one line
per data folder: a digit (install size level 0-4), two flags (`r`/`n`, `n`/`l`), and the folder (`.\GameData\Sim\AI\`
...). The installer writes it with a CD path for folders left on the disc (per the motor-dev README: paths starting
with a drive letter are read there). Exact flag meanings: unverified. The port copies `FEDATA` and `GAMEDATA` into the game
folder and writes an all-local `install.win` at start (`games/nfs2/nfs2.c`), so every folder is written as installed.

Other start-up checks: DirectX ≥ 5 through `dsetup.dll!DirectXSetupGetVersion`; `GetDiskFreeSpaceA` (< 1 MB free
fails); `GlobalMemoryStatus` and the PerfStats registry key.

## Engine evidence

- **Formats (on disc, by header):** `.QFS` (294, EA RefPack-compressed `SHPI` shapes), `.FSH` (`SHPI`), `.VIV`
  (`BIGF` archives: `CARDATA.VIV`, `HUDDATA.VIV`, speech `ENGLISH.VIV`/`SPANISH.VIV`), `.BNK` (`BNKl` sound banks, 142),
  music `.ASF` / `.MUS` (EA `SCHl`/`SCCl`/`SCDl`/`SCLl`/`SCEl` audio streams) with `.MAP` (`PFDx`, interactive music
  maps), movies `.DCT` (15 files, 304 x 224, 15 fps, EA ADPCM; `SCHl` audio interleaved with `mTCD` video chunks, which
  ffmpeg decodes; `MTCD` as an MDEC-style codec is unverified), tracks `.TRK` / `.COL` (`COLL`) / `.CAN` (camera) / `.HRZ` (horizon) / `.QFS`,
  per-car `.QDA`/`.QPS`/`.QAS`/`.QAL`/`.QPL`/`.SPx`, AI `.STF`/`.SSF`/`.DES`, `DEMO.0-2` replays. No `.FRD`
  (that is NFS3).
- **Config and save files** (no registry): `FEDATA/PC/CONFIG/CONFIG.DAT`, `PLATCFG.DAT`, `HUDCON.DAT`, `prsonal.dat`,
  `trafcfg.dat`, `JOYCAL.CFG`, `FEDATA/PC/SAVE/`, `FEDATA/PC/STATS/`. The game writes a 684-byte `config.dat`; the
  disc's 676-byte `CONFIG.DAT` is refused.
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
  (0x477b48 in `NFS2SEN`) with a 16.16 ms accumulator and a `GetTickCount` catch-up; `rdtsc` in `getcpuspeed`. A race
  in `NFS2SEA` runs 32.5 steps a second on a 130 Hz timer and draws 65 half-steps a second (PS1: 63.8 steps).
- **Code size and instruction mix** (`tools/recomp/x86scan.py`): `NFS2SEN` 3,211 functions, 245,598 instructions, 78 jump
  tables; `NFS2SEA` 3,339 functions, 258,987 instructions, 95 jump tables. x87: 2,196 (`SEN`) and 6,297 (`SEA`)
  instructions (NFS1: 90). MMX: about 370 instructions in 19-25 functions per build (mixer/decoder-like routines;
  which ones and whether a non-MMX path exists: unverified), one `cpuid`, two `rdtsc`.

## References

Other projects are references only; no code or data is copied from them.

| # | Search | Result |
|---|---|---|
| 1 | This game: recomp / decomp / source ports | **motor-dev/nfs-recompiled** (BSD-3-Clause): capstone-based static recompile of `nfs2sen.exe` + `eacsnd.dll` (and NFS3) to C++ on SDL2/OpenGL, 18 Win32 modules incl. DirectDraw, DirectInput, DirectSound and a Glide 2.x-to-OpenGL layer. **eriken/nfs2sea-recomp** (BSD-3-Clause): Apple Silicon port of the 3Dfx build (`nfs2sea.exe`), based on motor-dev, launcher DMG takes the player's disc image, enhanced resolutions and widescreen. **gromilicx/nfs2se-apple-silicon** (MIT; macOS build of motor-dev, software renderer). **username0x0a/nfs2se-apple** (no licence; Metal port built on NFSIISE's translation). **zaps166/NFSIISE** (MIT, 806 stars): cross-platform "wrapper" around a translated `nfs2sea` with Glide-to-OpenGL and TCP; its repository carries code derived from EA's binary: do not take anything from it. zaps166/NFSIISEN (no licence, patched software build). veitorman/nfs2se-vita (MIT, from NFSIISE). OpenNFS (MIT) recreation. No source release by EA |
| 2 | Same game elsewhere | PS1 Need for Speed II (not SE) ported in this kit (`games/nfs2-ps1.md`, engine `ea-seattle-nfs2.md`); PC first edition (1997) and its demo; the PowerVR and (by icon) Rendition variants of SE. No Mac release found |
| 3 | Same engine / toolchain | PS1 NFS II (same `game\common` code); NFS III PC (motor-dev recompiles it; same `eacsnd.dll` interface per thiekus); NFS1 PC (same EA PC library, `games/nfs1`) |
| 4 | Symbols, formats | **thiekus/nfs2-demo-dumps** (no licence): Watcom debug symbols of the first-edition demo `NFSW.EXE` dumped with `wdump` (globals, module locals, types, line numbers; EA library functions missing). thiekus/re-nfs2 (GPL-3.0, reconstruction on that demo). Names can be matched to SE by signature (unverified how well). Formats: LibOpenNFS (MIT), OpenNFS (MIT), Auroux's unofficial NFS format notes |
| 5 | Platform tooling | Glide wrappers for behaviour reference: OpenGlide (LGPL-2.1, voyageur/openglide and forks), dgVoodoo 1 sources (dege-diosg/dgVoodoo, LGPL-2.1), d2gl (GPL-3.0); Wine (LGPL) for Win32/DirectInput behaviour; sp00nznet/pcrecomp (MIT) as in NFS1. Ideas only |

## What these facts mean for the port

- The disc image holds everything: both executables, `EACSND.DLL`, `FEDATA`, `GAMEDATA`, music and movies.
- `NFS2SEA.EXE` is the build the port lifts: its renderer is Glide, drawn here at higher resolutions with Metal.
- The game needs from Windows: the imports above, DirectDraw 2 (`IDirectDraw2`, `IDirectDrawSurface2`), DirectInput 5 and
  DirectSound (inside `EACSND.DLL`, lifted as a second module; Watcom register calls).
- Run-time DLLs: `dsetup.dll` answers DirectX 5; `glide2x.dll` is the Glide layer; `tapi32.dll` and `sgl.dll` fail
  cleanly. The registry reads (PerfStats) may fail; network calls are stubs.
- The threads of EA's library (CD stream reader, timer thread, window thread) run as threads.
