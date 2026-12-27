# Licenses

One license text per dependency, named `<License>-<Project>.txt`. The installer copies this folder into the kit
(`Contents/Resources/kit/licenses/`), so whoever has the installer has every text. When a dependency is added, add its text
here and a row to `THIRD_PARTY_NOTICES.md`; when one is removed, remove both.

| File | For | Used by |
|---|---|---|
| `MIT-imgui.txt` | Dear ImGui by Omar Cornut | the settings menu (`overlay/third_party/imgui`) |
| `MIT-stb.txt` | stb by Sean Barrett, inside Dear ImGui | the settings menu (`overlay/third_party/imgui`) |
| `MIT-proggy.txt` | the fonts ProggyClean and ProggyForever by Tristan Grimmer and Disco Hello, inside Dear ImGui | the settings menu (`overlay/third_party/imgui`) |
| `MIT.txt` | this project's own code and the porting kit's (MIT, same text as `LICENSE`) | this project |
| `Apache-2.0-Roboto.txt` | Roboto Medium, the build shipped in Dear ImGui's [`misc/fonts`](https://github.com/ocornut/imgui/tree/master/misc/fonts) (Apache License 2.0; `overlay/fonts/LICENSE-Apache-2.0.txt` is the same text) | the settings menu's font |
| `Zlib-SDL3.txt` | SDL3 | window, input, sound (`libSDL3.0.dylib` in the app) |
| `BSD-3-Clause-Capstone.txt` | Capstone by Nguyen Anh Quynh | the lifter's x86 decoder (kit) |

No part of the kit is LGPL, so no source archive is published next to the DMG.
