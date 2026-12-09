#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Import the player's copy of one of the games in this repo: a disc image or an already installed game folder.

    import_disc.py <image.iso|image.cue|image.bin|game folder> <player root> [--expect <game id>] [--progress <file>] [--stage]
                   [--cd <disc image>]

Finds which game it is (games/*/game.json: the main executable's name and the SHA-1s of the builds the lifter is known to
work with), copies every file to <player root>/<game title>/game/ (the folder the game's own app reads), and prints
"game=<id>" and "title=<title>" on stdout. The executable is checked after the copy; it is never changed.
A game folder is the one with the executable, or a folder holding it up to two levels down (a copy kept as
"NFS_5/Game Files"). An installed game leaves some data on its CD (game.json "cd_data": paths and what they are); what a
folder lacks of it is printed as "missing=<what>, <what>". "--cd <disc image>" takes that data from the game's disc
(checked to be the same game first: exit 6 when it is not, before anything is copied).
A disc image is an ISO 9660 data track (2048-byte sectors, or raw 2352/2336-byte ones; a .cue names its track file).
Exit codes (installer/install.sh): 0 ok, 3 not a disc image or game folder this importer reads, 4 not one of these
games, 5 one of these games but a build that is not supported (another executable, or an unknown SHA-1), 6 the --cd image
is not a disc of that game, 7 one of these games, but its only game program is a copy-protected one (game.json
"protected_exes"), which the port cannot recompile. A disc given with --cd may be such a copy: it is only read for data.
"--progress <file>" gets "N text" lines (N 3..30, the installer's progress file).
"--stage" leaves the copy in <player root>/<game title>/game.new and prints "staged=<that folder>": the installed game
folder stays as it is until the caller has built the game from the new copy and swaps it in.
Standard library only: it runs on Apple's /usr/bin/python3.
"""
import glob
import hashlib
import json
import os
import re
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import game_variant  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
GAMES = os.path.join(HERE, "..", "games")
SECTOR = 2048
JUNK = {".ds_store", "thumbs.db"}
LEFTOVERS = JUNK | {"vssver.scc"}               # files that do not count as data (EA's source-control files)


def manifests():
    out = []
    for p in sorted(glob.glob(os.path.join(GAMES, "*", "game.json"))):
        with open(p) as f:
            m = json.load(f)
        m["id"] = os.path.basename(os.path.dirname(p))
        out.append(m)
    return out


class Iso:
    """An ISO 9660 data track: (sector size, offset of the 2048 data bytes in a sector) found from the 'CD001' marker."""
    LAYOUTS = ((2048, 0), (2352, 16), (2352, 24), (2336, 8))

    def __init__(self, path):
        self.f = open(path, "rb")
        for size, off in self.LAYOUTS:
            self.f.seek(16 * size + off)
            if self.f.read(8)[1:6] == b"CD001":
                self.size, self.off = size, off
                break
        else:
            raise ValueError("no ISO 9660 volume descriptor")
        pvd = self.read(16, 1)
        root = pvd[156:190]
        self.root = (struct.unpack_from("<I", root, 2)[0], struct.unpack_from("<I", root, 10)[0])
        self.joliet = False
        # a Joliet supplementary descriptor (type 2, escape %/@ %/C %/E): its tree has the long names. It is used only
        # when the primary tree holds names cut to 8.3 with "~" (NFS Porsche Unleashed: GAMEDATA/SIMULA~1 is
        # GameData/Simulation), so discs read as before otherwise
        for k in range(17, 32):
            vd = self.read(k, 1)
            if vd[1:6] != b"CD001" or vd[0] == 255:
                break
            if vd[0] == 2 and vd[88:91] in (b"%/@", b"%/C", b"%/E"):
                jroot = vd[156:190]
                jroot = (struct.unpack_from("<I", jroot, 2)[0], struct.unpack_from("<I", jroot, 10)[0])
                if any("~" in rel for rel, _, _ in self.walk()):
                    self.root, self.joliet = jroot, True
                break

    def read(self, lba, n):
        """n 2048-byte sectors from lba."""
        out = []
        for k in range(n):
            self.f.seek((lba + k) * self.size + self.off)
            out.append(self.f.read(SECTOR))
        return b"".join(out)

    def walk(self, lba=None, length=None, prefix=""):
        """Every file as (path, lba, size), directories first-come; names without ';1', as the disc spells them."""
        if lba is None:
            lba, length = self.root
        data = self.read(lba, (length + SECTOR - 1) // SECTOR)
        p = 0
        while p < length:
            n = data[p]
            if n == 0:                              # a record never crosses a sector: padding up to the next one
                p = (p // SECTOR + 1) * SECTOR
                continue
            rec = data[p:p + n]
            p += n
            elba, esize = struct.unpack_from("<I", rec, 2)[0], struct.unpack_from("<I", rec, 10)[0]
            name = rec[33:33 + rec[32]]
            if name in (b"\0", b"\1"):
                continue
            name = (name.decode("utf-16-be", "replace") if self.joliet else name.decode("latin-1")).split(";")[0]
            if rec[25] & 2:
                yield from self.walk(elba, esize, prefix + name + "/")
            else:
                yield prefix + name, elba, esize

    def extract(self, lba, size, dst):
        with open(dst, "wb") as out:
            left = size
            while left > 0:
                n = min(left, 512 * SECTOR)
                nsec = (n + SECTOR - 1) // SECTOR
                out.write(self.read(lba, nsec)[:n])
                lba += nsec
                left -= n


def track_file(src):
    """The data track file of a .cue (its first FILE), else the file itself."""
    if src.lower().endswith(".cue"):
        with open(src, "r", errors="replace") as f:
            names = re.findall(r'FILE\s+"([^"]+)"', f.read())
        if not names:
            raise ValueError("the .cue names no track file")
        p = os.path.join(os.path.dirname(src), names[0])
        if not os.path.isfile(p):
            raise ValueError("the .cue names a track file that is missing next to it")
        return p
    return src


def sha1_of(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


PROTECTED = ("This copy's game program has copy protection, which this port cannot recompile. Use an unpacked copy, or"
             " one updated with a patch whose game program has no copy protection.")


def identify(files, known):
    """files: {upper-case top-level name: (sha1 function)}. Returns (game, None) or (game or None, (exit code, message));
    with exit code 7 (a copy-protected executable and no supported one) the game is its manifest."""
    sha_of = lambda name: files[name]()
    for m in known:
        seen = None
        for b in game_variant.builds(m):          # the build the port was made on, then the other builds it supports
            name = b["exe"].upper()
            if name in files:
                sha = sha_of(name)
                if sha in b["exe_sha1"]:
                    return b, None
                seen = seen or (b["exe"], sha)
        for name, shas in m.get("protected_exes", {}).items():   # recognised only to be refused
            if name.upper() in files and sha_of(name.upper()) in shas:
                return m, (7, PROTECTED)
        if seen:
            return None, (5, "%s is not a build this installer supports (SHA-1 %s)" % seen)
    for m in known:
        for other, what in m.get("other_exes", {}).items():
            if other.upper() in files:
                return None, (5, "this copy of %s has %s (%s), but this installer needs %s, which it does not have" %
                              (m["title"], other, what, m["exe"]))
    return None, (4, "none of the supported games' executables (%s) is there" % ", ".join(m["exe"] for m in known))


def game_folder(src, known):
    """The folder of a game folder the player picked that holds a known executable: itself, or one folder up to two
    levels down (only when exactly one does)."""
    names = {b["exe"].upper() for m in known for b in game_variant.builds(m)}
    names |= {o.upper() for m in known for o in list(m.get("other_exes", {})) + list(m.get("protected_exes", {}))}
    has = lambda d: any(n.upper() in names for n in os.listdir(d) if os.path.isfile(os.path.join(d, n)))
    if has(src):
        return src
    hits = []
    for d, dirs, _ in os.walk(src):
        dirs[:] = [x for x in dirs if x.lower() not in JUNK]
        if d != src and has(d):
            hits.append(d)
        if os.path.relpath(d, src).count(os.sep) >= 1:
            dirs[:] = []                        # two levels down at most
    return hits[0] if len(hits) == 1 else src


def disc_files(src):
    """(entries, {upper-case top-level name: sha1 function}, iso) of a disc image; ValueError/OSError when unreadable."""
    iso = Iso(track_file(src))
    entries = list(iso.walk())
    top = {}
    for rel, lba, size in entries:
        if "/" not in rel:
            top[rel.upper()] = (lambda lba=lba, size=size: lambda: hashlib.sha1(iso.read(lba, (size + SECTOR - 1) // SECTOR)[:size]).hexdigest())()
    return entries, top, iso


def has_data(path):
    """A file, or a folder with a file that is not a leftover (anywhere below)."""
    if os.path.isfile(path):
        return True
    for _, _, names in os.walk(path):
        if any(n.lower() not in LEFTOVERS for n in names):
            return True
    return False


def own_spelling(folder, rel):
    """rel under folder with each part spelled as the folder already spells it (the rest as given)."""
    p = folder
    for part in rel.split("/"):
        try:
            hit = next((n for n in os.listdir(p) if n.lower() == part.lower()), part)
        except OSError:
            hit = part
        p = os.path.join(p, hit)
    return p


def fill_cd_data(game, folder, cd):
    """Copies the files of game["cd_data"] that the folder lacks from the disc (entries, iso); returns their bytes."""
    entries, iso = cd
    done = 0
    for item in game.get("cd_data", []):
        want = item["path"].lower()
        for rel, lba, size in entries:
            r = rel.lower()
            if r != want and not r.startswith(want + "/"):
                continue
            dst = own_spelling(folder, rel)
            if os.path.isfile(dst):
                continue
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            iso.extract(lba, size, dst)
            done += size
    return done


def missing_cd_data(game, folder):
    """What of game["cd_data"] the folder has no data of."""
    out = []
    for item in game.get("cd_data", []):
        p = game_variant.find_file(folder, item["path"])
        if not (p and has_data(p)):
            out.append(item["what"])
    return out


def say(progress, n, text):
    if progress:
        with open(progress, "a") as f:
            f.write("%d %s\n" % (n, text))


def main(argv):
    if len(argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    src, root = argv[1], argv[2]
    expect = argv[argv.index("--expect") + 1] if "--expect" in argv else None
    progress = argv[argv.index("--progress") + 1] if "--progress" in argv else None
    stage = "--stage" in argv
    cd_src = argv[argv.index("--cd") + 1] if "--cd" in argv else None
    known = manifests()
    todo = []                                       # (relative path, copy function) in disc order
    if os.path.isdir(src):
        found = game_folder(src, known)
        if found != src:
            print("import: the game is in %s" % os.path.relpath(found, src), file=sys.stderr)
            src = found
        top = {}
        for d, dirs, names in os.walk(src):
            dirs[:] = [x for x in dirs if x.lower() not in JUNK]
            for n in names:
                if n.lower() in JUNK:
                    continue
                p = os.path.join(d, n)
                rel = os.path.relpath(p, src)
                todo.append((rel, os.path.getsize(p), (lambda p=p: lambda dst: shutil.copyfile(p, dst))()))
                if os.sep not in rel:
                    top[n.upper()] = (lambda p=p: lambda: sha1_of(p))()
        files = top
    else:
        if not os.path.isfile(src):
            print("import: no such file: %s" % src, file=sys.stderr)
            return 3
        try:
            entries, files, iso = disc_files(src)
        except Exception as e:
            print("import: not a disc image this importer reads (%s). Choose the .iso, or the .cue/.bin of a data track,"
                  " or the game's folder." % e, file=sys.stderr)
            return 3
        for rel, lba, size in entries:
            todo.append((rel, size, (lambda lba=lba, size=size: lambda dst: iso.extract(lba, size, dst))()))
    game, err = identify(files, known)
    if err:
        print("import: " + err[1], file=sys.stderr)
        return err[0]
    if expect and game["id"] != expect:
        print("import: this is %s, not %s" % (game["title"], expect), file=sys.stderr)
        return 4
    cd = None
    if cd_src:                                      # the disc for the data the folder lacks: the same game, any build
        try:
            entries, top, iso = disc_files(cd_src)
            disc_game, err = identify(top, known)
            if err and err[0] == 7:                 # a copy-protected disc: its data is fine, its program is not used
                err = None
        except Exception as e:
            disc_game, err = None, (3, str(e))
        if err or disc_game["id"] != game["id"]:
            print("import: %s is not a disc of %s (%s)" % (cd_src, game["title"], err[1] if err else disc_game["title"]),
                  file=sys.stderr)
            return 6
        cd = (entries, iso)
    dest = os.path.join(root, game["title"], "game")
    tmp = dest + ".new"
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(tmp)
    total = max(1, sum(s for _, s, _ in todo))
    done = last = 0
    try:
        for rel, size, copy in todo:
            dst = os.path.join(tmp, rel)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            copy(dst)
            done += size
            if done * 27 // total != last:
                last = done * 27 // total
                say(progress, 3 + last, "Copying the game's files (%d MB of %d MB)" % (done >> 20, total >> 20))
    except OSError as e:
        shutil.rmtree(tmp, ignore_errors=True)
        print("import: copying failed: %s" % e, file=sys.stderr)
        return 1
    # the executable after the copy, by its own spelling in the copy
    exe = next((os.path.join(tmp, n) for n in os.listdir(tmp) if n.upper() == game["exe"].upper()), None)
    if exe is None or sha1_of(exe) not in game["exe_sha1"]:
        shutil.rmtree(tmp, ignore_errors=True)
        print("import: %s did not copy correctly" % game["exe"], file=sys.stderr)
        return 1
    if exe != os.path.join(tmp, game["exe"]):
        os.rename(exe, os.path.join(tmp, game["exe"]))
    if cd:
        say(progress, 30, "Copying the movies and music from the disc image")
        try:
            print("import: %d MB from the disc image" % (fill_cd_data(game, tmp, cd) >> 20), file=sys.stderr)
        except OSError as e:
            shutil.rmtree(tmp, ignore_errors=True)
            print("import: copying from the disc image failed: %s" % e, file=sys.stderr)
            return 1
    missing = missing_cd_data(game, tmp)
    if stage:
        print("staged=%s" % tmp)
    else:
        shutil.rmtree(dest, ignore_errors=True)
        os.rename(tmp, dest)
    print("game=%s" % game["id"])
    print("title=%s" % game["title"])
    if game.get("variant"):
        print("variant=%s" % game["variant"])
    if missing:
        print("missing=%s" % ", ".join(missing))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
