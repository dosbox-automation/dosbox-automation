# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#
"""A game starts from a path with characters DOS cannot spell (ada-1qhh)."""

import os
import secrets
import shutil
import subprocess
import zipfile

import pytest
from conftest import DOSBOX_BIN, WORKSPACE

KATAKANA = "\u30b2\u30fc\u30e0"
OTHER_KATAKANA = "\u30c9\u30e9\u30de"
NAMES = [KATAKANA, "Pawe\u0142", "\u0418\u0432\u0430\u043d", "f\u00fcr"]


@pytest.fixture
def home():
    """Not tmp_path: on Windows that lies in AppData, which MOUNT refuses."""
    folder = WORKSPACE / f"names-{secrets.token_hex(4)}"
    folder.mkdir(parents=True)
    yield folder
    shutil.rmtree(folder, ignore_errors=True)


def run_engine(home, *words, conf=None):
    """The engine's output; it has to end by itself."""
    env = {**os.environ, "HOME": str(home), "SDL_VIDEODRIVER": "offscreen",
           "SDL_AUDIODRIVER": "dummy"}
    for name in ("CONFIG", "DATA", "CACHE"):
        env[f"XDG_{name}_HOME"] = str(home / name.lower())
    cmd = [DOSBOX_BIN, "--noprimaryconf", "--nolocalconf"]
    if conf is not None:
        path = home / "test.conf"
        path.write_text(conf, encoding="utf-8")
        cmd += ["-conf", str(path)]
    done = subprocess.run([*cmd, *words], env=env, cwd=home, capture_output=True,
                          timeout=30, check=False)
    return (done.stdout + done.stderr).decode("utf-8", errors="replace")


def make_game(folder, text):
    folder.mkdir(parents=True)
    (folder / "HELLO.BAT").write_bytes(b"@echo off\r\necho " + text.encode() + b" > OUT.TXT\r\n")
    return folder


@pytest.mark.parametrize("name", NAMES)
def test_a_game_folder_starts(home, name):
    game = make_game(home / name / "game", "started")
    output = run_engine(home, str(game), "--run", "HELLO")
    assert (game / "OUT.TXT").is_file(), output[-1500:]


@pytest.mark.parametrize("name", NAMES)
@pytest.mark.parametrize("where", ["folder", "file"])
def test_an_archive_starts(home, name, where):
    archive = (home / name / "game.zip") if where == "folder" else (home / f"{name}.zip")
    archive.parent.mkdir(exist_ok=True)
    with zipfile.ZipFile(archive, "w") as z:
        z.writestr("HELLO.BAT", "@echo hello\r\n")
    output = run_engine(home, str(archive), "--run", "HELLO")
    assert "mounted with sidecar" in output, output[-1500:]


def test_mount_lines_of_a_conf_reach_both_folders(home):
    one = make_game(home / KATAKANA, "one")
    two = make_game(home / OTHER_KATAKANA, "two")
    run_engine(home, conf=f'[autoexec]\nmount c "{one}"\nmount d "{two}"\n'
                              "c:\ncall hello.bat\nd:\ncall hello.bat\nexit\n")
    assert (one / "OUT.TXT").read_bytes().split() == [b"one"]
    assert (two / "OUT.TXT").read_bytes().split() == [b"two"]


def test_a_path_does_not_take_the_place_of_its_plain_lookalike(home):
    """Pawe\u0142 reads as Pawel in code page 437, and both folders exist."""
    accented = make_game(home / "Pawe\u0142", "accented")
    plain = make_game(home / "Pawel", "plain")
    run_engine(home, conf=f'[autoexec]\nmount c "{accented}"\nmount d "{plain}"\n'
                              "c:\ncall hello.bat\nd:\ncall hello.bat\nexit\n")
    assert (accented / "OUT.TXT").read_bytes().split() == [b"accented"]
    assert (plain / "OUT.TXT").read_bytes().split() == [b"plain"]
