# Licenses

One license text per dependency, named `<Project>-<License>.txt`. The installer copies this folder into the kit
(`Contents/Resources/kit/licenses/`), so a player who has the app has every text. When a dependency is added, add its text
here and a row to `THIRD_PARTY_NOTICES.md`; when one is removed, remove both.

| File | For | Used by |
|---|---|---|
| `GPL-3.0.txt` | the GNU General Public License v3 (same text as `COPYING`) | this project |
| `MIT-imgui.txt` | Dear ImGui by Omar Cornut | the settings menu (`overlay/third_party/imgui`) |
| `Apache-2.0-Roboto.txt` | Roboto Medium, the build shipped in Dear ImGui's [`misc/fonts`](https://github.com/ocornut/imgui/tree/master/misc/fonts) (Apache License 2.0; `overlay/fonts/LICENSE-Apache-2.0.txt` is the same text) | the settings menu's font |
| `Zlib-SDL3.txt` | SDL3 | window, input, sound (`libSDL3.0.dylib` in the app) |
| `Apache-2.0-MoltenVK.txt` | MoltenVK by the Khronos Group | Vulkan on Metal (`libMoltenVK.dylib` in the app) |
| `BSD-3-Clause-Capstone.txt` | Capstone by Nguyen Anh Quynh | the lifter's x86 decoder (kit) |
| `MIT-NFSU2Deadware.txt` | NFSU2Deadware by LeoDeadware | the installer model: kit builder, disc import, build and icon scripts |

No part of the kit is LGPL, so no source archive is published next to the DMG.
