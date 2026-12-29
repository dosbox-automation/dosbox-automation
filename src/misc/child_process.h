// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#ifndef DOSBOX_CHILD_PROCESS_H
#define DOSBOX_CHILD_PROCESS_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct SDL_Process;
struct SDL_IOStream;

// The command line that hands argv to a Windows child, an argument quoted only
// when its C runtime would need it (Microsoft, "Parsing C command-line
// arguments"). Nothing for an empty argv, a quote in argv[0] or any NUL.
std::optional<std::string> WindowsCommandLine(const std::vector<std::string>& argv);

#if defined(WIN32)
// Starts argv as a program of its own, such as a browser: no engine handle,
// outside the engine's job, so it outlives the engine. The child gets only
// the variables in environment. False with detail on failure.
bool StartDetachedProcess(const std::vector<std::string>& argv,
                          const std::map<std::string, std::string>& environment,
                          std::string* detail);
#endif

// A child with piped stdin and stdout: SDL3 on POSIX, our own spawn on
// Windows (ada-05fj). A read past its deadline kills the child, the engine's
// answer to a hang.
class ChildProcess {
public:
	// Socket: the child's stdin is a Unix socket pair end, so a
	// descriptor rides with a frame (SDL closes every other descriptor
	// in the child). On Windows both kinds are the same pipe.
	enum class StdinKind { Pipe, Socket };
	// inherit: the only handles a Windows child gets besides its stdio
	// (the archive handle); nothing elsewhere.
	static std::unique_ptr<ChildProcess> Start(
	        const std::vector<std::string>& argv, std::string* detail,
	        StdinKind stdin_kind              = StdinKind::Pipe,
	        const std::vector<void*>& inherit = {});
	~ChildProcess(); // kills the child if it still runs

	ChildProcess(const ChildProcess&)            = delete;
	ChildProcess& operator=(const ChildProcess&) = delete;

	bool Write(std::span<const uint8_t> bytes);
	// The frame's first bytes carry fd to the child; false on a pipe
	// stdin or on Windows. The caller keeps fd.
	bool WriteWithDescriptor(int fd, std::span<const uint8_t> bytes);
	// Exactly size bytes, or false on EOF or at the deadline; timed_out
	// says which, and after a timeout the child is dead.
	bool ReadExact(uint8_t* out, size_t size,
	               std::chrono::steady_clock::time_point deadline,
	               bool* timed_out);
	bool IsAlive();
	// Waits up to budget for the child to exit on its own.
	bool WaitFor(std::chrono::milliseconds budget, int* exit_code);
	void Kill();

private:
	ChildProcess() = default;

	enum class ReadState { Data, NotReady, Closed };
	ReadState ReadSome(uint8_t* out, size_t size, size_t& got);
	void WaitReadable(std::chrono::milliseconds budget);

#if defined(WIN32)
	// Our ends of the pipes are PIPE_NOWAIT, as SDL made them.
	void* process_handle = nullptr;
	void* input_handle   = nullptr; // we write; the child reads it as stdin
	void* output_handle  = nullptr;
#else
	SDL_Process* process = nullptr;
	SDL_IOStream* input  = nullptr; // the child's stdin over a pipe
	int output_fd        = -1;
	int input_fd         = -1; // socket stdin: our end
#endif
};

#endif // DOSBOX_CHILD_PROCESS_H
