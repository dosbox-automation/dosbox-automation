// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "misc/log_signals.h"

loguru::SignalOptions LogSignals::Options()
{
	loguru::SignalOptions options = {};
	// SDL takes SIGTERM for a clean shutdown.
	options.sigterm = false;
	// loguru's stack trace allocates; after an abort inside the allocator
	// that waits on the allocator's own lock and the process never ends.
	options.unsafe_signal_handler = false;
	return options;
}
