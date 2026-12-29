// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "misc/log_signals.h"

#include <gtest/gtest.h>

#include "dos/archive/shadow_sanitizer.h"

#if !defined(WIN32)

#include <csignal>
#include <cstdlib>
#include <thread>

#include <unistd.h>

namespace {

void StartLoguru()
{
	char name[]             = "dosbox_tests";
	char* argv[]            = {name, nullptr};
	int argc                = 1;
	loguru::Options options = {};
	options.signal_options  = LogSignals::Options();
	loguru::init(argc, argv, options);
}

} // namespace

TEST(LogSignalsDeathTest, SigtermIsLeftToSdl)
{
	EXPECT_EXIT(
	        {
		        StartLoguru();
		        struct sigaction current = {};
		        const bool asked = sigaction(SIGTERM, nullptr, &current) == 0;
		        _exit(asked && current.sa_handler == SIG_DFL ? 0 : 3);
	        },
	        testing::ExitedWithCode(0),
	        "");
}

#if defined(__GLIBC__) && !defined(DOSBOX_SHADOW_SANITIZER)

namespace {

// glibc reports "double free or corruption (!prev)" from inside free(), with
// the arena locked once the process has had a second thread; the size keeps
// the chunks out of the per-thread cache.
[[gnu::noinline]] void FreeTwice(void* chunk)
{
	// A second name, so the compiler does not refuse the test's subject.
	void* volatile again = chunk;
	std::free(chunk);
	std::free(again);
}

} // namespace

// The engine hung until kill -9: the handler's stack trace asked the locked
// allocator for memory.
TEST(LogSignalsDeathTest, AnAbortInsideTheAllocatorEndsTheProcess)
{
	EXPECT_EXIT(
	        {
		        // A hanging handler ends as SIGALRM, not as a stuck test.
		        alarm(20);
		        StartLoguru();
		        std::thread([] {}).join();
		        void* volatile first  = std::malloc(4000);
		        void* volatile second = std::malloc(4000);
		        FreeTwice(first);
		        std::free(second);
		        _exit(0);
	        },
	        testing::KilledBySignal(SIGABRT),
	        "Loguru caught a signal: SIGABRT");
}

#endif // glibc without a sanitizer

#endif // !WIN32
