# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#
"""A conf inside the command line's archive loads where a working folder's
dosbox.conf would, and its [autoexec] runs in place of the generated mount."""

import time
from pathlib import Path

import pytest
from test_archive_mount import DONE_BAT, build_program_zip, run_to_exit, sidecar_files, wait_text

PACKAGE_BAT = b"@ECHO OFF\r\nECHO package> PKG.TXT\r\n"

PACKAGE_CONF = (b"[cpu]\r\n"
                b"cputype = 386\r\n"
                b"[autoexec]\r\n"
                b"mount c .\r\n"
                b"c:\r\n"
                b"config -get cpu cputype > CPU.TXT\r\n"
                b"call OTHER.BAT\r\n"
                b"exit\r\n")


def build_package(tmp_path: Path) -> Path:
    # Two programs: without the package conf the mount would open the menu.
    return build_program_zip(tmp_path / "game.zip", {
        "dosbox.conf": PACKAGE_CONF,
        "GAME.BAT": DONE_BAT,
        "OTHER.BAT": PACKAGE_BAT,
    })


def saved(tmp_path: Path, name: str) -> str:
    found = list((tmp_path / "saves").rglob(name))
    assert len(found) == 1, sidecar_files(tmp_path)
    return found[0].read_text(encoding="ascii", errors="replace")


def test_the_package_conf_sets_and_starts_as_a_working_folder_would(tmp_path):
    zip_path = build_package(tmp_path)
    assert run_to_exit(tmp_path, [str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["CPU.TXT", "PKG.TXT"]
    assert "386" in saved(tmp_path, "CPU.TXT")


def test_a_jsdos_bundle_starts_with_its_conf_from_the_bundle_root(tmp_path):
    bundle = build_program_zip(tmp_path / "game.jsdos", {
        ".jsdos/dosbox.conf": PACKAGE_CONF,
        "GAME.BAT": DONE_BAT,
        "OTHER.BAT": PACKAGE_BAT,
    })
    assert run_to_exit(tmp_path, [str(bundle)]) == 0
    assert sidecar_files(tmp_path) == ["CPU.TXT", "PKG.TXT"]
    assert "386" in saved(tmp_path, "CPU.TXT")


def test_a_dash_conf_wins_and_the_package_still_starts(tmp_path):
    zip_path = build_package(tmp_path)
    extra = tmp_path / "launcher.conf"
    extra.write_text("[cpu]\ncputype = 486\n", encoding="utf-8")
    assert run_to_exit(tmp_path, ["-conf", str(extra), str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["CPU.TXT", "PKG.TXT"]
    assert "486" in saved(tmp_path, "CPU.TXT")


@pytest.mark.parametrize("section", ["join", "overwrite"])
def test_run_name_takes_the_package_drives_and_starts_the_program(tmp_path, section):
    zip_path = build_package(tmp_path)
    assert run_to_exit(tmp_path, ["--set", f"autoexec_section={section}",
                                  "--run", "GAME.BAT", str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["DONE.TXT"]


def test_run_name_without_a_package_c_mount_mounts_the_archive(tmp_path):
    zip_path = build_program_zip(tmp_path / "game.zip", {
        "dosbox.conf": b"[cpu]\r\ncputype = 386\r\n[autoexec]\r\ncall OTHER.BAT\r\n",
        "GAME.BAT": DONE_BAT,
        "OTHER.BAT": PACKAGE_BAT,
    })
    assert run_to_exit(tmp_path, ["--run", "GAME.BAT", str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["DONE.TXT"]


@pytest.mark.parametrize("lines", [b"c:\r\ncall OTHER.BAT\r\nexit\r\n",
                                   b"call OTHER.BAT\r\nexit\r\n"])
def test_lines_without_a_mount_find_the_archive_on_c(tmp_path, lines):
    """The archive is C: before the package's own lines run."""
    zip_path = build_program_zip(tmp_path / "game.zip", {
        "dosbox.conf": b"[cpu]\r\ncputype = 386\r\n[autoexec]\r\n" + lines,
        "GAME.BAT": DONE_BAT,
        "OTHER.BAT": PACKAGE_BAT,
    })
    assert run_to_exit(tmp_path, [str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["PKG.TXT"]


def test_freesize_on_an_archive_mount_is_what_dir_reports(tmp_path):
    """As on a directory mount: 10 MB, whatever the disk under the sidecar has."""
    zip_path = build_program_zip(tmp_path / "game.zip", {
        "dosbox.conf": (b"[autoexec]\r\nmount c . -freesize 10\r\nc:\r\n"
                        b"dir > FREE.TXT\r\nexit\r\n"),
        "GAME.BAT": DONE_BAT,
    })
    assert run_to_exit(tmp_path, [str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["FREE.TXT"]
    assert "10,485,760 bytes free" in saved(tmp_path, "FREE.TXT")


def test_set_on_the_command_line_turns_the_package_conf_off(tmp_path):
    """The start-up read sees --set."""
    zip_path = build_program_zip(tmp_path / "game.zip", {
        "dosbox.conf": PACKAGE_CONF,
        "GAME.BAT": DONE_BAT,
    })
    assert run_to_exit(tmp_path, ["--set", "package_conf=off",
                                  str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["DONE.TXT"]


def test_the_start_up_read_uses_the_cache_set_on_the_command_line(tmp_path,
                                                                 monkeypatch):
    xdg_cache = tmp_path / "xdg-cache"
    monkeypatch.setenv("XDG_CACHE_HOME", str(xdg_cache))
    zip_path = build_package(tmp_path)
    assert run_to_exit(tmp_path, [str(zip_path)]) == 0
    assert not (xdg_cache / "dosbox-automation" / "archive-cache").exists()
    assert not (tmp_path / ".cache" / "dosbox-automation" / "archive-cache").exists()
    assert (tmp_path / "cache").is_dir()


def build_folder(tmp_path: Path, files: dict[str, bytes]) -> Path:
    folder = tmp_path / "Game Folder"
    for name, data in files.items():
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return folder


FOLDER_CONF = (b"[cpu]\r\n"
               b"cputype = 386\r\n"
               b"[autoexec]\r\n"
               b"mount c ..\\DATA\r\n"
               b"c:\r\n"
               b"config -get cpu cputype > CPU.TXT\r\n"
               b"exit\r\n")


def test_a_game_folder_starts_through_its_package_conf(tmp_path):
    """ada-i8ec."""
    folder = build_folder(tmp_path, {"_DOSBOX/dosbox.conf": FOLDER_CONF,
                                     "DATA/GAME.BAT": DONE_BAT})
    assert run_to_exit(tmp_path, [str(folder)]) == 0
    assert "386" in (folder / "DATA" / "CPU.TXT").read_text(encoding="ascii")
    assert not (folder / "CPU.TXT").exists()


def test_run_name_starts_a_program_in_a_game_folder(tmp_path):
    folder = build_folder(tmp_path, {"GAME.BAT": DONE_BAT,
                                     "OTHER.BAT": PACKAGE_BAT})
    assert run_to_exit(tmp_path, ["--run", "GAME.BAT", str(folder)]) == 0
    assert (folder / "DONE.TXT").exists()
    assert not (folder / "PKG.TXT").exists()


@pytest.mark.parametrize("section", ["join", "overwrite"])
def test_run_name_takes_the_folder_package_drives(tmp_path, section):
    folder = build_folder(tmp_path, {"_DOSBOX/dosbox.conf": FOLDER_CONF,
                                     "DATA/GAME.BAT": DONE_BAT})
    assert run_to_exit(tmp_path, ["--set", f"autoexec_section={section}",
                                  "--run", "GAME.BAT", str(folder)]) == 0
    assert (folder / "DATA" / "DONE.TXT").exists()
    assert not (folder / "DATA" / "CPU.TXT").exists()


def run_with_primary_conf(tmp_path: Path, primary: str, args: list[str]) -> int:
    """run_to_exit with a primary conf: package_conf is read before
    the -conf files, so only the primary or the local conf or --set can set
    it."""
    import os
    import subprocess

    from conftest import DOSBOX_BIN

    conf_dir = tmp_path / ".config" / "dosbox-automation"
    conf_dir.mkdir(parents=True, exist_ok=True)
    (conf_dir / "dosbox-automation.conf").write_text(primary, encoding="utf-8")
    env = {**os.environ, "HOME": str(tmp_path), "XDG_CONFIG_HOME": str(tmp_path / ".config"),
           "SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy"}
    cmd = [DOSBOX_BIN, "--nolocalconf",
           "--set", "webserver_enabled=false",
           "--set", f"archive_cache_path={tmp_path / 'cache'}",
           "--set", f"archive_sidecar_path={tmp_path / 'saves'}",
           *args]
    done = subprocess.run(cmd, env=env, cwd=tmp_path, timeout=60,  # nosec B603 - our engine
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return done.returncode


@pytest.mark.parametrize("name", ["package_conf", "archive_package_conf"])
def test_package_conf_off_starts_the_archive_as_before(tmp_path, name):
    """The setting's old name stays as an alias."""
    zip_path = build_program_zip(tmp_path / "game.zip", {
        "dosbox.conf": b"[autoexec]\r\nmount c .\r\nc:\r\necho package> PKG.TXT\r\nexit\r\n",
        "GAME.BAT": DONE_BAT,
    })
    assert run_with_primary_conf(tmp_path, f"[dos]\n{name} = false\n",
                                 [str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["DONE.TXT"]


# A MOUNT after start reads the package conf too (ada-nb2a).

def launcher(tmp_path: Path, autoexec: str, settings: str = "") -> Path:
    conf = tmp_path / "launcher.conf"
    conf.write_text(settings + "[autoexec]\n" + autoexec, encoding="utf-8")
    return conf


def test_a_mount_after_start_runs_the_package_under_run(tmp_path):
    zip_path = build_package(tmp_path)
    conf = launcher(tmp_path, f'mount c "{zip_path}" -run -exit\n')
    assert run_to_exit(tmp_path, ["-conf", str(conf)]) == 0
    assert sidecar_files(tmp_path) == ["CPU.TXT", "PKG.TXT"]
    assert "386" in saved(tmp_path, "CPU.TXT")


def test_a_dash_conf_wins_over_a_package_mounted_after_start(tmp_path):
    zip_path = build_package(tmp_path)
    conf = launcher(tmp_path, f'mount c "{zip_path}" -run -exit\n',
                    "[cpu]\ncputype = 486\n")
    assert run_to_exit(tmp_path, ["-conf", str(conf)]) == 0
    assert "486" in saved(tmp_path, "CPU.TXT")


# The package mounts its own C:, which takes the place of the D: named here.
def test_a_plain_mount_applies_the_settings_and_starts_nothing(tmp_path):
    zip_path = build_package(tmp_path)
    conf = launcher(tmp_path, f'mount d "{zip_path}"\n'
                              "c:\n"
                              "config -get cpu cputype > CPU.TXT\n"
                              "exit\n")
    assert run_to_exit(tmp_path, ["-conf", str(conf)]) == 0
    assert sidecar_files(tmp_path) == ["CPU.TXT"]
    assert "386" in saved(tmp_path, "CPU.TXT")


def test_a_start_only_setting_from_a_mount_after_start_keeps_its_value(tmp_path):
    zip_path = build_program_zip(tmp_path / "game.zip", {
        "dosbox.conf": (b"[dosbox]\r\nmachine = cga\r\n[autoexec]\r\nmount c .\r\nc:\r\n"
                        b"config -get dosbox machine > M.TXT\r\nexit\r\n"),
        "GAME.BAT": DONE_BAT,
        "OTHER.BAT": PACKAGE_BAT,
    })
    conf = launcher(tmp_path, f'mount c "{zip_path}" -run -exit\n')
    assert run_to_exit(tmp_path, ["-conf", str(conf)]) == 0
    machine = saved(tmp_path, "M.TXT")
    assert "cga" not in machine and machine.strip(), machine


# DOSBox Staging's automount notation: drives/<x> of the package is drive X:,
# mounted before its [autoexec], whatever else lies at the root.
DRIVES_CONF = b"[autoexec]\r\nc:\r\ncall GAME.BAT\r\nexit\r\n"


def build_drives_package(tmp_path: Path, files: dict[str, bytes]) -> Path:
    return build_program_zip(tmp_path / "game.zip", {
        "dosbox.conf": DRIVES_CONF,
        "Extras/manual.txt": b"manual\r\n",
        **files,
    })


def test_a_drives_folder_is_its_drive_before_the_autoexec(tmp_path):
    zip_path = build_drives_package(tmp_path, {"drives/c/GAME.BAT": DONE_BAT})
    assert run_to_exit(tmp_path, [str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["DONE.TXT"]


def test_every_drives_folder_gets_its_letter(tmp_path):
    zip_path = build_drives_package(tmp_path, {
        "drives/c/GAME.BAT": b"@ECHO OFF\r\nCOPY D:\\DATA.TXT C:\\GOT.TXT\r\n",
        "drives/d/DATA.TXT": b"from d\r\n",
    })
    assert run_to_exit(tmp_path, [str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["GOT.TXT"]
    assert "from d" in saved(tmp_path, "GOT.TXT")


def test_run_name_starts_the_program_on_the_drives_c(tmp_path):
    zip_path = build_drives_package(tmp_path, {
        "drives/c/GAME.BAT": DONE_BAT,
        "drives/c/OTHER.BAT": PACKAGE_BAT,
    })
    assert run_to_exit(tmp_path, ["--run", "OTHER.BAT", str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["PKG.TXT"]


def test_the_drive_conf_beside_the_folder_sets_its_label(tmp_path):
    zip_path = build_drives_package(tmp_path, {
        "drives/c.conf": b"[drive]\r\nlabel = KQFOUR\r\n",
        "drives/c/GAME.BAT": b"@ECHO OFF\r\nDIR C:\\ > C:\\DIR.TXT\r\n",
    })
    assert run_to_exit(tmp_path, [str(zip_path)]) == 0
    assert "KQFOUR" in saved(tmp_path, "DIR.TXT")


# A label is checked as the bytes AUTOEXEC.BAT holds after the code page
# conversion: U+201D falls back to a double quote, U+202F to a space, so this
# one would close its quotes and hand MOUNT a -ro of its own.
def test_a_label_cannot_become_a_mount_option_through_the_code_page(tmp_path):
    label = "a\u201d\u201d\u202f-ro"
    zip_path = build_drives_package(tmp_path, {
        "drives/c.conf": f"[drive]\r\nlabel = {label}\r\n".encode("utf-8"),
        "drives/c/GAME.BAT": DONE_BAT,
    })
    assert run_to_exit(tmp_path, [str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["DONE.TXT"]


# U+203A falls back to '>': the drive conf's PATH would become a redirection
# of the archive's own and write PWN.TXT.
def test_a_path_cannot_become_a_redirection_through_the_code_page(tmp_path):
    path = "a\u203aC:\\PWN.TXT"
    zip_path = build_drives_package(tmp_path, {
        "drives/c.conf": f"[drive]\r\npath = {path}\r\n".encode("utf-8"),
        "drives/c/GAME.BAT": DONE_BAT,
    })
    assert run_to_exit(tmp_path, [str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["DONE.TXT"]


# The archive has one sidecar. A drives/d folder and the MOUNT C of the whole
# archive both want it; C: keeps it, as a folder on C: would.
def test_run_name_starts_on_the_archive_beside_a_drives_folder_without_c(tmp_path):
    zip_path = build_drives_package(tmp_path, {
        "drives/d/DATA.TXT": b"from d\r\n",
        "OTHER.BAT": b"@ECHO OFF\r\nCOPY D:\\DATA.TXT C:\\GOT.TXT\r\n",
    })
    assert run_to_exit(tmp_path, ["--run", "OTHER.BAT", str(zip_path)]) == 0
    assert sidecar_files(tmp_path) == ["GOT.TXT"]
    assert "from d" in saved(tmp_path, "GOT.TXT")


@pytest.mark.parametrize("run", [[], ["--run", "GAME.BAT"]])
def test_a_package_mount_of_c_beside_a_drives_folder_keeps_the_sidecar(tmp_path, run):
    zip_path = build_program_zip(tmp_path / "game.zip", {
        "dosbox.conf": (b"[autoexec]\r\nmount c .\r\nc:\r\n"
                        b"call OTHER.BAT\r\nexit\r\n"),
        "drives/d/DATA.TXT": b"from d\r\n",
        "GAME.BAT": b"@ECHO OFF\r\nCOPY D:\\DATA.TXT C:\\GOT.TXT\r\n",
        "OTHER.BAT": b"@ECHO OFF\r\nCOPY D:\\DATA.TXT C:\\PKG.TXT\r\n",
    })
    assert run_to_exit(tmp_path, [*run, str(zip_path)]) == 0
    expected = "GOT.TXT" if run else "PKG.TXT"
    assert sidecar_files(tmp_path) == [expected]
    assert "from d" in saved(tmp_path, expected)


# Each drive conf's PATH goes behind the PATH so far: Y:\DOS stays.
def test_drive_conf_paths_are_added_to_the_path(tmp_path):
    zip_path = build_drives_package(tmp_path, {
        "drives/c.conf": b"[drive]\r\npath = %path%;c:\\game\r\n",
        "drives/c/GAME.BAT": b"@ECHO OFF\r\nPATH > C:\\PATH.TXT\r\n",
        "drives/d.conf": b"[drive]\r\npath = d:\\tools\r\n",
        "drives/d/T.TXT": b"t\r\n",
    })
    assert run_to_exit(tmp_path, [str(zip_path)]) == 0
    path = saved(tmp_path, "PATH.TXT").strip().upper()
    assert "Y:\\DOS" in path, path
    assert path.endswith(";C:\\GAME;D:\\TOOLS"), path


# A cue sheet in drives/d mounts as D: with its data track.
def test_a_cue_sheet_in_a_drives_folder_is_a_cd_drive(tmp_path):
    from test_archive_images import iso_with_files
    zip_path = build_drives_package(tmp_path, {
        "drives/c/GAME.BAT": b"@ECHO OFF\r\nTYPE D:\\README.TXT > C:\\D.TXT\r\n",
        "drives/d/GAME.CUE": (b'FILE "GAME.BIN" BINARY\r\n  TRACK 01 MODE1/2048\r\n'
                              b"    INDEX 01 00:00:00\r\n"),
        "drives/d/GAME.BIN": iso_with_files({"README.TXT": b"from the cd\r\n"}),
    })
    assert run_to_exit(tmp_path, [str(zip_path)]) == 0
    assert "from the cd" in saved(tmp_path, "D.TXT")


# A MOUNT at the prompt does not follow drives/, so it reads no drive conf.
def test_a_mount_at_the_prompt_reads_no_drive_conf(tmp_path):
    zip_path = build_drives_package(tmp_path, {
        "drives/c.conf": b"[drive]\r\nlabel = K.Q\r\n",
        "drives/c/GAME.BAT": DONE_BAT,
    })
    conf = launcher(tmp_path, f'mount d "{zip_path}"\nexit\n')
    log = tmp_path / "engine.log"
    assert run_to_exit(tmp_path, ["-conf", str(conf)], log=log) == 0
    text = log.read_text(encoding="utf-8", errors="replace")
    assert "package conf" in text, text[-2000:]
    assert "label left out" not in text


# MOUNT at the prompt warns for a drives/<letter> folder at the root, whatever
# lies beside it, and says when it is followed.
def test_a_mount_at_the_prompt_warns_of_a_drives_folder(tmp_path):
    zip_path = build_program_zip(tmp_path / "game.zip", {
        "drives/c/GAME.BAT": DONE_BAT,
        "SETUP.BAT": DONE_BAT,
    })
    host_c = tmp_path / "hostc"
    host_c.mkdir()
    conf = launcher(tmp_path, f'mount c "{host_c}"\n'
                              f'mount d "{zip_path}" > c:\\w.txt\n'
                              "exit\n")
    assert run_to_exit(tmp_path, ["-conf", str(conf)]) == 0
    text = " ".join((host_c / "W.TXT").read_text(encoding="ascii", errors="replace").split())
    assert "starts from the command line with its configuration" in text, text


# Lines that mount nothing and end without exit: the archive is C: for them,
# and after them the prompt stands, with nothing started and no menu.
def test_lines_without_exit_end_at_the_prompt_and_start_nothing(dosbox_e2e, tmp_path):
    zip_path = build_program_zip(tmp_path / "game" / "game.zip", {
        "dosbox.conf": b"[cpu]\r\ncputype = 386\r\n[autoexec]\r\ncall OTHER.BAT\r\n",
        "GAME.BAT": DONE_BAT,
        "OTHER.BAT": PACKAGE_BAT,
    })
    inst = dosbox_e2e(extra_args=[str(zip_path)], allowed_image_roots=[zip_path.parent],
                      settings={"archive_cache_path": str(tmp_path / "cache"),
                                "archive_sidecar_path": str(tmp_path / "saves")})
    wait_text(inst.client, "C:\\>")
    time.sleep(5)
    assert inst.proc.poll() is None
    assert sidecar_files(tmp_path) == ["PKG.TXT"]
    assert "Select a program" not in inst.client.screen_text().json()["text"]
