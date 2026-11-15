# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#
"""MOUNT without a drive letter picks one by what is mounted:
floppy images A: or B:, CD images D: and up, everything else C: or E: and up.
Every test starts with C: as a host folder, as after a usual start."""

import zipfile

from test_archive_mount import floppy_bytes
from test_mount_image_type import start_on_host_folder_drive, type_line, wait_screen


def test_an_iso_without_a_letter_mounts_on_d(dosbox_e2e, tmp_path):
    inst, _, _ = start_on_host_folder_drive(dosbox_e2e, tmp_path)
    type_line(inst.client, "mount game/cd/game.iso")
    wait_screen(inst.client, "mounted as D drive")
    type_line(inst.client, "dir d:")
    wait_screen(inst.client, "CD       TXT")


def test_a_folder_without_a_letter_passes_over_d(dosbox_e2e, tmp_path):
    inst, _, game = start_on_host_folder_drive(dosbox_e2e, tmp_path)
    (game / "extra").mkdir()
    (game / "extra" / "EXTRA.TXT").write_bytes(b"extra\r\n")
    type_line(inst.client, "mount game/extra")
    wait_screen(inst.client, "mounted as E drive")
    type_line(inst.client, "dir e:")
    wait_screen(inst.client, "EXTRA    TXT")


def test_a_zip_without_a_letter_passes_over_d(dosbox_e2e, tmp_path):
    inst, _, game = start_on_host_folder_drive(dosbox_e2e, tmp_path)
    with zipfile.ZipFile(game / "game.zip", "w") as archive:
        archive.writestr("PLAY.TXT", "play\r\n")
    type_line(inst.client, "mount game/game.zip")
    wait_screen(inst.client, "mounted as E drive")
    type_line(inst.client, "dir e:")
    wait_screen(inst.client, "PLAY     TXT")


def test_a_hard_disk_image_without_a_letter_passes_over_d(dosbox_e2e, tmp_path):
    inst, _, _ = start_on_host_folder_drive(dosbox_e2e, tmp_path)
    type_line(inst.client, "makeimg game/hdd.img -t hd -chs 20,16,63")
    wait_screen(inst.client, "Proceed? (Y/N)")
    type_line(inst.client, "y")
    type_line(inst.client, "cls")
    type_line(inst.client, "mount game/hdd.img -chs 20,16,63")
    wait_screen(inst.client, "FAT image")
    wait_screen(inst.client, "mounted as E drive")
    type_line(inst.client, "dir e:")
    wait_screen(inst.client, "Directory of E:\\")


def test_a_floppy_without_a_letter_mounts_on_a(dosbox_e2e, tmp_path):
    inst, _, game = start_on_host_folder_drive(dosbox_e2e, tmp_path)
    (game / "disk1.img").write_bytes(floppy_bytes("DISKONE"))
    type_line(inst.client, "mount game/disk1.img")
    wait_screen(inst.client, "mounted as A drive")
    type_line(inst.client, "vol a:")
    wait_screen(inst.client, "Volume in drive A is DISKONE")


def test_a_floppy_without_a_free_letter_says_which_letters_it_takes(dosbox_e2e, tmp_path):
    inst, _, game = start_on_host_folder_drive(dosbox_e2e, tmp_path)
    for name in ("disk1", "disk2", "disk3"):
        (game / f"{name}.img").write_bytes(floppy_bytes(name.upper()))
    type_line(inst.client, "mount a game/disk1.img")
    wait_screen(inst.client, "mounted as A drive")
    type_line(inst.client, "mount b game/disk2.img")
    wait_screen(inst.client, "mounted as B drive")
    type_line(inst.client, "mount game/disk3.img")
    text = wait_screen(inst.client, "no letter of its kind is free")
    assert "Floppy images take A: or B:" in text, text


# A path that is not there is reported as missing, even when no letter of
# its kind is free.
def test_a_missing_path_without_a_letter_is_reported_as_missing(dosbox_e2e, tmp_path):
    work = tmp_path / "work"
    game = work / "game"
    (game / "c").mkdir(parents=True)
    letters = "EFGHIJKLMNOPQRSTUVWX"
    lines = ["mount c c -pr"] + [f"mount {letter} c -pr" for letter in letters]
    (game / "dosbox.conf").write_text("[autoexec]\n" + "\n".join(lines) + "\nc:\n",
                                      encoding="utf-8")
    inst = dosbox_e2e(work_dir=work, settings={"keyboard_layout": "us"},
                      extra_args=["-conf", "game/dosbox.conf"])
    inst.client.wait_autoexec_done()
    type_line(inst.client, "cls")
    type_line(inst.client, "mount game/nothere")
    # VER's output line comes after MOUNT has finished.
    type_line(inst.client, "ver")
    text = wait_screen(inst.client, "DOS version")
    assert "isn't a directory or valid image file" in text, text
    assert "no letter of its kind is free" not in text, text


# Without the letter an overlay has no drive to lie over; the usage says
# what is missing, not that a base drive must be mounted first.
def test_an_overlay_without_a_letter_shows_the_usage(dosbox_e2e, tmp_path):
    inst, _, game = start_on_host_folder_drive(dosbox_e2e, tmp_path)
    (game / "layer").mkdir()
    type_line(inst.client, "mount game/layer -t overlay")
    text = wait_screen(inst.client, "Mount a directory or an image file")
    assert "MOUNTed first" not in text, text
