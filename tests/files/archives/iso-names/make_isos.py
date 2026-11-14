#!/usr/bin/env python3
# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#
"""Discs with zips under long names: primary names only, Joliet, Rock Ridge
beside Joliet, and primary names with spaces as some mastering tools write."""

import gzip
import io
import os
import pathlib
import shutil
import subprocess
import tarfile
import tempfile
import zipfile

# 1994-01-01 00:00:00 UTC for every file on the discs and in the zips.
STAMP = 757382400

# Placed path on the disc -> the marker file inside that zip.
ZIPS = {
    "SHORT.ZIP": "SHORT.TXT",
    "ADVENT/Long Game Name.zip": "LONG.TXT",
    "ADVENT/A Very Long Game Name That Runs Well Past The Joliet Limit Of 64.zip":
        "LONGEST.TXT",
    "Long Folder/Game.zip": "FOLDER.TXT",
}

DISCS = {
    "primary.iso": ["-iso-level", "1", "-V", "PRIMARY"],
    "joliet.iso": ["-iso-level", "2", "-J", "-V", "JOLIET"],
    "rockridge.iso": ["-iso-level", "2", "-R", "-J", "-V", "ROCKRIDGE"],
}

# "INDIANA JONES FATE.TGZ" is cut to "INDIANA .TGZ" on a CD drive.
SPACES_DISC = "spaces.iso"
SPACES_OPTIONS = ["-iso-level", "2", "-relaxed-filenames", "-J", "-V", "SPACES"]
SPACES_TGZ = ("ADVENT/Indiana Jones Fate.tar.gz", "INDY.TXT")

# Nine folder levels: genisoimage moves the ninth into rr_moved and leaves a
# CL record in its place (RRIP 4.1.5), as libarchive then reads it back.
DEEP_DISC = "deep.iso"
DEEP_OPTIONS = ["-iso-level", "2", "-R", "-V", "DEEP"]
DEEP_ZIP = ("one/two/three/four/five/six/seven/eight/Deep Game.zip", "DEEP.TXT")


def write_zip(path: pathlib.Path, marker: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, "w", zipfile.ZIP_STORED) as archive:
        for name, data in (("GAME.EXE", b"MZ"), (marker, marker.encode("ascii"))):
            info = zipfile.ZipInfo(name, date_time=(1994, 1, 1, 0, 0, 0))
            archive.writestr(info, data)
    os.utime(path, (STAMP, STAMP))


def write_tgz(path: pathlib.Path, marker: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with (path.open("wb") as raw,
          gzip.GzipFile(fileobj=raw, mode="wb", mtime=STAMP) as packed,
          tarfile.open(fileobj=packed, mode="w") as archive):
        for name, data in (("GAME.EXE", b"MZ"), (marker, marker.encode("ascii"))):
            info = tarfile.TarInfo(name)
            info.size = len(data)
            info.mtime = STAMP
            archive.addfile(info, io.BytesIO(data))
    os.utime(path, (STAMP, STAMP))


def make_disc(tool: str, staging: pathlib.Path, options: list[str],
              disc: pathlib.Path) -> None:
    for folder in [p for p in staging.rglob("*") if p.is_dir()]:
        os.utime(folder, (STAMP, STAMP))
    subprocess.run([tool, "-quiet", *options, "-o", str(disc), str(staging)],
                   check=True)
    os.utime(disc, (STAMP, STAMP))


def main() -> None:
    tool = shutil.which("genisoimage")
    if tool is None:
        raise FileNotFoundError("genisoimage is needed to build the discs")
    out = pathlib.Path(__file__).parent
    with tempfile.TemporaryDirectory() as staging_dir:
        staging = pathlib.Path(staging_dir)
        for placed, marker in ZIPS.items():
            write_zip(staging / placed, marker)
        for name, options in DISCS.items():
            make_disc(tool, staging, options, out / name)
    with tempfile.TemporaryDirectory() as staging_dir:
        staging = pathlib.Path(staging_dir)
        write_tgz(staging / SPACES_TGZ[0], SPACES_TGZ[1])
        make_disc(tool, staging, SPACES_OPTIONS, out / SPACES_DISC)
    make_deep_disc(tool, out)


def make_deep_disc(tool: str, out: pathlib.Path) -> None:
    with tempfile.TemporaryDirectory() as staging_dir:
        staging = pathlib.Path(staging_dir)
        write_zip(staging / DEEP_ZIP[0], DEEP_ZIP[1])
        make_disc(tool, staging, DEEP_OPTIONS, out / DEEP_DISC)


if __name__ == "__main__":
    main()
