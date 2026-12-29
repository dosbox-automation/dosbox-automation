// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#ifndef DOSBOX_EXIT_LOG_H
#define DOSBOX_EXIT_LOG_H

#include <string>

// augra-log's logger is a function-local static, so the statics built before
// it outlive it; what they log while being destroyed comes here.
namespace ExitLog {

// main registers it with atexit right after the logger is built: it runs
// just before the logger's destructor.
void MarkLoggerDown();

// Through augra-log, or to stderr in its line form once the logger is down.
void Warn(const char* component, const std::string& message);

} // namespace ExitLog

#endif // DOSBOX_EXIT_LOG_H
