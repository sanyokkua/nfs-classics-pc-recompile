# Where the code of others comes from

This port holds no other project's runtime, translator or game engine, so there is no upstream tree and no patch set. The translator, the
Windows layer, the settings menu and the installer are the porting kit's shared code; `kit.lock` names the commit and every file.

| Part | Where | From |
|---|---|---|
| Decoding of the Windows program | used by `tools/recomp`, not in this repository | [Capstone](https://github.com/capstone-engine/capstone) 5.0.9, the published arm64 wheel, unchanged |
| Libraries and fonts | `overlay/`, `tools/build_deps.sh` | their authors: [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md) |

Unicorn is used only by the developer test `engine/pc/tests/x87_difftest.py`; it is not in the repository or the installer.
