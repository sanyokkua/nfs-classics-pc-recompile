# SPDX-License-Identifier: GPL-3.0-or-later
"""mac/import_disc.py with a made-up game: a folder whose game sits in a subfolder, the data an installed game leaves on
its CD ("cd_data"), and that data taken from a disc image (an ISO made with hdiutil). Run: python3 tests/import_disc_test.py"""
import contextlib
import hashlib
import io
import json
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'mac'))
import import_disc  # noqa: E402

EXE = b"made-up game executable"
DISC_EXE = b"made-up game executable, CD build"
PROTECTED_EXE = b"made-up copy-protected game program"


def write(path, data=b"x"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def setup(tmp):
    games = os.path.join(tmp, "games")
    write(os.path.join(games, "fake", "game.json"), json.dumps({
        "title": "Fake Game", "exe": "GAME.EXE", "exe_sha1": [hashlib.sha1(EXE).hexdigest()],
        "variants": [{"name": "CD", "exe": "GAMECD.EXE", "exe_sha1": [hashlib.sha1(DISC_EXE).hexdigest()]}],
        "cd_data": [{"path": "Data/Movies", "what": "the movies"}, {"path": "Data/Music/SONGS.VIV", "what": "the music"}],
        "protected_exes": {"GAME.ICD": [hashlib.sha1(PROTECTED_EXE).hexdigest()]},
    }).encode())
    import_disc.GAMES = games
    # an installed game, copied into "Game Files" of the folder the player picks; the CD's folders only as empty
    # leftovers (a source-control file, as in NFS Porsche Unleashed's GameData\Music)
    folder = os.path.join(tmp, "NFS_X")
    write(os.path.join(folder, "Game Files", "GAME.EXE"), EXE)
    write(os.path.join(folder, "Game Files", "Data", "Cars.viv"))
    write(os.path.join(folder, "Game Files", "Data", "Music", "vssver.scc"))
    # the disc: the CD build and every file
    disc = os.path.join(tmp, "disc")
    write(os.path.join(disc, "GAMECD.EXE"), DISC_EXE)
    write(os.path.join(disc, "DATA", "CARS.VIV"))
    write(os.path.join(disc, "DATA", "MOVIES", "INTRO.MAD"), b"movie")
    write(os.path.join(disc, "DATA", "MUSIC", "SONGS.VIV"), b"music")
    iso = os.path.join(tmp, "disc.iso")
    subprocess.run(["hdiutil", "makehybrid", "-quiet", "-iso", "-joliet", "-o", iso, disc], check=True)
    return folder, iso


def run(*argv):
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()) as err:
        code = import_disc.main(["import_disc.py", *argv])
    return code, out.getvalue(), err.getvalue()


def test_folder_in_a_subfolder_and_missing_cd_data():
    with tempfile.TemporaryDirectory() as tmp:
        folder, _ = setup(tmp)
        code, out, err = run(folder, os.path.join(tmp, "root"))
        assert code == 0, err
        game = os.path.join(tmp, "root", "Fake Game", "game")
        assert os.path.isfile(os.path.join(game, "GAME.EXE")) and os.path.isfile(os.path.join(game, "Data", "Cars.viv"))
        assert "game=fake" in out
        assert "missing=the movies, the music" in out, out


def test_folder_with_the_disc_image_fills_the_cd_data():
    with tempfile.TemporaryDirectory() as tmp:
        folder, iso = setup(tmp)
        code, out, err = run(folder, os.path.join(tmp, "root"), "--cd", iso)
        assert code == 0, err
        game = os.path.join(tmp, "root", "Fake Game", "game")
        with open(os.path.join(game, "Data", "Movies", "INTRO.MAD"), "rb") as f:
            assert f.read() == b"movie"
        with open(os.path.join(game, "Data", "Music", "SONGS.VIV"), "rb") as f:   # into the folder's own spelling
            assert f.read() == b"music"
        assert not os.path.exists(os.path.join(game, "GAMECD.EXE"))   # only the CD data, not the disc's build
        assert "missing=" not in out and "variant=" not in out, out


def test_the_disc_image_alone_has_everything():
    with tempfile.TemporaryDirectory() as tmp:
        _, iso = setup(tmp)
        code, out, err = run(iso, os.path.join(tmp, "root"))
        assert code == 0, err
        assert "variant=CD" in out and "missing=" not in out, out


def test_a_wrong_disc_image_is_refused_before_anything_is_copied():
    with tempfile.TemporaryDirectory() as tmp:
        folder, _ = setup(tmp)
        other = os.path.join(tmp, "other")
        write(os.path.join(other, "README.TXT"))
        iso = os.path.join(tmp, "other.iso")
        subprocess.run(["hdiutil", "makehybrid", "-quiet", "-iso", "-joliet", "-o", iso, other], check=True)
        code, out, err = run(folder, os.path.join(tmp, "root"), "--cd", iso)
        assert code == 6, (code, err)
        assert not os.path.exists(os.path.join(tmp, "root", "Fake Game")), "nothing copied"


def test_a_folder_without_the_game_says_so():
    with tempfile.TemporaryDirectory() as tmp:
        setup(tmp)
        empty = os.path.join(tmp, "empty")
        write(os.path.join(empty, "a", "b", "c", "GAME.EXE"), EXE)   # deeper than the importer looks
        code, _, _ = run(empty, os.path.join(tmp, "root"))
        assert code == 4


def test_a_copy_with_only_a_copy_protected_program_is_refused():
    with tempfile.TemporaryDirectory() as tmp:
        setup(tmp)
        prot = os.path.join(tmp, "protected", "Game")
        write(os.path.join(prot, "GAME.ICD"), PROTECTED_EXE)
        write(os.path.join(prot, "GAME.EXE"), b"its loader")    # another GAME.EXE than the supported one
        code, _, err = run(os.path.dirname(prot), os.path.join(tmp, "root"))
        assert code == 7, (code, err)
        assert "copy protection" in err, err
        assert not os.path.exists(os.path.join(tmp, "root", "Fake Game")), "nothing copied"


def test_a_supported_program_beside_a_copy_protected_one_is_taken():
    with tempfile.TemporaryDirectory() as tmp:
        folder, _ = setup(tmp)
        write(os.path.join(folder, "Game Files", "GAME.ICD"), PROTECTED_EXE)
        code, out, err = run(folder, os.path.join(tmp, "root"))
        assert code == 0, err
        assert "game=fake" in out


def test_a_copy_protected_disc_still_gives_its_cd_data():
    with tempfile.TemporaryDirectory() as tmp:
        folder, _ = setup(tmp)
        disc = os.path.join(tmp, "pdisc")
        write(os.path.join(disc, "GAME.ICD"), PROTECTED_EXE)
        write(os.path.join(disc, "DATA", "MOVIES", "INTRO.MAD"), b"movie")
        write(os.path.join(disc, "DATA", "MUSIC", "SONGS.VIV"), b"music")
        iso = os.path.join(tmp, "pdisc.iso")
        subprocess.run(["hdiutil", "makehybrid", "-quiet", "-iso", "-joliet", "-o", iso, disc], check=True)
        code, out, err = run(folder, os.path.join(tmp, "root"), "--cd", iso)
        assert code == 0, (code, err)
        assert "missing=" not in out, out
        assert not os.path.exists(os.path.join(tmp, "root", "Fake Game", "game", "GAME.ICD"))


if __name__ == "__main__":
    for name, fn in list(globals().items()):
        if name.startswith("test_"):
            fn()
            print("ok", name)
