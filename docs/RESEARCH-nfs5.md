# RESEARCH: Need for Speed: Porsche Unleashed (PC, 2000)

Dossier, 2026-12-09 (phases 0 and 1; method: the porting kit's [`docs/preparation.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/preparation.md) §1-§5). Measured facts are marked as such;
web facts say where they came from. Unverified items say so. No game bytes here: names, sizes, hashes, addresses only.
Also known as "Porsche 2000" (Europe) and "Need for Speed: Porsche" (Germany); the executable is `Porsche.exe`.

## 1. Identity (measured)

### Disc image

| | |
|---|---|
| Image | `Need for Speed - Porsche Unleashed (USA)`, one MODE1/2352 data track, `.bin` SHA-1 `7a514d87bc5b5571fa2afd26348f0692b21d54db`; 1,718 files, 572,812,851 B extracted |
| Edition | USA; `VERSION.TXT` "3.2"; `DATA.TAG` "Version=1.00.000"; source paths `\real\patch3\pc\...` (EA's REAL library) |
| File names | the primary ISO 9660 tree holds 8.3 names; 620 long names are truncated with `~1` (e.g. `GAMEDATA/SIMULA~1` for `Simulation`). The Joliet tree holds the real names |

### Executables and DLLs (measured)

| File | Size | SHA-1 | What |
|---|---|---|---|
| disc `PORSCHE.EXE` | 249,119 | `4582f260cd564e0d5b3ee8cfd251bb1b4eb31c40` | loader of the copy-protected program |
| disc `PORSCHE.ICD` | 2,129,965 | `b969ced74f7a4638848eb01a22729e9c870762cd` | the game 1.0 (ts 2000-03-13, entry 0x5a2aca), copy-protected |
| disc `SETUP/THRASH/VOODOO2Z.DLL` | | `1d318694185b7b8eec6bec1741268a2b8678f7bc` | THRASH renderer over Glide 3 (ts 2000-02-24) |
| disc `SETUP/THRASH/DX7Z.DLL` | | `d4aac7b2aee309b353043d53757bd410b84e49cc` | THRASH renderer over Direct3D 7 |
| disc `DPLAYERX.DLL` | | `ec0f2973d849c421d40261a389049c407bf17148` | part of the copy protection |
| 3.5 `Porsche.exe` | 2,129,965 | `2dc8a38aae19bf485deeb93ff72682466c655464` | the game 3.5 (EA's last patch; ts 2000-06-05, entry 0x5a2d1a), no copy protection, a full import table (238 imports, 56,746 relocations). MD5 `a6b2e887acbe8ae4215120ed7e237aa1` |
| 3.5 `PORSCHE.ICD` | 2,129,965 | `aa6508d77fe82a98378196a3b24e901e563ba491` | the game 3.5, copy-protected; same section table as `Porsche.exe` |
| `Drivers/voodoo2z.dll` | | `1d318694...` | the disc's |
| `Drivers/dx7z.dll` | | `d4aac7b2...` | the disc's |
| `Drivers/porschewidescreenz.dll` | | `0a707aa989c7f6fc23eeb90a5ee21deafc79399c` | community widescreen THRASH wrapper (Felix Krull, 2014, MIT text in `Drivers/Readme.txt`): stretches the 3D vertically, leaves the 2D; also avoids a Normandie crash (lens flare, rear-view mirror) |
| `Updater.exe` | | `f238e179d569e64a928ab88a799caffac56e47cc` | EA updater. Never run |
| `gimme.dll` | | `6059a5e07144972505d6a75c65a110b66d8b5196` | exports `ConvertFile` (imports msvfw32: video conversion); called twice at start |
| `mrbupd.dll` | | `0f6b7279902edffdd8434921e273277dae12b361` | EA online update check |

Another 3.5 `Porsche.exe` exists in the community (nfs5_enhanced README: MD5 `316F33A59DB48A7DB2A75CC4B3BD03DC`); it is
not this file. Not seen here.

Registry (strings in the exe, measured): `Software\Electronic Arts\Need for Speed - Porsche Unleashed` (also
`... Porsche 2000`, `... Porsche`), values `Language`, `Triple Buffer`, `Hardware Acceleration`, `Thrash Resolution`
(`"640x480"`), `D3D Device`, `Thrash Driver` (`Drivers\<name>z.dll`).

## 2. Engine and renderer (measured)

- MSVC 6 C/C++ (EA Canada "REAL" library: FE layouts `FEData/Layouts/*.lay`, controls `*.ctr`, fonts `*.ffn`,
  textures `*.fsh`, movies `*.mad`, archives `*.viv`). Same family as NFS4 (Thrash driver interface, Glide 3 via
  `voodoo2z.dll`), not the same code.
- Renderer: `THRASH_*` exports of `Drivers\voodoo2z.dll`, which loads `glide3x.dll` (the runtime's Glide 3 front end
  from the NFS4 port). The DX7 driver is not used.
- Timing: a one-shot `timeSetEvent` callback (0x564eb0) re-armed every 4-12 ms keeps a 16.16 clock at 128 Hz
  ([0x6a5c04], step 0x7d000); the race runs 64 steps a second ([0x606ac4] counts them, the loop body is 0x414ff0).
- Input: DirectInput keyboard (`c_dfDIKeyboard`, device kept at 0x6a5b18) and mouse; window messages feed a key queue
  (0x53a9e0 put, 0x53aa60 get). The menus are driven by the mouse; keys type names.
- Copy protection: on the disc's `PORSCHE.ICD` and the 3.5 `PORSCHE.ICD`; the port supports the unprotected executable
  listed in the README.

## 3. References (phase 0, searched 2026-12-09)

1. RazoBoyOne/nfs-pu-port (GitHub): a static recompilation of this game for Apple Silicon, on Metal. **No licence**:
   ideas only, no code. Docs say: 128 Hz timer, 64 Hz race clock, the menu-movie reader race, CPUID's EFLAGS.ID bit for
   the TSC check. They build from the fan patch's `nfs5.exe`.
2. xfynx/prsche-disasm (MIT): a recovery of `Porsche.exe` 3.5 (function index, Ghidra export). Not used for code.
3. Second-Boot/Open-Unleashed (GPL-3.0, Rust): a reimplementation, early.
4. iArtorias/nfs5_enhanced (GPL-3.0): a DLL patch for 3.5: Hor+ widescreen with the 4:3 vertical view, HUD scaling to
   640x480, a QPC scheduler instead of the 128 Hz clock, SDL3 controllers, the fast-CPU texture-detail fix. Addresses
   it names (for its 3.5 build): THRASH_opendll 0x574fa0, TIMER_init 0x565030, CPU-speed 0x555fa0, texture detail
   detect 0x44e370 (level at 0x619770), car LOD 0x439f90, sim step 0x414ff0, race render 0x4689c0, set video mode
   0x467fc0, mode filter 0x44e780, screen size 0x619784/0x619788, camera perspective 0x5391b0 (half FOV at
   view+0x130), sky cull 0x45aaf0, world cull 0x47f550, file open 0x5919a0. The ones checked
   here (0x414ff0, 0x564eb0 family) match this exe; the others are not verified.
5. SilentPatchNFS90s (MIT) and Felix Krull's porschewidescreenz (MIT): widescreen and fixes, for ideas.
   (The TCRF page for the game held text addressed to automated readers; it was ignored.)

## 4. Decision (phase 1c)

Go. Base: this repo's x86 lifter and Win32 runtime, `games/nfs4` as the model (THRASH over Glide 3). Reference build:
3.5 `Porsche.exe` (no copy protection, full imports). The copy-protected executables (the disc's 1.0 `PORSCHE.ICD`
and the 3.5 `PORSCHE.ICD`) are not supported; the importer recognises them by SHA-1 only to refuse them.
