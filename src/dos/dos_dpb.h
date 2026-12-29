// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#ifndef DOSBOX_DOS_DPB_H
#define DOSBOX_DOS_DPB_H

#include "dos/dos.h"

#include <cstdint>

// INT 21h function 53h in the layout of the given DOS version. Offsets wrap
// inside their segments, as LODSB and STOSB do.
void DOS_SetDpbFromBpb(uint16_t bpb_seg, uint16_t bpb_off, uint16_t dpb_seg,
                       uint16_t dpb_off, const DOS_Version& version);

#endif
