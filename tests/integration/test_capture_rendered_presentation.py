# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#
"""The mapper takes Alt+F5 only from a real window, so this runs on a private X server."""

import contextlib
import os
import shutil
import subprocess
import time
from pathlib import Path

import pytest
from conftest import DOSBOX_BIN

pytestmark = pytest.mark.skipif(
    not (shutil.which("Xvfb") and shutil.which("xdotool")),
    reason="needs Xvfb and xdotool")

PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"


def stop(process: subprocess.Popen) -> None:
    process.terminate()
    try:
        process.wait(10)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(10)


@contextlib.contextmanager
def private_display():
    read_fd, write_fd = os.pipe()
    xvfb = subprocess.Popen(
        ["Xvfb", "-displayfd", str(write_fd), "-screen", "0", "1024x768x24",
         "+extension", "GLX", "-nolisten", "tcp"],
        pass_fds=(write_fd,), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.close(write_fd)
    try:
        with os.fdopen(read_fd) as reader:
            number = reader.readline().strip()
        assert number, "Xvfb did not report its display"
        yield f":{number}"
    finally:
        stop(xvfb)


def engine_env(tmp_path: Path, display: str) -> dict[str, str]:
    env = {**os.environ, "DISPLAY": display, "HOME": str(tmp_path),
           "XDG_CONFIG_HOME": str(tmp_path / ".config"),
           "XDG_DATA_HOME": str(tmp_path / ".local" / "share"),
           "XDG_CACHE_HOME": str(tmp_path / ".cache"),
           "SDL_VIDEO_DRIVER": "x11", "SDL_AUDIODRIVER": "dummy"}
    for name in ("SDL_VIDEODRIVER", "WAYLAND_DISPLAY"):
        env.pop(name, None)
    return env


@pytest.mark.parametrize("mode", ["host-rate", "dos-rate"])
def test_alt_f5_writes_a_rendered_screenshot(tmp_path, mode):
    capture = tmp_path / "capture"
    log = tmp_path / "engine.log"
    with private_display() as display, log.open("wb") as log_file:
        env = engine_env(tmp_path, display)
        engine = subprocess.Popen(
            [DOSBOX_BIN, "--noprimaryconf", "--nolocalconf",
             "--set", "webserver_enabled=false",
             "--set", f"presentation_mode={mode}",
             "--set", f"capture_dir={capture}"],
            env=env, stdout=log_file, stderr=subprocess.STDOUT)
        try:
            window = subprocess.run(
                ["xdotool", "search", "--sync", "--pid", str(engine.pid)],
                env=env, capture_output=True, text=True, timeout=30).stdout.split()
            assert window, "the engine opened no window"
            # A key sent before the engine reads input is lost; send it again.
            for _ in range(5):
                subprocess.run(["xdotool", "key", "--window", window[-1], "alt+F5"],
                               env=env, check=True, timeout=10)
                deadline = time.monotonic() + 3
                while time.monotonic() < deadline and not list(capture.glob("*-rendered.png")):
                    time.sleep(0.2)
                if list(capture.glob("*-rendered.png")):
                    break
        finally:
            stop(engine)
    # A retry could land on a frame end even without the fix; the log keeps the miss.
    assert b"Failed to create file" not in log.read_bytes()
    shots = sorted(capture.glob("*-rendered.png"))
    assert shots and shots[0].name == "image0001-rendered.png"
    data = shots[0].read_bytes()
    assert data.startswith(PNG_SIGNATURE)
    assert data[-8:-4] == b"IEND"
