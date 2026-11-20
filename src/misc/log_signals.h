// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#ifndef DOSBOX_MISC_LOG_SIGNALS_H
#define DOSBOX_MISC_LOG_SIGNALS_H

#include "loguru/loguru.hpp"

namespace LogSignals {

// The signals loguru takes at the engine's start, and what its handler may do.
loguru::SignalOptions Options();

} // namespace LogSignals

#endif // DOSBOX_MISC_LOG_SIGNALS_H
