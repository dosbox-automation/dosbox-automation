// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "misc/exit_log.h"

#include "augra/log.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

#if !defined(WIN32)
#include <unistd.h>
#endif

TEST(ExitLog, BeforeTheMarkAWarningGoesThroughAugraLog)
{
	std::vector<std::string> logged = {};
	augra::Logger::instance().add_sink([&](const augra::LogLevel level,
	                                       const char* component,
	                                       const std::string& message) {
		if (level == augra::LogLevel::Warn &&
		    std::string(component) == "exit_log_test") {
			logged.push_back(message);
		}
	});
	ExitLog::Warn("exit_log_test", "still here");
	augra::Logger::instance().clear_sinks();
	ASSERT_EQ(logged.size(), 1u);
	EXPECT_EQ(logged[0], "still here");
}

#if !defined(WIN32)
// Without augra's handlers only the mark's own path can write the line.
TEST(ExitLogDeathTest, AfterTheMarkAWarningGoesToStderr)
{
	EXPECT_EXIT(
	        {
		        augra::Logger::instance().clear_handlers();
		        ExitLog::MarkLoggerDown();
		        ExitLog::Warn("exit_log_test", "gone");
		        _exit(0);
	        },
	        testing::ExitedWithCode(0),
	        "\\[WARN\\] exit_log_test: gone");
}
#endif
