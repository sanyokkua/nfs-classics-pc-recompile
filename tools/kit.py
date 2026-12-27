#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""The installer's build kit from a game-free release build: the runtime as a static library, no game code.

    python3 -IB tools/kit.py <release build dir> <deps dir> <kit dir>

bin/                  the installer's two programs: probe, install_steps.sh
mac/                  what install_steps.sh runs: the import, the build, the app
recomp/               the lifter, and the Capstone module it decodes with (from .venv); both run on Apple's /usr/bin/python3
tools/ico_icon.py     the app icon from the player's files
games/<id>/           game.json (the check, the app), hooks*.txt (addresses only) and the port's own C files (compiled with the lifted code
                      on the player's Mac). A game is in the installer when it has a game.json here and an entry in installer/installer.json
engine/pc, overlay/   the headers that code includes, and the loader (win32/main.c)
lib/libpc_runtime.a   the runtime
Frameworks/           the app's libraries (SDL3 for the minimum macOS)
"""
import glob
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
CAPSTONE = '5.0.9'


def copy(rel, kit, to=None):
    dst = os.path.join(kit, to or rel)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(os.path.join(ROOT, rel), dst)


def copy_capstone(kit):
    venv = os.environ.get('NFSPC_VENV') or os.path.join(ROOT, '.venv')
    found = glob.glob(os.path.join(glob.escape(venv), 'lib', 'python3*', 'site-packages', 'capstone-%s.dist-info' % CAPSTONE))
    if not found:
        sys.exit("capstone %s is not in %s (python3 -m venv .venv && .venv/bin/pip install 'capstone==%s')" % (CAPSTONE, venv, CAPSTONE))
    shutil.copytree(os.path.join(os.path.dirname(found[0]), 'capstone'), os.path.join(kit, 'recomp', 'capstone'),
                    ignore=shutil.ignore_patterns('__pycache__', '*.pyc', 'include'))


def main(argv):
    build, deps, kit = (os.path.abspath(a) for a in argv[1:4])
    shutil.rmtree(kit, ignore_errors=True)
    copy('installer/probe.py', kit, 'bin/probe')
    copy('installer/install_steps.sh', kit, 'bin/install_steps.sh')
    for n in ('import_disc.py', 'game_variant.py', 'build_game.sh', 'assemble_app.sh'):
        copy('mac/' + n, kit)
    copy('VERSION', kit)
    copy('tools/ico_icon.py', kit)
    for f in glob.glob(os.path.join(ROOT, 'tools', 'recomp', '*.py')):
        copy(os.path.relpath(f, ROOT), kit, 'recomp/' + os.path.basename(f))
    copy_capstone(kit)
    with open(os.path.join(ROOT, 'installer', 'installer.json')) as f:
        games = [g['id'] for g in json.load(f)['games']]
    for g in games:
        src = os.path.join(ROOT, 'games', g)
        for n in sorted(os.listdir(src)):
            if n == 'game.json' or (n.startswith('hooks') and n.endswith('.txt')) or n.endswith(('.c', '.h')):
                copy(os.path.join('games', g, n), kit)
    for h in glob.glob(os.path.join(ROOT, 'engine', 'pc', '**', '*.h'), recursive=True) + glob.glob(os.path.join(ROOT, 'overlay', '*.h')):
        copy(os.path.relpath(h, ROOT), kit)
    copy('engine/pc/win32/main.c', kit)
    lib = os.path.join(kit, 'lib', 'libpc_runtime.a')
    os.makedirs(os.path.dirname(lib))
    shutil.copy2(os.path.join(build, 'libpc_runtime.a'), lib)
    subprocess.run(['strip', '-S', lib], check=True)       # no debug information: no build paths
    sdl = os.path.join(kit, 'Frameworks', 'libSDL3.0.dylib')
    os.makedirs(os.path.dirname(sdl))
    shutil.copy2(os.path.realpath(os.path.join(deps, 'lib', 'libSDL3.0.dylib')), sdl)
    os.chmod(sdl, 0o755)
    subprocess.run(['install_name_tool', '-id', '@rpath/libSDL3.0.dylib', sdl], check=True, capture_output=True)
    subprocess.run(['codesign', '--force', '--sign', '-', sdl], check=True, capture_output=True)
    print('kit: %s (%s)' % (kit, ', '.join(games)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
