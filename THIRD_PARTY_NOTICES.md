# Third-party notices

Need for Speed Classics PC for Mac (MIT, `LICENSE`) is built on the work below. The installer ships each one's license text in
`Contents/Resources/kit/licenses/`. One license text per dependency is in `LICENSES/` (see `LICENSES/README.md`).

| Project | What it gives | Where | License |
|---|---|---|---|
| [Capstone](https://github.com/capstone-engine/capstone) 5.0.9 by Nguyen Anh Quynh | the lifter's x86 decoder (the published arm64 wheel: its Python module and `libcapstone.dylib`, unchanged) | `tools/recomp/x86lift.py` uses it; in the installer's kit | BSD-3-Clause (`LICENSES/BSD-3-Clause-Capstone.txt`) |
| [Dear ImGui](https://github.com/ocornut/imgui) 1.92.9 by Omar Cornut | the settings menu's drawing (Metal backend). It holds [stb](https://github.com/nothings/stb) by Sean Barrett and the Proggy fonts by Tristan Grimmer and Disco Hello (MIT) | `overlay/third_party/imgui` | MIT (`LICENSES/MIT-imgui.txt`, `LICENSES/MIT-stb.txt`, `LICENSES/MIT-proggy.txt`) |
| [Roboto](https://fonts.google.com/specimen/Roboto) Medium, the copy shipped in Dear ImGui's [`misc/fonts`](https://github.com/ocornut/imgui/tree/master/misc/fonts) (byte-identical) | the settings menu's font, compiled in | `overlay/fonts` | Apache-2.0 (`LICENSES/Apache-2.0-Roboto.txt`) |
| [SDL3](https://github.com/libsdl-org/SDL) 3.4.16 | window, input, gamepads, sound | `tools/build_deps.sh` builds it; `libSDL3.0.dylib` in the app | Zlib (`LICENSES/Zlib-SDL3.txt`) |
