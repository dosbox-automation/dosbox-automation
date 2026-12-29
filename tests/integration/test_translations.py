# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#
"""Every translation catalogue passes gettext's format check: a translated
message with other format specifiers than the original reads arguments that
are not there, and one that ends differently breaks the line layout."""

import shutil
import subprocess
from pathlib import Path

import pytest

TRANSLATIONS = Path(__file__).resolve().parents[2] / "resources" / "translations"
CATALOGUES = sorted(TRANSLATIONS.glob("*.po"))
MSGFMT = shutil.which("msgfmt")


def test_the_catalogues_are_found():
    assert len(CATALOGUES) >= 8, CATALOGUES


@pytest.mark.skipif(MSGFMT is None, reason="gettext's msgfmt is not installed on this host")
@pytest.mark.parametrize("catalogue", CATALOGUES, ids=lambda p: p.name)
def test_catalogue_passes_the_format_check(catalogue, tmp_path):
    r = subprocess.run(  # nosec B603
        [MSGFMT, "--check-format", "-o", str(tmp_path / "out.mo"), str(catalogue)],
        capture_output=True, text=True, timeout=120, check=False)
    assert r.returncode == 0, r.stderr
