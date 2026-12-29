// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "utils/dynlib.h"

#include <gtest/gtest.h>

#if defined(WIN32)

// A bare name would go through the DLL search order, the working folder
// among it (ada-qcmf).
TEST(Dynlib, ABareNameIsRefused)
{
	EXPECT_EQ(dynlib_open("kernel32.dll"), nullptr);
}

TEST(Dynlib, AnAbsolutePathLoads)
{
	wchar_t system_dir[MAX_PATH] = {};
	ASSERT_NE(GetSystemDirectoryW(system_dir, MAX_PATH), 0u);
	const auto lib = dynlib_open(std_fs::path(system_dir) / "kernel32.dll");
	ASSERT_NE(lib, nullptr);
	dynlib_close(lib);
}

#endif
