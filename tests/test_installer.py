# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""The installer's own parts with a small stand-in game (no game data): the probe, the copy step, the build and app steps, and the DMG check."""
import hashlib
import importlib.util
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.join(os.path.dirname(os.path.realpath(__file__)), "..")
PY = "/usr/bin/python3"
sha1 = lambda b: hashlib.sha1(b).hexdigest()
PROGRAM, OTHER, PROTECTED, MODULE = b"MZ the stand-in program", b"MZ a variant", b"MZ a protected program", b"MZ a module"
GAME = {"id": "one", "title": "Game One: Special (PC)", "bundle_id": "org.example.one", "frameworks": ["libSDL3.0.dylib"], "exe": "ONE.EXE", "exe_sha1": [sha1(PROGRAM)],
        "modules": [{"file": "Drivers/sound.dll", "base": "0x10800000", "table": "snd", "sha1": sha1(MODULE)}], "icon": "ONE.ICO",
        "variants": [{"name": "Patch", "exe": "one2.exe", "exe_sha1": [sha1(OTHER)], "define": "ONE_PATCH"}],
        "protected_exes": {"ONE.ICD": [sha1(PROTECTED)]}, "cd_data": [{"path": "Data/Movies", "what": "the movies"}], "data_files": ["*.viv", "*.exe"]}
LIFTER = b"""import os, sys
out = sys.argv[2]
module = "--table" in sys.argv
for n in range(1 if module else 3):
    open(out if module else out.replace("rec.c", "rec_%d.c" % n), "w").write("int %s%d;" % ("m" if module else "f", n))
"""
ICO = struct.pack("<HHH", 0, 1, 1) + struct.pack("<BBBBHHII", 32, 32, 0, 0, 1, 32, 40 + 32 * 32 * 4 + 128, 22) + struct.pack("<IiiHHIIiiII", 40, 32, 64, 1, 32, 0, 0, 0, 0, 0, 0) + \
    b"\x20\x40\x80\xff" * 1024 + b"\0" * 128


def write(path, data=b"x"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def read(path):
    with open(path, "rb") as f:
        return f.read()


class Base(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory(prefix="pc installer's ")       # a space and an apostrophe, as a player's folders may have
        self.addCleanup(t.cleanup)
        self.t = os.path.realpath(t.name)
        self.kit = os.path.join(self.t, "kit")
        for src, to in (("installer/probe.py", "bin/probe"), ("installer/install_steps.sh", "bin/install_steps.sh"), ("mac/import_disc.py",) * 2, ("mac/game_variant.py",) * 2,
                        ("mac/assemble_app.sh",) * 2, ("mac/build_game.sh",) * 2, ("tools/ico_icon.py",) * 2, ("VERSION",) * 2):
            os.makedirs(os.path.dirname(os.path.join(self.kit, to)), exist_ok=True)
            shutil.copy(os.path.join(ROOT, src), os.path.join(self.kit, to))
        write(os.path.join(self.kit, "games/one/game.json"), json.dumps(GAME).encode())
        self.data = os.path.join(self.t, "player folder", "game")

    def folder(self, name="copy", **files):
        top = os.path.join(self.t, name)
        for rel, content in files.items():
            write(os.path.join(top, rel), content)
        return top

    def game(self, name="copy"):
        return self.folder(name, **{"Game Files/ONE.EXE": PROGRAM, "Game Files/drivers/SOUND.DLL": MODULE, "Game Files/One.ico": ICO, "Game Files/Data/cars.viv": b"cars"})

    def disc(self, name, **files):
        top = self.folder(name.replace("/", " ") + " files", **files)       # not inside the copy itself
        subprocess.run(["hdiutil", "makehybrid", "-quiet", "-iso", "-joliet", "-o", os.path.join(self.t, name), top], check=True)
        return os.path.join(self.t, name)


class Probe(Base):
    def ask(self, path):
        r = subprocess.run([PY, "-IB", os.path.join(self.kit, "bin/probe"), path], capture_output=True, text=True)
        self.assertEqual((r.returncode, r.stderr), (0, ""))
        a = json.loads(r.stdout)
        self.assertTrue(a["verdict"] == "ok" or a["message"])
        return a

    def verdict(self, path):
        a = self.ask(path)
        return a["verdict"], a["game_id"]

    def test_verdicts(self):
        self.assertEqual(self.verdict(self.game()), ("ok", "one"))
        self.assertEqual(self.verdict(self.disc("one.iso", **{"ONE.EXE": PROGRAM})), ("ok", "one"))
        self.assertEqual(self.ask(self.folder("v", **{"ONE2.EXE": OTHER}))["edition"].split(",")[0], "Patch")
        self.assertEqual(self.verdict(self.folder("p", **{"ONE.ICD": PROTECTED, "ONE.EXE": b"its loader"})), ("wrong_edition", "one"))
        self.assertEqual(self.verdict(self.folder("u", **{"ONE.EXE": b"unknown"})), ("wrong_edition", ""))
        self.assertEqual(self.verdict(self.folder("n", **{"README.TXT": b""})), ("wrong_game", ""))
        self.assertEqual(self.verdict(os.path.join(self.kit, "VERSION")), ("unreadable", ""))
        self.assertEqual(self.verdict(os.path.join(self.t, "gone.iso")), ("unreadable", ""))

    def test_what_a_copy_lacks_is_said(self):
        self.assertIn("without the movies", self.ask(self.game())["edition"])
        self.disc("copy/one.iso", **{"ONE.ICD": PROTECTED, "DATA/MOVIES/A.VIV": b"movie"})
        a = self.ask(os.path.join(self.t, "copy"))
        self.assertEqual((a["verdict"], a["edition"]), ("ok", "ONE.EXE"))


class Steps(Base):
    """The whole install script; the lifter and the runtime are stand-ins, the compiler is the real one."""
    def setUp(self):
        super().setUp()
        self.app = os.path.join(self.t, "Apps", "One.app")
        os.makedirs(os.path.dirname(self.app))
        write(os.path.join(self.kit, "recomp/x86lift.py"), LIFTER)
        write(os.path.join(self.kit, "engine/pc/win32/main.c"), b"int answer(void); int main(void) { return answer(); }")
        write(os.path.join(self.kit, "games/one/one.c"), b"#ifdef ONE_PATCH\nint answer(void) { return 8; }\n#else\nint answer(void) { return 7; }\n#endif\n")
        os.makedirs(os.path.join(self.kit, "lib"))
        os.makedirs(os.path.join(self.kit, "Frameworks"))
        subprocess.run(["xcrun", "clang", "-c", "-x", "c", "/dev/null", "-o", os.path.join(self.t, "none.o")], check=True)
        subprocess.run(["ar", "rcs", os.path.join(self.kit, "lib/libpc_runtime.a"), os.path.join(self.t, "none.o")], check=True, capture_output=True)
        subprocess.run(["xcrun", "clang", "-dynamiclib", "-x", "c", "/dev/null", "-install_name", "@rpath/libSDL3.0.dylib", "-o",
                        os.path.join(self.kit, "Frameworks/libSDL3.0.dylib")], check=True)

    def install(self, mode, source=""):
        env = dict(os.environ, PORT_SOURCE=source, PORT_APP=self.app, PORT_DATA=self.data, PORT_SAVES=os.path.dirname(self.data) + "/save", PORT_LOGS=self.t + "/logs",
                   PORT_KIT=self.kit, PORT_WORK=self.data + "/work", PORT_MODE=mode, PORT_JOBS="2", PORT_GAME="one")
        r = subprocess.run(["/bin/bash", os.path.join(self.kit, "bin/install_steps.sh")], env=env, capture_output=True, text=True)
        return r.returncode, r.stdout, r.stderr

    def played(self):
        return subprocess.run([os.path.join(self.app, "Contents/MacOS/one")]).returncode

    def test_install_rebuild_reinstall(self):
        source = self.game()
        self.disc("copy/one.iso", **{"ONE.ICD": PROTECTED, "DATA/MOVIES/A.VIV": b"movie"})
        code, out, err = self.install("install", source)
        self.assertEqual(code, 0, out + err)
        for step in ("clt", "disc", "copy", "translate", "compile", "app", "finish"):
            self.assertIn("DONE " + step, out)
        self.assertEqual(self.played(), 7)
        self.assertTrue(os.path.isfile(os.path.join(self.app, "Contents/Resources/one.icns")), err)
        self.assertEqual(read(os.path.join(self.data, "Data/Movies/A.VIV")), b"movie")
        self.assertEqual([n for n in os.listdir(self.data) if n.endswith((".iso", ".ICD")) or n == "work"], [])
        self.assertEqual(os.listdir(os.path.dirname(self.data)), ["game"])
        shutil.rmtree(self.app)
        code, out, err = self.install("rebuild")
        self.assertEqual((code, self.played()), (0, 7), out + err)
        shutil.rmtree(source)                       # reinstall without the first copy uses the installed files
        code, out, err = self.install("reinstall", source)
        self.assertEqual((code, self.played()), (0, 7), out + err)

    def test_a_variant_gets_its_definition(self):
        code, out, err = self.install("install", self.folder("v", **{"ONE2.EXE": OTHER, "drivers/sound.dll": MODULE}))
        self.assertEqual((code, self.played()), (0, 8), out + err)
        self.assertIn("LOG This copy does not hold the movies", out)

    def fails(self, words, source):
        code, out, err = self.install("install", source)
        errors = [l for l in out.splitlines() if l.startswith("ERROR ")]
        self.assertEqual((code, len(errors)), (1, 1), out + err)
        self.assertIn(words, errors[0])
        self.assertFalse(os.path.exists(self.app))

    def test_refusals(self):
        self.fails("copy protection", self.folder("p", **{"ONE.ICD": PROTECTED}))
        self.fails("sound.dll", self.folder("m", **{"ONE.EXE": PROGRAM, "Drivers/sound.dll": b"another"}))
        shutil.rmtree(self.data)
        write(os.path.join(self.data, "mine.txt"), b"mine")
        self.fails("other files", self.game())
        self.assertEqual(os.listdir(self.data), ["mine.txt"])

    def test_code_that_does_not_compile(self):
        write(os.path.join(self.kit, "games/one/one.c"), b"no C at all")
        self.fails("Compiling", self.game())


class Dmg(Base):
    def test_the_check_sees_game_files(self):
        spec = importlib.util.spec_from_file_location("dmg_check", os.path.join(ROOT, "tests/dmg_no_game_code.py"))
        check = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(check)
        program = b"MZ".ljust(1024) + b"".join(hashlib.sha256(b"%d" % i).digest() for i in range(4096))
        game = self.folder("imported", **{"ONE.EXE": program, "Data/cars.dat": b"cars" * 40})
        clean = {"README.txt": b"nothing of the game", "kit/one.c": b"f_00401000 f_00402000"}
        self.assertEqual(check.check(self.folder("clean", **clean), [game], [GAME]), [])
        for name, content in (("a.viv", b""), ("rec_table.c", b""), ("x.txt", b"cars" * 40), ("lib.a", b"--" + program[5000:60000]), ("b.c", b" ".join(b"f_00%06x" % i for i in range(60))),
                              ("c.txt", os.path.expanduser("~").encode())):
            with self.subTest(name):
                self.assertEqual(len(check.check(self.folder("bad " + name, **{name: content}), [game], [GAME])), 1)
        svg = b'<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024"><rect width="1024" height="1024" fill="%s"/></svg>'
        path = "One - Installer 1.0.app/Contents/Resources/icon.icns"
        port, icon = self.folder("port", **{"installer/icon.svg": svg % b"blue"}), self.folder("icon", **{path: b"another"})
        self.assertEqual(len(check.check(icon, [game], [GAME], port)), 1)
        subprocess.run(["/bin/bash", os.path.join(ROOT, "installer/dmg/make_icon.sh"), os.path.join(port, "installer/icon.svg"), os.path.join(icon, path)], check=True)
        self.assertEqual(check.check(icon, [game], [GAME], port), [])


if __name__ == "__main__":
    unittest.main()
