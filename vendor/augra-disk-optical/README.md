<!-- This file is part of the dosbox-automation Project.
     License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net -->

# augra-disk optical (vendored)

The cue sheet parser and the track ranges of augra-disk, the house's disk
image library by Augra Sjáandi. The archive reader uses them to find the
data track of a CD image (design
`2026-11-13-archives-on-cd-drives.md`, D7; ticket ada-deu0).

Taken from augra-disk at commit 47c9cf3 (2026-11-06), `src/optical/`, with
Augra's consent (2026-11-13). The four files are unchanged and keep their
own license header (GPL-3.0-or-later). Only `parse_cue` and
`compute_track_ranges` are used: the readers that hold a whole track in
memory are not called. Changes go to augra-disk first and are copied here
again, never edited in this folder.
