<!--
This file is part of the dosbox-automation Project.
License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
-->

# alsa-lib configuration files

`conf/` is the `src/conf/` tree of alsa-lib 1.2.15.3, the version the vcpkg
`alsa` port links statically into the Linux engine. The Makefiles are left
out; `COPYING` is alsa-lib's licence text (LGPL-2.1-or-later).

Source: https://github.com/alsa-project/alsa-lib/tree/v1.2.15.3/src/conf

The engine never reads these files from here. The Linux packages carry them
for machines that have no ALSA configuration of their own, both as
`share/dosbox-automation/alsa`. On a machine with `/usr/share/alsa/alsa.conf`
both packages use the machine's own files. The AppImage must not carry
`share/alsa`: sharun sets `ALSA_CONFIG_PATH` to a bundled `share/alsa` and
the machine's configuration would lose.
The MIDI output over the ALSA sequencer and SDL's ALSA audio driver need a
configuration to open anything.

## Updating

When the vcpkg baseline moves alsa to a new version, replace `conf/` and
`COPYING` with the files of the new tag and change the version above and in
`VERSION`. The AppImage and tarball builds stop when `VERSION` does not match
the alsa-lib version inside the packaged binary.
