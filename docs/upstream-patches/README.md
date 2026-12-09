# Where the vendored upstream comes from

Everything this port is built from is in this repository; nothing is cloned at build time. This page records where each
part came from, so the credit and the history stay with it. Anyone reusing it: keep the credit.

This port vendors no other project's runtime, recompiler or game engine, so there is no upstream tree and no patch set to
apply. It started on 2026-12-06 from the porting kit's template and its code was written in this
repository. The development history was squashed into the 0.1.0 commit, so no commit ids are cited here.

## The runtime (`runtime/`)

1. **This port**: the x86 CPU state and memory (`runtime/x86/`), the Win32, DirectDraw, DirectSound, DirectInput and WinMM
   layer (`runtime/win32/`), the Glide 3 layer (`runtime/glide/`) and the host (`runtime/host/`) are written here
   (GPL-3.0-or-later), from 2026-12-06 on.
2. **nfs-classics-ps1-recompile** ([sanyokkua/nfs-classics-ps1-recompile](https://github.com/sanyokkua/nfs-classics-ps1-recompile),
   same author, GPL-3.0-or-later; commit not recorded): `runtime/host/host_vk.cpp` and `host_vk.h` (presenting a frame with
   Vulkan on MoltenVK) were taken from it without its hardware renderer and display timing, and changed here.

## The patches (`NNNN-*.patch`, in this folder)

There are none: no upstream is patched. The development history was squashed into the 0.1.0 commit.

## The recompiler (`recomp/`)

The lifter (`x86lift.py`), the loaders (`le.py`, `pe.py`) and the scanner (`x86scan.py`) are written in this
repository (GPL-3.0-or-later). The only third-party code in the lifter's path is
Capstone 5.0.9 by Nguyen Anh Quynh (BSD-3-Clause, `LICENSES/BSD-3-Clause-Capstone.txt`), the decoder: the published arm64
wheel, used unchanged and put into the kit by `tools/kit.py`, not vendored in this tree. Unicorn is used only by the
developer test `tests/x87_difftest.py` and is not part of the repository or the kit.

## The settings menu (`overlay/`)

Extracted from the author's own earlier ports, [nfsu2-xbox-port](https://github.com/sanyokkua/nfsu2-xbox-port) and
[nfs-hp2-ps2-port](https://github.com/sanyokkua/nfs-hp2-ps2-port) (GPL-3.0-or-later; commit ids not recorded), by way of
the porting kit's template, and present from the start. Dear ImGui 1.92.9 (MIT) is in
`overlay/third_party/imgui`; the font is Roboto Medium (Apache-2.0). This port builds only the Vulkan backend
(`overlay/core-vulkan/`); `overlay/metal/overlay.mm` is the kit's Metal copy and is not compiled here.

## The installer model

`installer/`, `tools/` and `mac/` adapt the kit scripts of NFSU2Deadware by LeoDeadware
(https://github.com/LeoDeadware/NFSU2Deadware, MIT, `LICENSES/MIT-NFSU2Deadware.txt`) by way of the series' ports
(`installer/` also from nfs-classics-ps1-recompile).
