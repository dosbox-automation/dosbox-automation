// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
// ChildProcess on Windows without SDL (ada-05fj): SDL 3.4.8 passes every
// inheritable engine handle on. Here the child gets its stdio and the
// handles the caller names, in a job that ends it with the engine.

#include "misc/child_process.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <limits>

#include "augra/log.h"
#include "utils/checks.h"

CHECK_NARROWING();

namespace {

using Clock = std::chrono::steady_clock;

constexpr auto LogComponent = "child_process";

class UniqueHandle {
public:
	UniqueHandle() = default;
	explicit UniqueHandle(const HANDLE handle) : value(handle) {}
	~UniqueHandle()
	{
		if (value && value != INVALID_HANDLE_VALUE) {
			CloseHandle(value);
		}
	}
	UniqueHandle(const UniqueHandle&)            = delete;
	UniqueHandle& operator=(const UniqueHandle&) = delete;

	HANDLE get() const
	{
		return value;
	}
	HANDLE* out()
	{
		return &value;
	}
	HANDLE release()
	{
		const auto handle = value;
		value             = nullptr;
		return handle;
	}

private:
	HANDLE value = nullptr;
};

std::string WithError(const std::string& what)
{
	return what + " failed with error " + std::to_string(GetLastError());
}

std::optional<std::wstring> Widen(const std::string& utf8)
{
	if (utf8.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
		return {};
	}
	const auto size  = static_cast<int>(utf8.size());
	const auto chars = MultiByteToWideChar(
	        CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), size, nullptr, 0);
	if (chars <= 0) {
		return {};
	}
	auto wide = std::wstring(static_cast<size_t>(chars), L'\0');
	if (MultiByteToWideChar(CP_UTF8,
	                        MB_ERR_INVALID_CHARS,
	                        utf8.data(),
	                        size,
	                        wide.data(),
	                        chars) != chars) {
		return {};
	}
	return wide;
}

// Made once and never closed: when the engine ends, crashed or killed, the
// system closes the last handle and the job ends every child in it.
HANDLE EngineJob()
{
	static const HANDLE job = [] {
		const HANDLE created = CreateJobObjectW(nullptr, nullptr);
		if (!created) {
			return HANDLE{nullptr};
		}
		auto limits = JOBOBJECT_EXTENDED_LIMIT_INFORMATION{};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		if (!SetInformationJobObject(created,
		                             JobObjectExtendedLimitInformation,
		                             &limits,
		                             sizeof(limits))) {
			CloseHandle(created);
			return HANDLE{nullptr};
		}
		return created;
	}();
	return job;
}

class AttributeList {
public:
	bool Init(std::vector<HANDLE>& handles)
	{
		SIZE_T size = 0;
		InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
		storage.resize(size);
		list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
		if (!InitializeProcThreadAttributeList(list, 1, 0, &size)) {
			list = nullptr;
			return false;
		}
		return UpdateProcThreadAttribute(list,
		                                 0,
		                                 PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
		                                 handles.data(),
		                                 handles.size() * sizeof(HANDLE),
		                                 nullptr,
		                                 nullptr);
	}
	~AttributeList()
	{
		if (list) {
			DeleteProcThreadAttributeList(list);
		}
	}
	LPPROC_THREAD_ATTRIBUTE_LIST get() const
	{
		return list;
	}

private:
	std::vector<uint8_t> storage      = {};
	LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
};

// CreateProcessW wants the block sorted by name, without regard to case.
std::optional<std::wstring> EnvironmentBlock(
        const std::map<std::string, std::string>& environment)
{
	auto entries = std::vector<std::pair<std::wstring, std::wstring>>{};
	for (const auto& [name, value] : environment) {
		// cmd's per-drive folders ("=C:=C:\...") arrive without a name.
		if (name.empty()) {
			continue;
		}
		const auto wide_name  = Widen(name);
		const auto wide_value = value.empty()
		                              ? std::optional<std::wstring>(L"")
		                              : Widen(value);
		if (!wide_name || !wide_value) {
			return {};
		}
		entries.emplace_back(*wide_name, *wide_value);
	}
	std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
		return CompareStringOrdinal(a.first.c_str(),
		                            static_cast<int>(a.first.size()),
		                            b.first.c_str(),
		                            static_cast<int>(b.first.size()),
		                            TRUE) == CSTR_LESS_THAN;
	});
	auto block = std::wstring();
	for (const auto& [name, value] : entries) {
		block += name;
		block += L'=';
		block += value;
		block += L'\0';
	}
	block += L'\0';
	if (entries.empty()) {
		block += L'\0';
	}
	return block;
}

} // namespace

std::unique_ptr<ChildProcess> ChildProcess::Start(const std::vector<std::string>& argv,
                                                  std::string* detail,
                                                  const StdinKind /*stdin_kind*/,
                                                  const std::vector<void*>& inherit)
{
	auto fail = [detail](const std::string& why) {
		if (detail) {
			*detail = why;
		}
		return std::unique_ptr<ChildProcess>();
	};
	if (argv.empty()) {
		return fail("no program to start");
	}
	const auto line = WindowsCommandLine(argv);
	if (!line) {
		return fail("the arguments cannot be handed to a Windows program");
	}
	auto command_line = Widen(*line);
	if (!command_line) {
		return fail("the command line is not UTF-8");
	}

	auto inheritable           = SECURITY_ATTRIBUTES{};
	inheritable.nLength        = sizeof(inheritable);
	inheritable.bInheritHandle = TRUE;
	UniqueHandle stdin_read, stdin_write, stdout_read, stdout_write, child_stderr;
	if (!CreatePipe(stdin_read.out(), stdin_write.out(), &inheritable, 0) ||
	    !CreatePipe(stdout_read.out(), stdout_write.out(), &inheritable, 0)) {
		return fail(WithError("CreatePipe"));
	}
	DWORD no_wait = PIPE_NOWAIT;
	if (!SetNamedPipeHandleState(stdin_write.get(), &no_wait, nullptr, nullptr) ||
	    !SetNamedPipeHandleState(stdout_read.get(), &no_wait, nullptr, nullptr) ||
	    !SetHandleInformation(stdin_write.get(), HANDLE_FLAG_INHERIT, 0) ||
	    !SetHandleInformation(stdout_read.get(), HANDLE_FLAG_INHERIT, 0)) {
		return fail(WithError("preparing the pipes"));
	}
	// A GUI process may have no stderr at all; the child then gets none.
	const HANDLE our_stderr = GetStdHandle(STD_ERROR_HANDLE);
	if (our_stderr && our_stderr != INVALID_HANDLE_VALUE &&
	    !DuplicateHandle(GetCurrentProcess(),
	                     our_stderr,
	                     GetCurrentProcess(),
	                     child_stderr.out(),
	                     0,
	                     TRUE,
	                     DUPLICATE_SAME_ACCESS)) {
		return fail(WithError("DuplicateHandle for stderr"));
	}

	auto handles = std::vector<HANDLE>{stdin_read.get(), stdout_write.get()};
	if (child_stderr.get()) {
		handles.push_back(child_stderr.get());
	}
	for (const auto handle : inherit) {
		if (handle && handle != INVALID_HANDLE_VALUE &&
		    std::find(handles.begin(), handles.end(), handle) ==
		            handles.end()) {
			handles.push_back(static_cast<HANDLE>(handle));
		}
	}
	auto attributes = AttributeList{};
	if (!attributes.Init(handles)) {
		return fail(WithError("the inherited handle list"));
	}

	auto startup                   = STARTUPINFOEXW{};
	startup.StartupInfo.cb         = sizeof(startup);
	startup.StartupInfo.dwFlags    = STARTF_USESTDHANDLES;
	startup.StartupInfo.hStdInput  = stdin_read.get();
	startup.StartupInfo.hStdOutput = stdout_write.get();
	startup.StartupInfo.hStdError  = child_stderr.get();
	startup.lpAttributeList        = attributes.get();
	constexpr DWORD Flags = CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED |
	                        EXTENDED_STARTUPINFO_PRESENT;
	auto info = PROCESS_INFORMATION{};
	if (!CreateProcessW(nullptr,
	                    command_line->data(),
	                    nullptr,
	                    nullptr,
	                    TRUE,
	                    Flags,
	                    nullptr,
	                    nullptr,
	                    &startup.StartupInfo,
	                    &info)) {
		return fail(WithError("CreateProcessW"));
	}
	UniqueHandle process(info.hProcess);
	UniqueHandle thread(info.hThread);

	// Assigned before its first instruction, so it never runs outside.
	const HANDLE job = EngineJob();
	if (!job || !AssignProcessToJobObject(job, process.get())) {
		augra::log_warn(LogComponent,
		                "%s does not end with the engine: %s",
		                argv.front().c_str(),
		                WithError("AssignProcessToJobObject").c_str());
	}
	if (ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
		const auto why = WithError("ResumeThread");
		TerminateProcess(process.get(), 1);
		return fail(why);
	}

	auto child = std::unique_ptr<ChildProcess>(new ChildProcess());
	child->process_handle = process.release();
	child->input_handle   = stdin_write.release();
	child->output_handle  = stdout_read.release();
	return child;
}

ChildProcess::~ChildProcess()
{
	if (!process_handle) {
		return;
	}
	if (IsAlive()) {
		Kill();
	}
	for (const auto handle : {input_handle, output_handle, process_handle}) {
		if (handle) {
			CloseHandle(static_cast<HANDLE>(handle));
		}
	}
}

bool ChildProcess::Write(const std::span<const uint8_t> bytes)
{
	// A PIPE_NOWAIT pipe with too little room writes part or nothing and
	// still succeeds; only an error or the deadline means a dead child.
	const auto deadline = Clock::now() + std::chrono::seconds(5);
	size_t done         = 0;
	while (done < bytes.size()) {
		DWORD n        = 0;
		const auto ask = static_cast<DWORD>(
		        std::min<size_t>(bytes.size() - done, 1u << 30));
		if (!WriteFile(static_cast<HANDLE>(input_handle),
		               bytes.data() + done,
		               ask,
		               &n,
		               nullptr)) {
			return false;
		}
		done += n;
		if (done == bytes.size()) {
			break;
		}
		if (Clock::now() >= deadline) {
			return false;
		}
		if (n == 0) {
			Sleep(1);
		}
	}
	return true;
}

bool ChildProcess::WriteWithDescriptor(const int /*fd*/,
                                       const std::span<const uint8_t> /*bytes*/)
{
	return false;
}

ChildProcess::ReadState ChildProcess::ReadSome(uint8_t* out, const size_t size,
                                               size_t& got)
{
	got            = 0;
	DWORD n        = 0;
	const auto ask = static_cast<DWORD>(std::min<size_t>(size, 1u << 30));
	if (!ReadFile(static_cast<HANDLE>(output_handle), out, ask, &n, nullptr)) {
		return GetLastError() == ERROR_NO_DATA ? ReadState::NotReady
		                                       : ReadState::Closed;
	}
	if (n == 0) {
		// A PIPE_NOWAIT pipe with no data may also succeed with nothing.
		return ReadState::NotReady;
	}
	got = n;
	return ReadState::Data;
}

void ChildProcess::WaitReadable(const std::chrono::milliseconds /*budget*/)
{
	// Anonymous pipes cannot be waited on; poll every millisecond.
	Sleep(1);
}

bool ChildProcess::IsAlive()
{
	return WaitForSingleObject(static_cast<HANDLE>(process_handle), 0) ==
	       WAIT_TIMEOUT;
}

bool ChildProcess::WaitFor(const std::chrono::milliseconds budget, int* exit_code)
{
	const auto wait_ms = static_cast<DWORD>(std::clamp<int64_t>(
	        budget.count(), 0, std::numeric_limits<int32_t>::max()));
	if (WaitForSingleObject(static_cast<HANDLE>(process_handle), wait_ms) !=
	    WAIT_OBJECT_0) {
		return false;
	}
	DWORD code = 0;
	if (exit_code &&
	    GetExitCodeProcess(static_cast<HANDLE>(process_handle), &code)) {
		*exit_code = static_cast<int>(code);
	}
	return true;
}

void ChildProcess::Kill()
{
	TerminateProcess(static_cast<HANDLE>(process_handle), 1);
	WaitForSingleObject(static_cast<HANDLE>(process_handle), INFINITE);
}

bool StartDetachedProcess(const std::vector<std::string>& argv,
                          const std::map<std::string, std::string>& environment,
                          std::string* detail)
{
	auto fail = [detail](const std::string& why) {
		if (detail) {
			*detail = why;
		}
		return false;
	};
	if (argv.empty()) {
		return fail("no program to start");
	}
	const auto line = WindowsCommandLine(argv);
	if (!line) {
		return fail("the arguments cannot be handed to a Windows program");
	}
	auto command_line = Widen(*line);
	if (!command_line) {
		return fail("the command line is not UTF-8");
	}
	auto block = EnvironmentBlock(environment);
	if (!block) {
		return fail("the environment is not UTF-8");
	}

	auto startup = STARTUPINFOW{};
	startup.cb   = sizeof(startup);
	auto info    = PROCESS_INFORMATION{};
	// bInheritHandles FALSE: not one engine handle reaches the child.
	if (!CreateProcessW(nullptr,
	                    command_line->data(),
	                    nullptr,
	                    nullptr,
	                    FALSE,
	                    CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW,
	                    block->data(),
	                    nullptr,
	                    &startup,
	                    &info)) {
		return fail(WithError("CreateProcessW"));
	}
	CloseHandle(info.hThread);
	CloseHandle(info.hProcess);
	return true;
}
