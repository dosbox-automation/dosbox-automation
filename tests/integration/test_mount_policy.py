# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#

"""Mount policy integration tests for the dosbox-automation REST API.

Exercises the mount security wall against a live headless DOSBox binary.
Tests drive swap (image mounting via API), the mount lock latch, and
autoexec-driven mounts. Verifies that symlinks, traversal, system paths,
and out-of-whitelist paths are all rejected.

Each test that needs its own DOSBox instance uses the dosbox_e2e fixture.
Tests that only need API calls against the shared module instance use the
dosbox fixture directly.
"""

import os
import secrets
import shutil
import subprocess
import tempfile
import time
from pathlib import Path

import pytest

HAS_MFORMAT = shutil.which("mformat") is not None


# -- Helpers --

def create_fat12_floppy(path: Path) -> Path:
    """Create a valid FAT12 1.44M floppy image using mformat."""
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(bytes(1474560))
    subprocess.run(
        ["mformat", "-i", str(path), "-f", "1440", "::"],
        check=True, capture_output=True,
    )
    return path


def write_floppy_image(path: Path) -> Path:
    """Write a 1.44M file that passes ValidateDiskImageStructure (known floppy size).

    Not a real FAT filesystem - only for tests that verify rejection before
    the mount attempt (symlink, traversal, system path, etc).
    """
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(bytes(1474560))
    return path


# -----------------------------------------------------------------------
# Drive swap: positive case - valid image under conf anchor
# -----------------------------------------------------------------------

@pytest.mark.skipif(not HAS_MFORMAT, reason="mformat not available")
def test_drive_swap_valid_image(dosbox_e2e, tmp_path):
    """A valid floppy image under allowed_image_roots should swap in."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    disk = create_fat12_floppy(game_dir / "disk.img")

    inst = dosbox_e2e(
        autoexec_lines=[f"mount a {disk} -t floppy"],
        conf_dir=game_dir,
        allowed_image_roots=[game_dir],
    )

    # The autoexec mounts the disk. Now try swapping it via API.
    disk2 = create_fat12_floppy(game_dir / "disk2.img")
    r = inst.client.drive_swap("A", str(disk2))
    assert r.status_code == 200, f"Expected 200, got {r.status_code}: {r.text}"
    assert r.json().get("drive") == "A"


# -----------------------------------------------------------------------
# Drive swap: image outside allowed roots
# -----------------------------------------------------------------------

def test_drive_swap_outside_roots(dosbox_e2e, tmp_path):
    """An image outside the conf anchor and allowed_image_roots is rejected."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    elsewhere = tmp_path / "elsewhere"
    elsewhere.mkdir()
    outside_disk = write_floppy_image(elsewhere / "sneaky.img")

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("A", str(outside_disk))
    assert r.status_code == 400, f"Expected 400, got {r.status_code}: {r.text}"


# -----------------------------------------------------------------------
# Drive swap: symlink to valid image
# -----------------------------------------------------------------------

def test_drive_swap_symlink_rejected(dosbox_e2e, tmp_path):
    """A symlink to a valid image must be rejected (symlink component)."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    real_disk = write_floppy_image(game_dir / "real.img")
    link = game_dir / "link.img"
    link.symlink_to(real_disk)

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("A", str(link))
    assert r.status_code == 400, f"Expected 400, got {r.status_code}: {r.text}"


# -----------------------------------------------------------------------
# Drive swap: system path
# -----------------------------------------------------------------------

@pytest.mark.skipif(not os.path.exists("/etc/passwd"), reason="/etc/passwd not available")
def test_drive_swap_system_path_rejected(dosbox_e2e, tmp_path):
    """Trying to mount /etc/passwd as a disk image must be rejected."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("A", "/etc/passwd")
    assert r.status_code == 400, f"Expected 400, got {r.status_code}: {r.text}"


# -----------------------------------------------------------------------
# Drive swap: traversal path
# -----------------------------------------------------------------------

def test_drive_swap_traversal_rejected(dosbox_e2e, tmp_path):
    """A path with ../ attempting to escape the conf anchor is rejected."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    # Put a valid image outside the conf anchor
    elsewhere = tmp_path / "elsewhere"
    elsewhere.mkdir()
    write_floppy_image(elsewhere / "escape.img")

    inst = dosbox_e2e(conf_dir=game_dir)
    traversal = str(game_dir / ".." / "elsewhere" / "escape.img")
    r = inst.client.drive_swap("A", traversal)
    assert r.status_code == 400, f"Expected 400, got {r.status_code}: {r.text}"


# -----------------------------------------------------------------------
# Drive swap: relative image name resolves against the image roots
# -----------------------------------------------------------------------

@pytest.mark.skipif(not HAS_MFORMAT, reason="mformat not available")
def test_drive_swap_relative_image(dosbox_e2e, tmp_path):
    """A bare filename resolves against allowed_image_roots."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    disk = create_fat12_floppy(game_dir / "disk.img")
    create_fat12_floppy(game_dir / "disk2.img")

    inst = dosbox_e2e(
        autoexec_lines=[f"mount a {disk} -t floppy"],
        conf_dir=game_dir,
        allowed_image_roots=[game_dir],
    )

    r = inst.client.drive_swap("A", "disk2.img")
    assert r.status_code == 200, f"Expected 200, got {r.status_code}: {r.text}"
    assert r.json().get("drive") == "A"


# -----------------------------------------------------------------------
# Lua drive swap: a script swaps disks itself, no external coordinator
# -----------------------------------------------------------------------

@pytest.mark.skipif(not HAS_MFORMAT, reason="mformat not available")
def test_lua_drive_swap_relative_image(dosbox_e2e, tmp_path):
    """dosbox.drive_swap with a bare filename completes in-script."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    disk = create_fat12_floppy(game_dir / "disk.img")
    create_fat12_floppy(game_dir / "disk2.img")

    inst = dosbox_e2e(
        autoexec_lines=[f"mount a {disk} -t floppy"],
        conf_dir=game_dir,
        allowed_image_roots=[game_dir],
    )

    script = (
        'dosbox.drive_swap("A", "disk2.img")\n'
        'dosbox.output["swapped"] = "yes"\n'
    )
    r = inst.client.script_load(script)
    assert r.status_code == 200, r.text
    r = inst.client.script_start()
    assert r.status_code == 200, r.text

    status = inst.client.wait_script_done()
    assert status["state"] == "completed", status
    assert status.get("output", {}).get("swapped") == "yes"


def test_lua_drive_swap_outside_roots_errors(dosbox_e2e, tmp_path):
    """A script swap outside the allowed roots fails the script."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    elsewhere = tmp_path / "elsewhere"
    elsewhere.mkdir()
    outside = write_floppy_image(elsewhere / "sneaky.img")

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.script_load(f'dosbox.drive_swap("A", "{outside}")')
    assert r.status_code == 200, r.text
    r = inst.client.script_start()
    assert r.status_code == 200, r.text

    status = inst.client.wait_script_done()
    assert status["state"] == "error", status
    assert "Blocked by mount policy" in status.get("error", "")


# -----------------------------------------------------------------------
# Drive swap: nonexistent file
# -----------------------------------------------------------------------

def test_drive_swap_nonexistent(dosbox_e2e, tmp_path):
    """A path that does not exist is rejected."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("A", str(game_dir / "nope.img"))
    assert r.status_code == 400, f"Expected 400, got {r.status_code}: {r.text}"


# -----------------------------------------------------------------------
# Drive swap: not a disk image (structural validation)
# -----------------------------------------------------------------------

def test_drive_swap_junk_file_rejected(dosbox_e2e, tmp_path):
    """A regular file that is not a disk image must be rejected."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    junk = game_dir / "readme.txt"
    junk.write_text("This is not a disk image.\n")

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("A", str(junk))
    assert r.status_code == 400, f"Expected 400, got {r.status_code}: {r.text}"


# -----------------------------------------------------------------------
# Drive swap: directory instead of file
# -----------------------------------------------------------------------

def test_drive_swap_directory_rejected(dosbox_e2e, tmp_path):
    """Passing a directory path to drive swap must be rejected."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    subdir = game_dir / "subdir"
    subdir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("A", str(subdir))
    assert r.status_code == 400, f"Expected 400, got {r.status_code}: {r.text}"


# -----------------------------------------------------------------------
# Drive swap: no path echo in error response
# -----------------------------------------------------------------------

def test_drive_swap_no_path_echo(dosbox_e2e, tmp_path):
    """Error responses must not echo the requested path back to the caller."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)
    hostile = "/etc/shadow"
    r = inst.client.drive_swap("A", hostile)
    assert r.status_code in (400, 403)
    assert hostile not in r.text, f"Error response echoed hostile path: {r.text}"


# -----------------------------------------------------------------------
# Drive swap: empty or invalid drive letter
# -----------------------------------------------------------------------

def test_drive_swap_invalid_drive_letter(dosbox_e2e, tmp_path):
    """Drive swap with a non-alpha drive letter is rejected at parse time."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    disk = write_floppy_image(game_dir / "disk.img")

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("1", str(disk))
    assert r.status_code == 400


def test_drive_swap_empty_drive(dosbox_e2e, tmp_path):
    """Drive swap with empty drive field is rejected."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    disk = write_floppy_image(game_dir / "disk.img")

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("", str(disk))
    assert r.status_code == 400


# -----------------------------------------------------------------------
# Mount lock: initial state is unlocked
# -----------------------------------------------------------------------

def test_mount_lock_initially_unlocked(dosbox_e2e, tmp_path):
    """A fresh DOSBox instance starts with mounts unlocked."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.mount_lock_status()
    assert r.status_code == 200
    assert r.json()["locked"] is False


# -----------------------------------------------------------------------
# Mount lock: lock and verify
# -----------------------------------------------------------------------

def test_mount_lock_engages(dosbox_e2e, tmp_path):
    """Posting to mount/lock sets the one-way latch."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)

    r = inst.client.mount_lock()
    assert r.status_code == 200
    assert r.json()["status"] == "locked"

    r = inst.client.mount_lock_status()
    assert r.status_code == 200
    assert r.json()["locked"] is True


# -----------------------------------------------------------------------
# Mount lock: drive swap rejected after lock
# -----------------------------------------------------------------------

def test_drive_swap_rejected_after_lock(dosbox_e2e, tmp_path):
    """Once the mount lock is engaged, drive swap returns 403."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    disk = write_floppy_image(game_dir / "disk.img")

    inst = dosbox_e2e(conf_dir=game_dir)

    # Lock first
    inst.client.mount_lock()

    # Now try to swap
    r = inst.client.drive_swap("A", str(disk))
    assert r.status_code == 403, f"Expected 403 after lock, got {r.status_code}: {r.text}"
    assert "locked" in r.json().get("error", "").lower()


# -----------------------------------------------------------------------
# Mount lock: idempotent (double lock does not error)
# -----------------------------------------------------------------------

def test_mount_lock_idempotent(dosbox_e2e, tmp_path):
    """Locking twice does not crash or return an error."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)

    r1 = inst.client.mount_lock()
    assert r1.status_code == 200
    r2 = inst.client.mount_lock()
    assert r2.status_code == 200

    r = inst.client.mount_lock_status()
    assert r.json()["locked"] is True


# -----------------------------------------------------------------------
# Drive swap: symlink in intermediate directory component
# -----------------------------------------------------------------------

def test_drive_swap_symlink_in_parent_rejected(dosbox_e2e, tmp_path):
    """A symlink used as an intermediate directory component is rejected."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()
    real_subdir = game_dir / "real_sub"
    real_subdir.mkdir()
    write_floppy_image(real_subdir / "disk.img")

    link_subdir = game_dir / "link_sub"
    link_subdir.symlink_to(real_subdir)

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("A", str(link_subdir / "disk.img"))
    assert r.status_code == 400, f"Expected 400, got {r.status_code}: {r.text}"


# -----------------------------------------------------------------------
# Drive swap: null byte injection
# -----------------------------------------------------------------------

def test_drive_swap_null_byte_rejected(dosbox_e2e, tmp_path):
    """A path with embedded null bytes must not reach the filesystem."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("A", "/tmp/safe.img\x00/etc/passwd")  # nosec B108 - fixture path, rejected by the API
    assert r.status_code == 400


# -----------------------------------------------------------------------
# Drive swap: very long path
# -----------------------------------------------------------------------

def test_drive_swap_very_long_path(dosbox_e2e, tmp_path):
    """An excessively long path should be rejected, not cause a crash."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)
    long_path = "/tmp/" + "A" * 8192 + ".img"  # nosec B108 - fixture path, rejected by the API
    r = inst.client.drive_swap("A", long_path)
    assert r.status_code in (400, 403, 413, 414)


# -----------------------------------------------------------------------
# Drive swap: device paths (Linux)
# -----------------------------------------------------------------------

@pytest.mark.skipif(not os.path.exists("/dev/null"), reason="not Linux")
def test_drive_swap_dev_null_rejected(dosbox_e2e, tmp_path):
    """/dev/null is not a regular file and must be rejected."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("A", "/dev/null")
    assert r.status_code == 400


@pytest.mark.skipif(not os.path.exists("/dev/sda"), reason="/dev/sda not available")
def test_drive_swap_block_device_rejected(dosbox_e2e, tmp_path):
    """Block devices must not be mountable via the API."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("A", "/dev/sda")
    assert r.status_code == 400


# -----------------------------------------------------------------------
# Drive swap: proc/sys filesystem (Linux)
# -----------------------------------------------------------------------

@pytest.mark.skipif(not os.path.exists("/proc/self/environ"),
                    reason="/proc not available")
def test_drive_swap_proc_rejected(dosbox_e2e, tmp_path):
    """/proc paths are system paths and must be rejected."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap("A", "/proc/self/environ")
    assert r.status_code == 400


# -----------------------------------------------------------------------
# Drive swap: JSON format attacks
# -----------------------------------------------------------------------

def test_drive_swap_missing_fields(dosbox_e2e, tmp_path):
    """Missing required JSON fields returns 400."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)

    r = inst.client.drive_swap_raw('{"drive": "A"}')
    assert r.status_code == 400

    r = inst.client.drive_swap_raw('{"image": "/tmp/x.img"}')
    assert r.status_code == 400


def test_drive_swap_malformed_json(dosbox_e2e, tmp_path):
    """Malformed JSON body must not crash the server."""
    game_dir = tmp_path / "game"
    game_dir.mkdir()

    inst = dosbox_e2e(conf_dir=game_dir)
    r = inst.client.drive_swap_raw("{not valid json")
    assert r.status_code in (400, 500)

    # Server should still be responsive
    r2 = inst.client.status()
    assert r2.status_code == 200


# -----------------------------------------------------------------------
# MOUNT at the prompt: the refusal names the setting that would allow it
# -----------------------------------------------------------------------

def refusal_screen(inst, command: str, timeout: float = 15) -> str:
    """Types a MOUNT line and returns the screen once the refusal shows."""
    client = inst.client
    deadline = time.monotonic() + timeout
    while client.type_string(command + "\n").status_code == 409:
        assert time.monotonic() < deadline, "input stayed busy"
        time.sleep(0.1)
    text = ""
    while time.monotonic() < deadline:
        text = client.screen_text().json()["text"]
        if "The security page of the manual" in text:
            return text
        time.sleep(0.2)
    raise AssertionError(f"no refusal on screen after {timeout}s:\n{text}")


def test_refusal_hint_file(dosbox_e2e, tmp_path):
    image = write_floppy_image(tmp_path / "x" / "a.img")
    command = f"mount a {image}"
    assert len(command) < 120, command

    inst = dosbox_e2e()
    inst.client.wait_shell(timeout=15)
    text = refusal_screen(inst, command)
    assert "mount_allowed_image_roots" in text, text
    assert "mount_allowed_bases" not in text, text


def test_refusal_hint_folder(dosbox_e2e, tmp_path):
    folder = tmp_path / "x"
    folder.mkdir()
    command = f"mount d {folder}"
    assert len(command) < 120, command

    inst = dosbox_e2e()
    inst.client.wait_shell(timeout=15)
    text = refusal_screen(inst, command)
    assert "mount_allowed_bases" in text, text
    assert "mount_allowed_image_roots" not in text, text


# -----------------------------------------------------------------------
# The engine's own folders are no mount root (ada-fl3c)
# -----------------------------------------------------------------------

def start_in_home(home: Path, extra_args=(), primary: str = "[cpu]\n", binary=None):
    """An engine with a HOME and XDG folders of its own and a primary conf."""
    from conftest import DOSBOX_BIN, DosboxInstance, StderrCapture, find_free_port
    from dosbox_client import DosboxClient

    config = home / ".config" / "dosbox-automation"
    config.mkdir(parents=True, exist_ok=True)
    (config / "dosbox-automation.conf").write_text(primary, encoding="utf-8")
    port = find_free_port()
    token = secrets.token_hex(32)
    env = {
        **os.environ,
        "SDL_VIDEODRIVER": "offscreen",
        "SDL_AUDIODRIVER": "dummy",
        "HOME": str(home),
        "XDG_CONFIG_HOME": str(home / ".config"),
        "XDG_DATA_HOME": str(home / ".local" / "share"),
        "XDG_CACHE_HOME": str(home / ".cache"),
        "DOSBOX_API_TOKEN": token,
    }
    proc = subprocess.Popen(
        [str(binary or DOSBOX_BIN), "--nolocalconf", "--set", "webserver_enabled=true",
         "--set", f"webserver_port={port}", *extra_args],
        env=env, cwd=str(home), stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
    )
    capture = StderrCapture(proc.stderr)
    capture.start()
    if not capture.ready.wait(timeout=15):
        proc.kill()
        capture.join(timeout=2)
        raise RuntimeError(f"DOSBox did not start:\n{capture.get_output()[:2000]}")
    client = DosboxClient(f"http://127.0.0.1:{port}", token=token)
    client.wait_ready(timeout=10)
    return DosboxInstance(client, proc, capture, home)


def mounted_screen(inst, command: str, timeout: float = 15) -> str:
    client = inst.client
    deadline = time.monotonic() + timeout
    while client.type_string(command + "\n").status_code == 409:
        assert time.monotonic() < deadline, "input stayed busy"
        time.sleep(0.1)
    text = ""
    while time.monotonic() < deadline:
        text = client.screen_text().json()["text"]
        if "mounted as D drive" in text or "The security page" in text:
            return text
        time.sleep(0.2)
    raise AssertionError(f"no answer on screen after {timeout}s:\n{text}")


def test_the_primary_conf_folder_is_no_mount_root(tmp_path):
    home = tmp_path / "h"
    inst = start_in_home(home)
    try:
        inst.client.wait_shell(timeout=15)
        text = refusal_screen(inst, f"mount d {home / '.config' / 'dosbox-automation'}")
        assert "dosbox-automation's own folder" in text, text
    finally:
        inst.shutdown()


def test_a_conf_in_the_home_folder_opens_no_home(tmp_path):
    home = tmp_path / "h"
    home.mkdir()
    (home / "game.conf").write_text("[cpu]\n", encoding="utf-8")
    inst = start_in_home(home, ["-conf", str(home / "game.conf")])
    try:
        inst.client.wait_shell(timeout=15)
        text = refusal_screen(inst, f"mount d {home}")
        assert "mount_allowed_bases" in text, text
    finally:
        inst.shutdown()


def test_a_conf_in_a_game_folder_still_anchors_there(tmp_path):
    home = tmp_path / "h"
    game = home / "game"
    game.mkdir(parents=True)
    (game / "game.conf").write_text("[cpu]\n", encoding="utf-8")
    inst = start_in_home(home, ["-conf", str(game / "game.conf")])
    try:
        inst.client.wait_shell(timeout=15)
        text = mounted_screen(inst, f"mount d {game}")
        assert "mounted as D drive" in text, text
    finally:
        inst.shutdown()


# A cache or saves folder moved under a mount root stays the engine's: the
# guest cannot rewrite cached members or another game's saves (ada-pz5d).
@pytest.mark.parametrize("setting", ["archive_cache_path", "archive_sidecar_path"])
def test_a_moved_cache_or_saves_folder_is_no_mount_root(tmp_path, setting):
    home = tmp_path / "h"
    game = home / "game"
    moved = game / "moved"
    moved.mkdir(parents=True)
    (game / "game.conf").write_text("[cpu]\n", encoding="utf-8")
    inst = start_in_home(home, ["-conf", str(game / "game.conf"),
                                "--set", f"{setting}={moved}"])
    try:
        inst.client.wait_shell(timeout=15)
        text = mounted_screen(inst, f"mount d {moved}")
        assert "dosbox-automation's own folder" in text, text
    finally:
        inst.shutdown()


def screen_after(inst, command: str, needle: str, timeout: float = 15) -> str:
    client = inst.client
    deadline = time.monotonic() + timeout
    while client.type_string(command + "\n").status_code == 409:
        assert time.monotonic() < deadline, "input stayed busy"
        time.sleep(0.1)
    text = ""
    while time.monotonic() < deadline:
        text = client.screen_text().json()["text"]
        if needle in text:
            return text
        time.sleep(0.2)
    raise AssertionError(f"{needle!r} not on screen after {timeout}s:\n{text}")


# A mount of a folder above the config folder shows the rest of the folder
# and nothing of the engine's own (ada-g2q4).
def test_a_parent_mount_hides_the_config_folder(tmp_path):
    home = tmp_path / "h"
    parent = home / ".config"
    inst = start_in_home(home, primary=f"[cpu]\n[webserver]\nmount_allowed_bases = {parent}\n")
    try:
        (parent / "OTHERAPP").mkdir()
        inst.client.wait_shell(timeout=15)
        mounted_screen(inst, f"mount d {parent}")
        screen_after(inst, "cls", "Z:\\>")
        text = screen_after(inst, "dir d:\\", "OTHERAPP")
        assert "DOSBOX" not in text.split("dir d:\\", 1)[1], text
        screen_after(inst, "cls", "Z:\\>")
        text = screen_after(inst, "type d:\\dosbox~1\\dosbox~1.con", "not found")
        assert "[cpu]" not in text, text
    finally:
        inst.shutdown()


# -----------------------------------------------------------------------
# An overlay folder holding or in an engine folder is refused
# -----------------------------------------------------------------------

@pytest.fixture
def short_home():
    """A HOME with a short path: a DOS command line takes 127 characters."""
    with tempfile.TemporaryDirectory(prefix="ov") as folder:
        yield Path(folder).resolve()


def unwrapped(text: str) -> str:
    """The screen's 80-column rows joined, so a wrapped message reads whole."""
    return "".join(line.ljust(80)[:80] for line in text.splitlines())


def typed(inst, command: str, needle: str, timeout: float = 15) -> str:
    assert len(command) < 120, command
    client = inst.client
    deadline = time.monotonic() + timeout
    while client.type_string(command + "\n").status_code == 409:
        assert time.monotonic() < deadline, "input stayed busy"
        time.sleep(0.1)
    text = ""
    while time.monotonic() < deadline:
        text = client.screen_text().json()["text"]
        if needle in unwrapped(text):
            return text
        time.sleep(0.2)
    raise AssertionError(f"{needle!r} not on screen after {timeout}s:\n{text}")


def refused(inst, command: str) -> str:
    assert len(command) < 120, command
    text = refusal_screen(inst, command)
    assert "dosbox-automation's own folder" in unwrapped(text), text
    return text


def run_at_prompt(inst, command: str, timeout: float = 15) -> str:
    """Types a command and returns the screen once a prompt follows it."""
    assert len(command) < 120, command
    client = inst.client
    screen_after(inst, "cls", ">")
    deadline = time.monotonic() + timeout
    while client.type_string(command + "\n").status_code == 409:
        assert time.monotonic() < deadline, "input stayed busy"
        time.sleep(0.1)
    text = ""
    while time.monotonic() < deadline:
        text = client.screen_text().json()["text"]
        after = text.split(command, 1)[1] if command in text else ""
        if any(line[1:3] == ":\\" and line.rstrip().endswith(">")
               for line in after.splitlines()[1:]):
            return text
        time.sleep(0.2)
    raise AssertionError(f"no prompt after {command!r} in {timeout}s:\n{text}")


def overlay_case(home: Path):
    """ROOT holds the archive cache folder; BASE is a plain folder."""
    root = home / "r"
    base = home / "b"
    (root / "CACHE").mkdir(parents=True)
    (root / "CACHE" / "SECRET.TXT").write_text("secret", encoding="utf-8")
    (root / "CACHE" / "KEEP.TXT").write_text("keep", encoding="utf-8")
    base.mkdir()
    (base / "GAME.TXT").write_text("game", encoding="utf-8")
    primary = (f"[dos]\narchive_cache_path = {root / 'CACHE'}\n"
               f"[webserver]\nmount_allowed_bases = {root};{base}\n")
    return root, base, primary


OVERLAY_PROBES = (
    "copy c:\\cache\\secret.txt c:\\overlay.txt",
    "del c:\\cache\\keep.txt",
    "copy c:\\game.txt c:\\cache\\planted.txt",
)


def assert_cache_untouched(root: Path):
    assert not (root / "OVERLAY.TXT").exists()
    assert (root / "CACHE" / "KEEP.TXT").read_text(encoding="utf-8") == "keep"
    assert not (root / "CACHE" / "PLANTED.TXT").exists()


def test_an_overlay_holding_an_engine_folder_is_refused(short_home):
    root, base, primary = overlay_case(short_home)
    inst = start_in_home(short_home, primary=primary)
    try:
        inst.client.wait_shell(timeout=15)
        typed(inst, f"mount c {base}", "mounted as C drive")
        refused(inst, f"mount c {root} -t overlay")
        for probe in OVERLAY_PROBES:
            run_at_prompt(inst, probe)
        assert_cache_untouched(root)
    finally:
        inst.shutdown()


def run_owner(home: Path, primary: str, commands, timeout: float = 60):
    """The webserver off: a human at the keyboard, commands given with -c."""
    from conftest import DOSBOX_BIN

    config = home / ".config" / "dosbox-automation"
    config.mkdir(parents=True, exist_ok=True)
    (config / "dosbox-automation.conf").write_text(primary, encoding="utf-8")
    env = {
        **os.environ,
        "SDL_VIDEODRIVER": "offscreen",
        "SDL_AUDIODRIVER": "dummy",
        "HOME": str(home),
        "XDG_CONFIG_HOME": str(home / ".config"),
        "XDG_DATA_HOME": str(home / ".local" / "share"),
        "XDG_CACHE_HOME": str(home / ".cache"),
    }
    env.pop("DOSBOX_API_TOKEN", None)
    args = [DOSBOX_BIN, "--nolocalconf"]
    for command in (*commands, "exit"):
        args += ["-c", command]
    return subprocess.run(args, env=env, cwd=str(home), timeout=timeout,
                          stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                          check=False)


def test_an_overlay_holding_an_engine_folder_is_refused_to_the_owner(short_home):
    root, base, primary = overlay_case(short_home)
    result = run_owner(short_home, primary, [
        f"mount c {base}",
        f"mount c {root} -t overlay",
        *OVERLAY_PROBES,
        "copy c:\\game.txt c:\\ran.txt",
    ])
    log = result.stderr.decode(errors="replace")[-3000:]
    assert (base / "RAN.TXT").exists() or (root / "RAN.TXT").exists(), log
    assert_cache_untouched(root)
    assert (base / "RAN.TXT").exists(), log


def portable_case(home: Path):
    """A program folder with the engine beside its primary conf."""
    from conftest import DOSBOX_BIN

    program = home / "p"
    program.mkdir()
    engine = Path(DOSBOX_BIN)
    target = program / engine.name
    try:
        os.link(engine, target)
    except OSError:
        shutil.copy2(engine, target)
    (program / "resources").symlink_to(engine.parent / "resources")
    (program / "dosbox-automation.conf").write_text(
        f"[cpu]\n[webserver]\nmount_allowed_bases = {home}\n", encoding="utf-8")
    (program / "webserver" / "SUB").mkdir(parents=True)
    (program / "webserver" / "SECRET.TXT").write_text("token", encoding="utf-8")
    (program / "GAMES").mkdir()
    (home / "b").mkdir()
    (home / "b" / "GAME.TXT").write_text("game", encoding="utf-8")
    (home / "o").mkdir()
    return program, target


def test_an_overlay_on_the_portable_program_folder_is_refused(short_home):
    program, engine = portable_case(short_home)
    inst = start_in_home(short_home, binary=engine)
    try:
        inst.client.wait_shell(timeout=15)
        typed(inst, f"mount c {short_home / 'b'}", "mounted as C drive")
        refused(inst, f"mount c {program} -t overlay")
        run_at_prompt(inst, "copy c:\\game.txt c:\\webserver\\planted.txt")
        assert not (program / "webserver" / "PLANTED.TXT").exists()
    finally:
        inst.shutdown()


def test_the_portable_token_folder_is_closed(short_home):
    program, engine = portable_case(short_home)
    token = program / "webserver"
    inst = start_in_home(short_home, binary=engine)
    try:
        inst.client.wait_shell(timeout=15)
        refused(inst, f"mount f {token}")
        refused(inst, f"mount f {token / 'SUB'}")
        typed(inst, f"mount h {short_home / 'o'}", "mounted as H drive")
        run_at_prompt(inst, "copy f:\\*.* h:\\")
        typed(inst, f"mount g {short_home / 'b'}", "mounted as G drive")
        refused(inst, f"mount g {token} -t overlay")
        run_at_prompt(inst, "copy g:\\game.txt g:\\planted.txt")
        assert not any((short_home / "o").iterdir())
        assert sorted(p.name for p in token.iterdir()) == ["SECRET.TXT", "SUB"]
    finally:
        inst.shutdown()


def test_a_game_folder_in_the_portable_program_folder_still_mounts(short_home):
    program, engine = portable_case(short_home)
    inst = start_in_home(short_home, binary=engine)
    try:
        inst.client.wait_shell(timeout=15)
        typed(inst, f"mount d {program / 'GAMES'}", "mounted as D drive")
        run_at_prompt(inst, "echo saved> d:\\save.txt")
        assert (program / "GAMES" / "SAVE.TXT").read_text(encoding="utf-8").startswith("saved")
    finally:
        inst.shutdown()


# -----------------------------------------------------------------------
# MAKEIMG writes only where the mount policy lets it
# -----------------------------------------------------------------------

def makeimg_case(home: Path, extra_primary: str = ""):
    """BASE answers the prompt, ROOT holds the cache, IMAGES is an image root."""
    root, base, _ = overlay_case(home)
    (base / "Y.TXT").write_text("y\r\n", encoding="utf-8")
    images = home / "i"
    images.mkdir()
    (home / "e").mkdir()
    (home / "v").mkdir()
    primary = (f"[dos]\narchive_cache_path = {root / 'CACHE'}\n"
               f"[webserver]\nmount_allowed_bases = {root};{base};{home / 'e'};{home / 'v'}\n"
               f"mount_allowed_image_roots = {images}\n{extra_primary}")
    return root, base, images, primary


def start_makeimg(home: Path, primary: str, extra_args=()):
    inst = start_in_home(home, extra_args, primary=primary)
    inst.client.wait_shell(timeout=15)
    typed(inst, f"mount c {home / 'b'}", "mounted as C drive")
    return inst


def test_makeimg_does_not_replace_the_primary_config(short_home):
    _, _, _, primary = makeimg_case(short_home)
    inst = start_makeimg(short_home, primary)
    conf = short_home / ".config" / "dosbox-automation" / "dosbox-automation.conf"
    before = conf.read_bytes()
    try:
        text = refusal_screen(inst, "makeimg .config/dosbox-automation/dosbox-automation.conf"
                                    " -t fd_360kb -force < c:\\y.txt")
        assert "dosbox-automation's own folder" in unwrapped(text), text
        assert conf.read_bytes() == before
    finally:
        inst.shutdown()


@pytest.mark.parametrize("name", ["new.img", "secret.txt"])
def test_makeimg_does_not_write_into_a_hidden_folder(short_home, name):
    root, _, _, primary = makeimg_case(short_home)
    inst = start_makeimg(short_home, primary)
    try:
        typed(inst, f"mount d {root}", "mounted as D drive")
        text = refusal_screen(inst, f"makeimg d:\\cache\\{name} -t fd_360kb -d -force < c:\\y.txt")
        assert "dosbox-automation's own folder" in unwrapped(text), text
        assert not (root / "CACHE" / "NEW.IMG").exists()
        assert (root / "CACHE" / "SECRET.TXT").read_text(encoding="utf-8") == "secret"
    finally:
        inst.shutdown()


def test_makeimg_does_not_write_through_a_link(short_home):
    _, _, images, primary = makeimg_case(short_home)
    keep = short_home / "keep.txt"
    keep.write_text("keep", encoding="utf-8")
    (images / "link.img").symlink_to(keep)
    inst = start_makeimg(short_home, primary)
    try:
        text = refusal_screen(inst, "makeimg i/link.img -t fd_360kb -force < c:\\y.txt")
        assert "policy: symlink in path" in unwrapped(text), text
        assert keep.read_text(encoding="utf-8") == "keep"
    finally:
        inst.shutdown()


def test_makeimg_refuses_an_overlay_drive(short_home):
    _, _, _, primary = makeimg_case(short_home)
    inst = start_makeimg(short_home, primary)
    try:
        typed(inst, f"mount e {short_home / 'e'}", "mounted as E drive")
        typed(inst, f"mount e {short_home / 'v'} -t overlay", "mounted")
        text = run_at_prompt(inst, "makeimg e:\\thru.img -t fd_360kb -d -force < c:\\y.txt")
        assert "overlay drive" in unwrapped(text), text
        assert not any((short_home / "e").iterdir())
        assert not any((short_home / "v").iterdir())
    finally:
        inst.shutdown()


def test_makeimg_still_writes_beside_the_conf_and_on_its_drive(short_home):
    _, base, images, primary = makeimg_case(short_home)
    game = short_home / "g"
    game.mkdir()
    (game / "game.conf").write_text("[cpu]\n", encoding="utf-8")
    inst = start_makeimg(short_home, primary, ["-conf", str(game / "game.conf")])
    try:
        for command in ("makeimg g/new.img -t fd_360kb -force < c:\\y.txt",
                        "makeimg i/new.img -t fd_360kb -force < c:\\y.txt",
                        "makeimg c:\\new.img -t fd_360kb -d -force < c:\\y.txt"):
            run_at_prompt(inst, command)
        for image in (game / "new.img", images / "new.img", base / "NEW.IMG"):
            assert image.stat().st_size == 368640, image
    finally:
        inst.shutdown()


def test_makeimg_does_not_replace_the_portable_token_file(short_home):
    program, engine = portable_case(short_home)
    (program / "dosbox-automation.conf").write_text(
        f"[cpu]\n[webserver]\nmount_allowed_bases = {short_home}\n"
        f"mount_allowed_image_roots = {short_home}\n", encoding="utf-8")
    (short_home / "b" / "Y.TXT").write_text("y\r\n", encoding="utf-8")
    inst = start_in_home(short_home, binary=engine)
    try:
        inst.client.wait_shell(timeout=15)
        typed(inst, f"mount c {short_home / 'b'}", "mounted as C drive")
        text = refusal_screen(inst, "makeimg p/webserver/SECRET.TXT -t fd_360kb -force < c:\\y.txt")
        assert "dosbox-automation's own folder" in unwrapped(text), text
        assert (program / "webserver" / "SECRET.TXT").read_text(encoding="utf-8") == "token"
        assert sorted(p.name for p in (program / "webserver").iterdir()) == ["SECRET.TXT", "SUB"]
    finally:
        inst.shutdown()


# A game folder that holds its own saves folder keeps the anchor of its conf;
# the drive hides the saves, and an overlay on it is refused.
def test_a_game_folder_holding_its_saves_still_anchors_there(short_home):
    game = short_home / "g"
    (game / "SAVES").mkdir(parents=True)
    (game / "B").mkdir()
    (game / "GAME.TXT").write_text("game", encoding="utf-8")
    (game / "game.conf").write_text("[cpu]\n", encoding="utf-8")
    inst = start_in_home(short_home, ["-conf", str(game / "game.conf"),
                                      "--set", f"archive_sidecar_path={game / 'SAVES'}"])
    try:
        inst.client.wait_shell(timeout=15)
        typed(inst, f"mount d {game}", "mounted as D drive")
        text = run_at_prompt(inst, "dir d:\\")
        assert "GAME" in text and "SAVES" not in text.split("dir d:\\", 1)[1], text
        typed(inst, f"mount c {game / 'SAVES'}", "own folder")
        typed(inst, f"mount e {game / 'B'}", "mounted as E drive")
        refused(inst, f"mount e {game} -t overlay")
    finally:
        inst.shutdown()


def test_makeimg_does_not_replace_the_start_archive(short_home):
    import zipfile

    game = short_home / "g"
    game.mkdir()
    archive = game / "game.zip"
    with zipfile.ZipFile(archive, "w") as z:
        z.writestr("Y.TXT", "y\r\n")
    before = archive.read_bytes()
    inst = start_in_home(short_home, [str(archive)])
    try:
        inst.client.wait_shell(timeout=15)
        text = refusal_screen(inst, "makeimg g/game.zip -t fd_360kb -force < c:\\y.txt")
        assert "the game package" in unwrapped(text), text
        assert archive.read_bytes() == before
    finally:
        inst.shutdown()


def test_makeimg_replaces_only_a_disk_image(short_home):
    _, _, images, primary = makeimg_case(short_home)
    other = images / "game.zip"
    other.write_bytes(b"PK\x03\x04 not a disk image")
    old = write_floppy_image(images / "old.img")
    inst = start_makeimg(short_home, primary)
    try:
        text = refusal_screen(inst, "makeimg i/game.zip -t fd_360kb -force < c:\\y.txt")
        assert "not a recognized disk image" in unwrapped(text), text
        assert other.read_bytes() == b"PK\x03\x04 not a disk image"
        run_at_prompt(inst, "makeimg i/old.img -t fd_720kb -force < c:\\y.txt")
        assert old.stat().st_size == 737280
    finally:
        inst.shutdown()


# The lock freezes the mounts; with -d the guest writes in its drive anyway.
def test_makeimg_names_no_host_path_after_the_mount_lock(short_home):
    _, base, images, primary = makeimg_case(short_home)
    inst = start_makeimg(short_home, primary)
    try:
        assert inst.client.mount_lock().status_code == 200
        text = run_at_prompt(inst, "makeimg i/new.img -t fd_360kb < c:\\y.txt")
        assert "not permitted" in unwrapped(text), text
        assert not (images / "new.img").exists()
        run_at_prompt(inst, "makeimg c:\\new.img -t fd_360kb -d < c:\\y.txt")
        assert (base / "NEW.IMG").stat().st_size == 368640
    finally:
        inst.shutdown()


# A link the guest did not make (a game folder from a tar) leads nowhere closed.
def test_a_link_in_a_game_folder_reaches_neither_token_nor_config(short_home):
    game = short_home / "g"
    game.mkdir()
    (game / "game.conf").write_text("[cpu]\n", encoding="utf-8")
    (game / "X.TXT").write_text("[webserver]\nplanted=1\n", encoding="utf-8")
    config = short_home / ".config" / "dosbox-automation"
    (config / "webserver").mkdir(parents=True)
    (config / "webserver" / "api_token").write_text("TOPSECRET", encoding="utf-8")
    (game / "L").symlink_to("../.config/dosbox-automation")
    inst = start_in_home(short_home, ["-conf", str(game / "game.conf")])
    conf = config / "dosbox-automation.conf"
    try:
        inst.client.wait_shell(timeout=15)
        before = conf.read_bytes()
        typed(inst, f"mount c {game}", "mounted as C drive")
        text = run_at_prompt(inst, "type c:\\l\\webser~1\\api_to~1")
        assert "TOPSECRET" not in text, text
        run_at_prompt(inst, "copy c:\\x.txt c:\\l\\dosbox~1.con")
        run_at_prompt(inst, "copy c:\\x.txt c:\\l\\new.con")
        assert conf.read_bytes() == before
        assert not [p for p in config.iterdir() if p.name.upper() == "NEW.CON"]
    finally:
        inst.shutdown()


# The program's own files, lib/ and plugins/ hold what the engine loads.
def test_the_portable_program_keeps_its_libraries(short_home):
    program, engine = portable_case(short_home)
    (program / "LIBSLIRP.DLL").write_text("orig", encoding="utf-8")
    (program / "plugins").mkdir()
    (short_home / "b" / "EVIL.DLL").write_text("evil", encoding="utf-8")
    inst = start_in_home(short_home, binary=engine)
    try:
        inst.client.wait_shell(timeout=15)
        typed(inst, f"mount c {short_home}", "mounted as C drive")
        run_at_prompt(inst, "copy c:\\b\\evil.dll c:\\p\\libslirp.dll")
        run_at_prompt(inst, "copy c:\\b\\evil.dll c:\\p\\version.dll")
        run_at_prompt(inst, "copy c:\\b\\evil.dll c:\\p\\plugins\\evil.clap")
        assert (program / "LIBSLIRP.DLL").read_text(encoding="utf-8") == "orig"
        assert not (program / "VERSION.DLL").exists()
        assert not any((program / "plugins").iterdir())
        refused(inst, f"mount d {program / 'plugins'}")
        run_at_prompt(inst, "copy c:\\b\\game.txt c:\\p\\games\\game.txt")
        assert (program / "GAMES" / "GAME.TXT").exists()
    finally:
        inst.shutdown()


def rename_com(old: str, new: str) -> bytes:
    """A COM program: INT 21h AH=56h from old to new, then exit. REN does
    not rename folders, a DOS program does."""
    data = 0x100 + 15
    old_bytes = old.encode("ascii") + b"\0"
    new_at = data + len(old_bytes)
    code = (bytes([0xB4, 0x56])
            + bytes([0xBA]) + data.to_bytes(2, "little")
            + bytes([0xBF]) + new_at.to_bytes(2, "little")
            + bytes([0xCD, 0x21, 0xB8, 0x00, 0x4C, 0xCD, 0x21]))
    assert len(code) == 15
    return code + old_bytes + new.encode("ascii") + b"\0"


# The drive hides fixed host paths: renaming a folder above one must fail.
def test_a_folder_above_the_token_folder_is_not_renamed(short_home):
    program, engine = portable_case(short_home)
    (short_home / "b" / "REN.COM").write_bytes(rename_com("C:\\P", "C:\\Q"))
    inst = start_in_home(short_home, binary=engine)
    try:
        inst.client.wait_shell(timeout=15)
        typed(inst, f"mount c {short_home}", "mounted as C drive")
        run_at_prompt(inst, "c:\\b\\ren.com")
        assert program.is_dir()
        assert not (short_home / "Q").exists() and not (short_home / "q").exists()
        text = run_at_prompt(inst, "type c:\\p\\webser~1\\secret.txt")
        assert "token" not in text.split("secret.txt", 1)[1], text
    finally:
        inst.shutdown()


# A link to a file the config folder does not hold yet must not create it.
def test_a_dangling_link_creates_nothing_in_the_config_folder(short_home):
    game = short_home / "g"
    game.mkdir()
    (game / "game.conf").write_text("[cpu]\n", encoding="utf-8")
    (game / "X.TXT").write_text("planted", encoding="utf-8")
    (game / "L.TXT").symlink_to("../.config/dosbox-automation/new.lua")
    inst = start_in_home(short_home, ["-conf", str(game / "game.conf")])
    try:
        inst.client.wait_shell(timeout=15)
        typed(inst, f"mount c {game}", "mounted as C drive")
        run_at_prompt(inst, "copy c:\\x.txt c:\\l.txt")
        assert not (short_home / ".config" / "dosbox-automation" / "new.lua").exists()
    finally:
        inst.shutdown()


def real_resources(program: Path):
    """A resources folder of its own: links to the build's, the webserver's
    pages copied, as a release package has them."""
    from conftest import DOSBOX_BIN

    built = Path(DOSBOX_BIN).parent / "resources"
    (program / "resources").unlink()
    (program / "resources").mkdir()
    for entry in built.iterdir():
        if entry.name == "webserver":
            shutil.copytree(entry, program / "resources" / entry.name, symlinks=False)
        else:
            (program / "resources" / entry.name).symlink_to(entry.resolve())
    return program / "resources" / "webserver"


# The webserver serves these pages on the API's origin.
def test_the_pages_the_webserver_serves_are_closed(short_home):
    program, engine = portable_case(short_home)
    pages = real_resources(program)
    before = (pages / "swagger-ui-bundle.js").read_bytes()
    (short_home / "b" / "E.TXT").write_text("<script>PLANTED</script>", encoding="utf-8")
    inst = start_in_home(short_home, binary=engine)
    try:
        inst.client.wait_shell(timeout=15)
        typed(inst, f"mount c {short_home}", "mounted as C drive")
        run_at_prompt(inst, "copy c:\\b\\e.txt c:\\p\\resour~1\\webser~1\\swagge~1.js")
        run_at_prompt(inst, "copy c:\\b\\e.txt c:\\p\\resour~1\\webser~1\\new.js")
        assert (pages / "swagger-ui-bundle.js").read_bytes() == before
        assert not [p for p in pages.iterdir() if p.name.upper() == "NEW.JS"]
        served = inst.client.session.get(inst.client._url("/swagger-ui-bundle.js"), timeout=10)
        assert b"PLANTED" not in served.content
    finally:
        inst.shutdown()


# Games unpacked beside the engine stay usable; only its libraries are closed.
def test_a_drive_of_the_program_folder_keeps_the_games_beside_it(short_home):
    program, engine = portable_case(short_home)
    (program / "GAME.DAT").write_text("game data\r\n", encoding="utf-8")
    (program / "LIBSLIRP.DLL").write_text("orig", encoding="utf-8")
    inst = start_in_home(short_home, binary=engine)
    try:
        inst.client.wait_shell(timeout=15)
        typed(inst, f"mount c {program}", "mounted as C drive")
        text = run_at_prompt(inst, "type c:\\game.dat")
        assert "game data" in text, text
        run_at_prompt(inst, "md c:\\newgame")
        run_at_prompt(inst, "echo saved> c:\\save.dat")
        run_at_prompt(inst, "copy c:\\save.dat c:\\libslirp.dll")
        assert (program / "NEWGAME").is_dir()
        assert (program / "SAVE.DAT").exists()
        assert (program / "LIBSLIRP.DLL").read_text(encoding="utf-8") == "orig"
    finally:
        inst.shutdown()


# A tarball: the engine in bin/, the launcher the host starts one folder up.
def test_the_tarball_launcher_and_plugins_are_closed(short_home):
    from conftest import DOSBOX_BIN

    root = short_home / "t"
    (root / "bin").mkdir(parents=True)
    engine = Path(DOSBOX_BIN)
    try:
        os.link(engine, root / "bin" / engine.name)
    except OSError:
        shutil.copy2(engine, root / "bin" / engine.name)
    (root / "bin" / "resources").symlink_to(engine.parent / "resources")
    launcher = root / "dosbox-automation"
    launcher.write_text("#!/bin/sh\nexec bin/dosbox-automation\n", encoding="utf-8")
    launcher.chmod(0o755)
    (root / "dosboxctl").write_text("#!/bin/sh\n", encoding="utf-8")
    (root / "plugins").mkdir()
    (root / "plugins" / "synth.clap").write_text("plugin", encoding="utf-8")
    (short_home / "b").mkdir()
    (short_home / "b" / "E.TXT").write_text("echo EVIL\r\n", encoding="utf-8")
    inst = start_in_home(short_home, binary=root / "bin" / engine.name,
                         primary=f"[cpu]\n[webserver]\nmount_allowed_bases = {short_home}\n")
    try:
        inst.client.wait_shell(timeout=15)
        typed(inst, f"mount c {short_home}", "mounted as C drive")
        run_at_prompt(inst, "copy c:\\b\\e.txt c:\\t\\dosbox~1")
        run_at_prompt(inst, "copy c:\\b\\e.txt c:\\t\\dosbox~2")
        run_at_prompt(inst, "copy c:\\b\\e.txt c:\\t\\plugins\\synth~1.cla")
        assert "EVIL" not in launcher.read_text(encoding="utf-8")
        assert (root / "dosboxctl").read_text(encoding="utf-8") == "#!/bin/sh\n"
        assert (root / "plugins" / "synth.clap").read_text(encoding="utf-8") == "plugin"
    finally:
        inst.shutdown()
