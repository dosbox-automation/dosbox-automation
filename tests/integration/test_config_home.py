# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#
"""XDG_CONFIG_HOME may name a folder that does not exist yet, on every host
but macOS, which keeps to ~/Library."""

import os
import subprocess
import sys

import pytest
from conftest import DOSBOX_BIN


@pytest.mark.skipif(sys.platform == "darwin", reason="macOS does not read XDG_CONFIG_HOME")
@pytest.mark.parametrize("folder", ["new", "new/and/deep", "für/new"])
def test_a_missing_config_home_is_created_with_its_parents(tmp_path, folder):
    config_home = tmp_path / folder
    env = {
        **os.environ,
        "HOME": str(tmp_path),
        "XDG_CONFIG_HOME": str(config_home),
        "XDG_DATA_HOME": str(tmp_path / "data"),
        "XDG_CACHE_HOME": str(tmp_path / "cache"),
        "SDL_VIDEODRIVER": "offscreen",
        "SDL_AUDIODRIVER": "dummy",
    }
    done = subprocess.run([DOSBOX_BIN, "--nolocalconf", "-c", "exit"], env=env, cwd=tmp_path,
                          capture_output=True, timeout=60, check=False)
    output = (done.stdout + done.stderr).decode("utf-8", errors="replace")
    assert done.returncode == 0, output[-2000:]
    assert "Can't create config directory" not in output
    assert (config_home / "dosbox-automation" / "dosbox-automation.conf").is_file()
