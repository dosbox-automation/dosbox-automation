# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#
"""Without a display server nobody asked for a video driver, so the engine
runs on SDL's offscreen driver instead of stopping (ada-uyh5); a driver
somebody asked for is never replaced."""

import os
import secrets
import subprocess
import sys
import time
from pathlib import Path

import pytest
from conftest import DOSBOX_BIN, WORKSPACE, start_dosbox_instance

DISPLAY_VARIABLES = ("DISPLAY", "WAYLAND_DISPLAY", "SDL_VIDEODRIVER", "SDL_VIDEO_DRIVER")

pytestmark = pytest.mark.skipif(
    not sys.platform.startswith(("linux", "freebsd")),
    reason="only an X11 or Wayland host can be without its display server",
)


# A DRM card that is not there, so SDL's console driver leaves the screen and
# keyboard of the machine under test alone.
NO_CONSOLE = {"SDL_KMSDRM_DEVICE_INDEX": "99"}


def run_without_display(tmp_path: Path, variables: dict) -> subprocess.CompletedProcess:
    home = tmp_path / "home"
    env = {k: v for k, v in os.environ.items() if k not in DISPLAY_VARIABLES}
    env.update({
        "HOME": str(home),
        "XDG_CONFIG_HOME": str(home / ".config"),
        "XDG_DATA_HOME": str(home / ".local" / "share"),
        "XDG_CACHE_HOME": str(home / ".cache"),
        "SDL_AUDIODRIVER": "dummy",
        **NO_CONSOLE,
        **variables,
    })
    return subprocess.run(  # nosec B603
        [DOSBOX_BIN, "--noprimaryconf", "--nolocalconf", "-c", "exit"],
        capture_output=True, text=True, timeout=60, env=env, cwd=tmp_path, check=False)


def test_without_a_display_server_the_engine_runs_offscreen(tmp_path):
    r = run_without_display(tmp_path, {})
    output = r.stdout + r.stderr
    assert r.returncode == 0, (r.returncode, output)
    assert "SDL: offscreen video initialised" in output, output
    assert "running without a window" in output, output


def test_a_requested_driver_that_does_not_start_is_not_replaced(tmp_path):
    r = run_without_display(tmp_path, {"SDL_VIDEODRIVER": "x11"})
    output = r.stdout + r.stderr
    assert r.returncode != 0, output
    assert "Failed to init SDL video" in output, output
    assert "offscreen" not in output, output


def test_without_a_display_server_the_api_reads_the_screen_and_a_frame():
    work = WORKSPACE / f"headless-{secrets.token_hex(4)}"
    instance = start_dosbox_instance(work, extra_env=NO_CONSOLE,
                                     unset_env=DISPLAY_VARIABLES)
    try:
        client = instance.client
        assert "Z:\\>" in client.wait_autoexec_done()
        client.type_string("ver\n")
        deadline = time.monotonic() + 20
        while "version" not in client.screen_text().json()["text"].lower():
            assert time.monotonic() < deadline, "VER never answered"
            time.sleep(0.2)
        frame = client.frame(fmt="png")
        assert frame.status_code == 200, frame.text
        assert frame.content.startswith(b"\x89PNG")
    finally:
        instance.shutdown()
    log = (work / "dosbox-stderr.log").read_text(encoding="utf-8")
    assert "running without a window" in log, log
