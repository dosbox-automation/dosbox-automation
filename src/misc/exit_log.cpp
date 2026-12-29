// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "misc/exit_log.h"

#include "augra/log.h"
#include "utils/checks.h"

#include <atomic>
#include <cstdio>

CHECK_NARROWING();

namespace ExitLog {

namespace {

std::atomic<bool> logger_down = false;

} // namespace

void MarkLoggerDown()
{
	logger_down = true;
}

void Warn(const char* component, const std::string& message)
{
	if (logger_down) {
		std::fprintf(stderr, "[WARN] %s: %s\n", component, message.c_str());
		return;
	}
	augra::log_warn(component, "%s", message.c_str());
}

} // namespace ExitLog
