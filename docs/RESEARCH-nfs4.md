# RESEARCH: Need for Speed: High Stakes (PC, 1999)

Dossier made before the port (method: the porting kit's [`docs/preparation.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/preparation.md) §1-§5). Measured facts are marked as such;
web facts say where they came from. Unverified items say so. No game bytes here: names, sizes, hashes, addresses only. How the port works now:
[the log](PORTING-nfs4.md).

## 1. Identity (measured)

### Disc image

| | |
|---|---|
| Image | `Need for Speed - High Stakes (USA) (En,Es)`, one MODE1/2352 data track, 707,164,080 B (300,665 sectors), SHA-1 `8d3e182025bd43d230e8976740447232a230224c` (the `.bin`); 1,962 files, 569 MB extracted |
| Edition | USA, English and Spanish (`SETUPDIR/0009`, `000A`); `DATA.TAG` "Version=1.00.000"; game build `May 19 1999 13:09:13` (`Build: %s %s E.A. Seattle`), source paths `\nfs4\game\platform.c`, `\nfs4\frontend\Thrashed.c` |
| Layout | root: the game program and its starter, renderer DLLs, InstallShield (`SETUP.EXE`, `_USER1.CAB`, ...), `DATA/` (game data: `AUDIO`, `CARS`, `FEART`, `GAMEART`, `MENUS`, `MOVIES`, `SHOWCASE`, `TEXT`, `TRACKS` (8 tracks), `PLAC.VIV`), `SAVEDATA/RECORDS.DAT`, `3DFX/` (3Dfx driver installers only: no `glide*.dll`), `DIRECTX/` (DirectX 6 redist), `NPS/` (EA Network Play System), `EREG/`, `EACAT/`, `3DSETUP/`, `UTILITY/` |

### Executables and DLLs of the disc (measured)

| File | Size | SHA-1 | PE |
|---|---|---|---|
| `VOODOO2A.DLL` | 110,592 | `7a502f2b50f5abf3077fe5548a5eed934448ca0e` | THRASH renderer (internal name `voodoo2z.dll`), MSVC, base 0x60000000, 37 exports; loads **`glide3x.dll`** (Glide 3) |
| `D3DA.DLL` | 135,168 | `639b011e5b08b07af1b36aa97bef159270e830d9` | THRASH Direct3D (DX6) renderer |
| `SOFTTRIA.DLL` | 277,504 | `3a09e5e9ccfdcfaba3b8b45b829f7783254830c0` | THRASH software renderer |
| `EACSND.DLL` | 47,616 | `7f34e53aca6c51cd73a56cfe93bea469eef2b8b2` | EA sound (DirectSound), base 0x400000 (same as the game: must be loaded elsewhere), 19 exports |
| `PATCHNFS.EXE` | 36,864 | `56e9d19510ce89284f05726fe742573c6e26dfe9` | EA patcher |

The renderer is chosen by the registry value `Thrash Driver` (`D3D Device`, `3D Device Description` beside it); the
exe's table: Softtri `softtria.dll`, 3Dfx Voodoo and 3Dfx Voodoo 2 both `voodoo2a.dll`, Direct3D `d3da.dll`. DirectX 6
is required ("The Microsoft DirectX 6 drivers must be installed").

`VOODOO2A.DLL` uses Glide 3 calls: `grSstWinOpen@28`, `grVertexLayout`, `grCoordinateSpace`, `grGet`,
`grQueryResolutions`, `grDrawTriangle@12` (vertex pointers with a layout), `grDepthBiasLevel`, `grFogTable`,
`grTexDownloadMipMap(LevelPartial)`, `grLfbLock/ReadRegion/WriteRegion`, `guGammaCorrectionRGB`, and the usual
combine/blend/texture state.

### The game's own display options

`kMenuGRAPHICSWideScre001`, `kMenuPSGRAPHWideScre001`, `kTextWideOn/Off`: a Wide Screen option, a letterbox as in NFS III
([log](PORTING-nfs4.md), section 4). The Screen Size list comes from the renderer's mode table (section 3). Config `config.dat`, records
`records.dat`, track ini `Tr.ini`/`TrW.ini`/`TrN.ini`/`TrNW.ini`.

### A copy with VEG's Modern Patch (read and hashed only)

`nfs4.exe` 1,984,512 B, SHA-1 `42de6dfda4a5f86d7b83474bb4f64af8fa5e1b98` (2016): VEG's Modern Patch build
(`nfs4.ini`: `ThrashDriver=nglide`, `drivers/{dgvoodoo,dx6,dx7,dx8,glide3x,nglide,softtri}`); `eacsnd.dll` is the
disc's (same SHA-1); `drivers/glide3x/voodoo2a.dll` SHA-1 `3696b8e70e460d25cafaa834cabeb37853be1a49`. The build the port supports
([log](PORTING-nfs4.md), section 8).

## 2. References (phase 0)

| # | Search | Result |
|---|---|---|
| 1 | Recomp/decomp/source port of this game | **AZHS** (github.com/americusmaximus/AZHS, MIT): open reimplementation of the 4.50 game + Modern Patch; documents Watcom conventions, the THRASH and sound module interfaces (no Voodoo module). OpenNFS/NFSHSX (essentially empty). e-rk/HighStakesRE (Godot remake, own physics). No PC static recompilation found. |
| 2 | Same game elsewhere, PC versions | PS1: mayhemdotcpp/nfs4-recomp (C#), Caesar0007/NFSHS-PSX-decomp, the porting kit's own PS1 port notes ([`docs/games/nfs4-ps1.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/games/nfs4-ps1.md)): MIPS, not usable for x86. PC patch 4.50 added a DX7 renderer (AZHS README; unverified). |
| 3 | Same engine | NFS III (this repo, `docs/PORTING-nfs3.md`): THRASH, Watcom, EA Seattle. AZHP (Hot Pursuit reimplementation, same author). OpenNFS reads NFS3/NFS4 formats. |
| 4 | Symbols | none found (no PDB/MAP; TCRF PC page empty). A PC demo exists (GamePressure, not checked). |

## 3. Decision (phase 1c)

- Base: the porting kit's x86 translator and Windows layer, the NFS III port (same engine family, THRASH, Watcom) as the model.
- Supported copy: an installed game with VEG's Modern Patch (`nfs4.exe`), identified by its SHA-1. Other executables are refused.
- Graphics: Glide through `VOODOO2A.DLL` on the Glide layer with a Glide 3 front end, drawn by Metal.
- Go.
