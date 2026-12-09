#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The installer's build kit from a game-free release build: the runtime as a static library, no game code.

    python3 -I tools/kit.py <release build dir> <deps dir> <kit dir>

The kit dir becomes "Need for Speed Classics PC Installer.app/Contents/Resources/kit" (see tools/make_dmg.sh):

recomp/               the lifter (x86lift.py, x86scan.py, le.py, pe.py: Python, standard library) and the Capstone
                      module with its libcapstone.dylib (BSD-3-Clause; the lifter's decoder). All run on Apple's /usr/bin/python3.
games/<id>/           per game (the table the installer reads): game.json (title, the executable's name and the SHA-1s of
                      the builds the lifter is known to work with), the port's own C files (compiled with the lifted
                      code on the player's Mac), and the hooks files the lifter reads
runtime/, overlay/    the headers the lifted code, the loader (runtime/win32/main.c, compiled on the player's Mac) and the
                      game's files include
lib/                  libpc_runtime.a: x86 runtime, Win32 layer, host with its shaders, Dear ImGui overlay (strip -S: no paths)
Frameworks/           the app's libraries (SDL3 for the minimum macOS, MoltenVK), ad-hoc signed
tools/                ico_icon.py: the app icon from the player's disc
mac/                  import_disc.py, game_variant.py, build_game.sh, assemble_app.sh (copied by make_dmg.sh)

A game is added to the installer by adding games/<id>/ (game.json and its .c files); nothing here lists games.
The model comes from NFSU2Deadware (MIT, LICENSES/MIT-NFSU2Deadware.txt) by way of the kit's other ports.
"""
import glob
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
LIB = 'libpc_runtime.a'


def copy(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(src, dst)


def main(argv):
    build, deps, kit = (os.path.abspath(a) for a in argv[1:4])
    shutil.rmtree(kit, ignore_errors=True)
    for d in ('recomp', 'tools', 'games', 'lib', 'Frameworks'):
        os.makedirs(os.path.join(kit, d))
    for f in glob.glob(os.path.join(ROOT, 'recomp', '*.py')):
        shutil.copy2(f, os.path.join(kit, 'recomp'))
    shutil.copytree(os.path.join(deps, 'python', 'capstone'), os.path.join(kit, 'recomp', 'capstone'),
                    ignore=shutil.ignore_patterns('__pycache__', '*.pyc'))
    shutil.copy2(os.path.join(ROOT, 'tools', 'ico_icon.py'), os.path.join(kit, 'tools'))
    for g in sorted(glob.glob(os.path.join(ROOT, 'games', '*', 'game.json'))):
        src = os.path.dirname(g)
        dst = os.path.join(kit, 'games', os.path.basename(src))
        os.makedirs(dst)
        for n in sorted(os.listdir(src)):
            if n == 'game.json' or (n.startswith('hooks') and n.endswith('.txt')) or n.endswith(('.c', '.h')):
                shutil.copy2(os.path.join(src, n), dst)
    for h in sorted(glob.glob(os.path.join(ROOT, 'runtime', '**', '*.h'), recursive=True)):
        copy(h, os.path.join(kit, os.path.relpath(h, ROOT)))
    copy(os.path.join(ROOT, 'runtime', 'win32', 'main.c'), os.path.join(kit, 'runtime', 'win32', 'main.c'))
    for h in sorted(glob.glob(os.path.join(ROOT, 'overlay', '*.h'))):
        copy(h, os.path.join(kit, 'overlay', os.path.basename(h)))
    out = os.path.join(kit, 'lib', LIB)
    shutil.copy2(os.path.join(build, LIB), out)
    subprocess.run(['strip', '-S', out], check=True)   # no debug information: no build paths
    for name in ('libSDL3.0.dylib', 'libMoltenVK.dylib'):
        out = os.path.join(kit, 'Frameworks', name)
        shutil.copy2(os.path.realpath(os.path.join(deps, 'lib', name)), out)
        os.chmod(out, 0o755)
        subprocess.run(['install_name_tool', '-id', '@rpath/' + name, out], check=True, capture_output=True)
        subprocess.run(['codesign', '--force', '--sign', '-', out], check=True, capture_output=True)
    print('kit: %s' % kit)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
