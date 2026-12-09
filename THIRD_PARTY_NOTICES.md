# Third-party notices

Need for Speed Classics PC for Mac (GPL-3.0-or-later, `COPYING`) is built on the work below. The installer ships each one's license text in
`Contents/Resources/kit/licenses/`. One license text per dependency is in `LICENSES/` (see `LICENSES/README.md`).

| Project | What it gives | Where | License |
|---|---|---|---|
| This repository's own x86 runtime and Win32 layer | the runtime: x86 CPU state and memory, Windows kernel, user, DirectDraw, DirectSound and WinMM calls, the host (window, input, sound, Vulkan picture) | `runtime/` | GPL-3.0-or-later |
| This repository's own x86 lifter | the game's program as C | `recomp/`, the kit's `recomp/` | GPL-3.0-or-later |
| [Capstone](https://github.com/capstone-engine/capstone) 5.0.9 by Nguyen Anh Quynh | the lifter's x86 decoder (the published arm64 wheel: its Python module and `libcapstone.dylib`, unchanged) | the kit's `recomp/capstone/` | BSD-3-Clause (`LICENSES/BSD-3-Clause-Capstone.txt`) |
| [NFSU2Deadware](https://github.com/LeoDeadware/NFSU2Deadware) by LeoDeadware | the installer model: kit builder, disc import, build and icon scripts | `installer/`, `tools/`, `mac/` | MIT (`LICENSES/MIT-NFSU2Deadware.txt`) |
| [Dear ImGui](https://github.com/ocornut/imgui) 1.92.9 by Omar Cornut | the settings menu's drawing (Metal or Vulkan backend) | `overlay/third_party/imgui` | MIT (`LICENSES/MIT-imgui.txt`) |
| [Roboto](https://fonts.google.com/specimen/Roboto) Medium, the copy shipped in Dear ImGui's [`misc/fonts`](https://github.com/ocornut/imgui/tree/master/misc/fonts) (byte-identical) | the settings menu's font, compiled in | `overlay/fonts` | Apache-2.0 (`LICENSES/Apache-2.0-Roboto.txt`) |
| [SpeedBreaker](https://github.com/SpeedBreakerProject) by project(u) | the settings menu's design (pages, rows, controller first, Quit Game) | `overlay/` (written for the series' ports) | GPL-3.0-or-later |
| [SDL3](https://github.com/libsdl-org/SDL) 3.4.20 | window, input, gamepads, sound | `libSDL3.0.dylib` in the app (built for macOS 15 by `tools/build_deps.sh`) | Zlib (`LICENSES/Zlib-SDL3.txt`) |
| [MoltenVK](https://github.com/KhronosGroup/MoltenVK) by the Khronos Group | Vulkan on Metal (the picture, post effects and the settings menu); loaded at run time | `libMoltenVK.dylib` in the app (Homebrew's build, version in the kit's `licenses/README-deps.txt`) | Apache-2.0 (`LICENSES/Apache-2.0-MoltenVK.txt`) |
