// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
// Windows only: whether a child started by the engine holds one of its
// handles. A child that inherited the file keeps an exclusive open failing.

#ifndef DOSBOX_TESTS_INHERITANCE_PROBE_H
#define DOSBOX_TESTS_INHERITANCE_PROBE_H

#if defined(WIN32)

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <thread>

namespace InheritanceProbe {

// Opened as the engine's C runtime opens files: inheritable.
inline HANDLE OpenInheritable(const std::filesystem::path& file)
{
	auto inheritable           = SECURITY_ATTRIBUTES{};
	inheritable.nLength        = sizeof(inheritable);
	inheritable.bInheritHandle = TRUE;
	return CreateFileW(file.c_str(),
	                   GENERIC_WRITE,
	                   FILE_SHARE_READ,
	                   &inheritable,
	                   CREATE_ALWAYS,
	                   FILE_ATTRIBUTE_NORMAL,
	                   nullptr);
}

inline bool OpensExclusively(const std::filesystem::path& file)
{
	const HANDLE handle = CreateFileW(file.c_str(),
	                                  GENERIC_WRITE,
	                                  0,
	                                  nullptr,
	                                  OPEN_EXISTING,
	                                  FILE_ATTRIBUTE_NORMAL,
	                                  nullptr);
	if (handle == INVALID_HANDLE_VALUE) {
		return false;
	}
	CloseHandle(handle);
	return true;
}

// cmd.exe cannot be handed a quoted path inside its /c string, so the
// probes write to the 8.3 form, which has no spaces.
inline std::optional<std::string> ShortPath(const std::filesystem::path& path)
{
	wchar_t buffer[MAX_PATH] = {};
	const auto length = GetShortPathNameW(path.c_str(), buffer, MAX_PATH);
	if (length == 0 || length >= MAX_PATH) {
		return {};
	}
	const auto narrow = std::filesystem::path(buffer).string();
	if (narrow.find(' ') != std::string::npos) {
		return {};
	}
	return narrow;
}

inline bool WaitForFile(const std::filesystem::path& file,
                        const std::chrono::milliseconds budget)
{
	const auto deadline = std::chrono::steady_clock::now() + budget;
	while (std::chrono::steady_clock::now() < deadline) {
		std::error_code ec = {};
		if (std::filesystem::exists(file, ec)) {
			return true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	return false;
}

// What cmd.exe and ping need to start, from the test's own environment.
inline std::map<std::string, std::string> ShellEnvironment(
        std::map<std::string, std::string> extra = {})
{
	for (const auto* name : {"SystemRoot", "PATH", "ComSpec", "TEMP"}) {
		if (const char* value = std::getenv(name)) {
			extra.emplace(name, value);
		}
	}
	return extra;
}

} // namespace InheritanceProbe

#endif

#endif
