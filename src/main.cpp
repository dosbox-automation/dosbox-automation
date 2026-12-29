// SPDX-FileCopyrightText:  2020-2026 The DOSBox Staging Team
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 dosbox-automation contributors

#include "dosbox.h"

#include "gui/common.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <signal.h>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#ifdef WIN32
#include <process.h>
#include <windows.h>
#endif

#include "augra/log.h"
#include "config/config.h"
#include "config/setup.h"
#include "debugger/debugger.h"
#include "dos/archive/archive_helper_client.h"
#include "dos/archive/archive_management.h"
#include "dos/archive/archive_tree.h"
#include "dos/archive/member_path.h"
#include "dos/drives.h"
#include "dos/programs/mount.h"
#include "dos/programs/mount_archive_internal.h"
#include "dos/programs/package_start.h"
#include "dos/dos_locale.h"
#include "gui/mapper.h"
#include "gui/render/render.h"
#include "misc/cross.h"
#include "misc/exit_log.h"
#include "misc/home_folders.h"
#include "misc/log_signals.h"
#include "shell/command_line.h"
#include "shell/shell.h"
#include "utils/checks.h"
#include "utils/env_utils.h"

CHECK_NARROWING();

#ifdef WIN32

#include <winuser.h>
#define STDOUT_FILE "stdout.txt"
#define STDERR_FILE "stderr.txt"

static uint16_t original_code_page = 0;

static void switch_console_to_utf8()
{
	constexpr uint16_t CodePageUtf8 = 65001;
	if (!original_code_page) {
		original_code_page = GetConsoleOutputCP();
		// Don't do anything if we couldn't get the original code page
		if (original_code_page) {
			SetConsoleOutputCP(CodePageUtf8);
		}
	}
}

static void restore_console_encoding()
{
	if (original_code_page) {
		SetConsoleOutputCP(original_code_page);
	}
}

static BOOL WINAPI console_event_handler(DWORD event)
{
	switch (event) {
	case CTRL_SHUTDOWN_EVENT:
	case CTRL_LOGOFF_EVENT:
	case CTRL_CLOSE_EVENT:
	case CTRL_BREAK_EVENT: raise(SIGTERM); return TRUE;
	case CTRL_C_EVENT:
	default:
		// pass to the next handler
		return FALSE;
	}
}
#endif // WIN32

// Static variable to signal whether there is a valid stdout available. Fixes
// some bugs when --noconsole is used in a read only directory.
static bool no_stdout = false;

// TODO?
void GFX_ShowMsg(const char* format, ...)
{
	char buf[512];

	va_list msg;
	va_start(msg, format);
	safe_sprintf(buf, format, msg);
	va_end(msg);

	buf[sizeof(buf) - 1] = '\0';
	if (!no_stdout) {
		puts(buf); // Else buf is parsed again. (puts adds end of line)
	}
}

static void register_command_line_help_message()
{
	MSG_Add("DOSBOX_HELP",
	        "Usage: %s [OPTION]... [PATH]\n"
	        "\n"
	        "PATH                       If PATH is a directory, it's mounted as C:.\n"
	        "                           If PATH is a bootable disk image (IMA/IMG), it's booted.\n"
	        "                           If PATH is a CD-ROM image (CUE/ISO), it's mounted as D:.\n"
	        "                           If PATH is a DOS executable (BAT/COM/EXE), it's parent\n"
	        "                           path is mounted as C: and the executable is run. When\n"
	        "                           the executable exits, dosbox-automation quits.\n"
	        "                           If PATH is an archive (ZIP, RAR, 7Z, TAR), it's mounted\n"
	        "                           as C: and its one program at the root, or the one\n"
	        "                           named with --run, is run; several programs open a\n"
	        "                           menu. dosbox-automation quits when the program\n"
	        "                           exits. A compressed disk or CD image (IMZ, ISZ,\n"
	        "                           IMG.XZ, ISO.GZ...) is booted or mounted as D: like\n"
	        "                           the plain image.\n"
	        "\n"
	        "List of available options:\n"
	        "\n"
	        "  --conf <config_file>     Start with the options specified in <config_file>.\n"
	        "                           Multiple configuration files can be specified.\n"
	        "                           Example: --conf conf1.conf --conf conf2.conf\n"
	        "\n"
	        "  --printconf              Print the location of the primary configuration file.\n"
	        "\n"
	        "  --editconf               Open the primary configuration file in a text editor.\n"
	        "\n"
	        "  --eraseconf              Delete the primary configuration file.\n"
	        "\n"
	        "  --noprimaryconf          Don't load or create the primary configuration file.\n"
	        "\n"
	        "  --nolocalconf            Don't load the local 'dosbox.conf' configuration file\n"
	        "                           if present in the current working directory.\n"
	        "\n"
	        "  --set <setting>=<value>  Set a configuration setting. Multiple configuration\n"
	        "                           settings can be specified. Example:\n"
	        "                           --set mididevice=fluidsynth --set soundfont=mysoundfont.sf2\n"
	        "\n"
	        "  --working-dir <path>     Set working directory to <path>. DOSBox will act as if\n"
	        "                           started from this directory.\n"
	        "\n"
	        "  --run <name>             With an archive or a game folder as PATH: the program to\n"
	        "                           run from C:, an 8.3 path such as GAME\\START.EXE.\n"
	        "\n"
	        "  --list-countries         List all supported countries with their numeric codes.\n"
	        "                           Codes are to be used in the 'country' config setting.\n"
	        "\n"
	        "  --list-layouts           List all supported keyboard layouts with their codes.\n"
	        "                           Codes are to be used in the 'keyboard_layout' config setting.\n"
	        "\n"
	        "  --list-code-pages        List all bundled code pages (screen fonts).\n"
	        "\n"
	        "  --list-shaders           List all available shaders and their paths.\n"
	        "                           Shaders are to be used in the 'shader' config setting.\n"
	        "\n"
	        "  --archive-cache <action> 'status' shows the archive cache, 'empty'\n"
	        "                           removes every entry no engine holds.\n"
	        "\n"
	        "  --sidecar list           List the sidecars under the saves directory with\n"
	        "                           their archive and whether it still matches.\n"
	        "\n"
	        "  --fullscreen             Start in fullscreen mode.\n"
	        "\n"
	        "  --lang <lang_file>       Start with the language specified in <lang_file>. If set to\n"
	        "                           'auto', tries to detect the language from the host OS.\n"
	        "\n"
	        "  --machine <type>         Emulate a specific type of machine. The machine type has\n"
	        "                           influence on both the emulated video and sound cards.\n"
	        "                           Valid choices are: hercules, cga, cga_mono, tandy,\n"
	        "                           pcjr, ega, svga_s3 (default), svga_et3000, svga_et4000,\n"
	        "                           svga_paradise, vesa_nolfb, vesa_oldvbe.\n"
	        "\n"
	        "  -c <command>             Run the specified DOS command before handling the PATH.\n"
	        "                           Multiple commands can be specified.\n"
	        "\n"
	        "  --noautoexec             Don't run DOS commands from any [autoexec] sections.\n"
	        "\n"
	        "  --exit                   Exit after running '-c <command>'s and [autoexec] sections.\n"
	        "\n"
	        "  --startmapper            Run the mapper GUI.\n"
	        "\n"
	        "  --erasemapper            Delete the default mapper file.\n"
	        "\n"
	        "  --securemode             Enable secure mode by disabling the MOUNT and IMGMOUNT\n"
	        "                           commands.\n"
	        "\n"
	        "  --socket <num>           Run nullmodem on the specified socket number.\n"
	        "\n"
	        "  -h, -?, --help           Print help message and exit.\n"
	        "\n"
	        "  -V, --version            Print version information and exit.\n");
}

static int edit_primary_config()
{
	const auto path = get_primary_config_path();

	if (!path_exists(path)) {
		printf("Primary config does not exist at path '%s'\n",
		       path.string().c_str());
		return 1;
	}

	auto replace_with_process = [&](const std::string& prog) {
#ifdef WIN32
		_execlp(prog.c_str(), prog.c_str(), path.string().c_str(), (char*)nullptr);
#else
		execlp(prog.c_str(), prog.c_str(), path.string().c_str(), (char*)nullptr);
#endif
	};

	// Loop until one succeeds
	const auto arguments = &control->arguments;

	if (arguments->editconf) {
		for (const auto& editor : *arguments->editconf) {
			replace_with_process(editor);
		}
	}

	std::string env_editor = get_env_var("EDITOR");
	if (!env_editor.empty()) {
		replace_with_process(env_editor);
	}

	replace_with_process("nano");
	replace_with_process("vim");
	replace_with_process("vi");
	replace_with_process("notepad++.exe");
	replace_with_process("notepad.exe");

	augra::log_error("config",
	                 "Can't find any text editors; please set the EDITOR env "
	                 "variable to your preferred text editor.");

	return 1;
}

static void list_shaders()
{
#if C_OPENGL
	for (const auto& line : RENDER_GenerateShaderInventoryMessage()) {
		printf("%s\n", line.c_str());
	}
#else
	fprintf(stderr,
	        "OpenGL is not supported by this executable "
	        "and is missing the functionality to list shaders.");
#endif
}

static void list_countries()
{
	const auto message_utf8 = DOS_GenerateListCountriesMessage();
	printf("%s\n", message_utf8.c_str());
}

static void list_keyboard_layouts()
{
	const auto message_utf8 = DOS_GenerateListKeyboardLayoutsMessage();
	printf("%s\n", message_utf8.c_str());
}

static void list_code_pages()
{
	const auto message_utf8 = DOS_GenerateListCodePagesMessage();
	printf("%s\n", message_utf8.c_str());
}

static int print_primary_config_location()
{
	const auto path = get_primary_config_path();

	if (!path_exists(path)) {
		printf("Primary config does not exist at path '%s'\n",
		       path.string().c_str());
		return 1;
	}

	printf("%s\n", path.string().c_str());
	return 0;
}

static int erase_primary_config_file()
{
	const auto path = get_primary_config_path();

	if (!path_exists(path)) {
		printf("Primary config does not exist at path '%s'\n",
		       path.string().c_str());
		return 1;
	}

	std::error_code ec = {};
	if (!std_fs::remove(path, ec)) {
		fprintf(stderr,
		        "Cannot delete primary config '%s'",
		        path.string().c_str());
		return 1;
	}

	printf("Primary config '%s' deleted.\n", path.string().c_str());
	return 0;
}

static int erase_mapper_file()
{
	const auto path = get_config_dir() / MAPPERFILE;

	if (!path_exists(path)) {
		printf("Default mapper file does not exist at path '%s'\n",
		       path.string().c_str());
		return 1;
	}

	if (path_exists("dosbox.conf")) {
		printf("Local 'dosbox.conf' exists in current working directory; "
		       "mappings will not be reset if the local config specifies "
		       "a custom mapper file.\n");
	}

	std::error_code ec = {};
	if (!std_fs::remove(path, ec)) {
		fprintf(stderr,
		        "Cannot delete mapper file '%s'",
		        path.string().c_str());
		return 1;
	}

	printf("Mapper file '%s' deleted.\n", path.string().c_str());
	return 0;
}

static void init_logger(const CommandLineArguments& args, int argc, char* argv[])
{
	loguru::g_preamble_date    = true;
	loguru::g_preamble_time    = true;
	loguru::g_preamble_uptime  = false;
	loguru::g_preamble_thread  = false;
	loguru::g_preamble_file    = false;
	loguru::g_preamble_verbose = false;
	loguru::g_preamble_pipe    = true;

	if (args.version || args.help || args.printconf || args.editconf ||
	    args.eraseconf || args.list_countries || args.list_layouts ||
	    args.list_code_pages || args.list_shaders || args.erasemapper ||
	    args.archive_cache || args.sidecar) {

		loguru::g_stderr_verbosity = loguru::Verbosity_WARNING;
	}

	loguru::Options options = {};
	options.signal_options  = LogSignals::Options();
	loguru::init(argc, argv, options);
}

static void maybe_write_primary_config(const CommandLineArguments& args)
{
	// Before loading any configs, write the default primary config if it
	// doesn't exist when:
	//
	// - secure mode is NOT enabled with the '--securemode' option,
	//
	// - AND we're not in portable mode (portable mode is enabled when
	//   'dosbox-automation.conf' exists in the executable directory)
	//
	// - AND the primary config is NOT disabled with the
	//   '--noprimaryconf' option.
	//
	if (!args.securemode && !args.noprimaryconf) {
		const auto primary_config_path = get_primary_config_path();

		if (!config_file_is_valid(primary_config_path)) {
			// No config is loaded at this point, so we're writing
			// the default settings to the primary config.
			MSG_LoadMessages();
			if (control->WriteConfig(primary_config_path)) {
				augra::log_info("config",
				                "Created primary config file '%s'",
				                primary_config_path.string().c_str());
			} else {
				// TODO convert to notification
				augra::log_warn("config",
				                "Unable to create primary config file '%s'",
				                primary_config_path.string().c_str());
			}
		}
	}
}

constexpr char version_msg[] =
        R"(%s, version %s (%s)

Copyright (C) 2026 The dosbox-automation Team
License: GNU GPL-2.0-or-later <https://www.gnu.org/licenses/gpl-2.0.html>

This is free software, and you are welcome to change and redistribute it under
certain conditions; please read the COPYING file thoroughly before doing so.
There is NO WARRANTY, to the extent permitted by law.
)";

// Design 6.1: the management switches run after the config files are
// parsed and before any display exists; exit 0, 1 on a failure, 2 on a
// word the switch does not take (the CLI rules).
static int archive_cache_action(const std::string& action)
{
	using namespace MountArchiveInternal;
	const auto settings = ReadArchiveSettings();
	const auto path     = EffectiveCachePath(settings);
	if (action == "status") {
		if (const auto problem = CachePathProblem(path); !problem.empty()) {
			fprintf(stderr, "%s\n", problem.c_str());
			return 1;
		}
		const auto overview = ArchiveManagement::InspectCache(
		        path, CacheOptionsFor(settings));
		printf("%s", MOUNT::CacheOverviewText(overview).c_str());
		return overview.problem.empty() ? 0 : 1;
	}
	if (action == "empty") {
		if (const auto problem = CachePathProblem(path); !problem.empty()) {
			fprintf(stderr, "%s\n", problem.c_str());
			return 1;
		}
		const auto report = ArchiveManagement::EmptyCache(
		        path, CacheOptionsFor(settings));
		if (!report.ok) {
			fprintf(stderr, "%s\n", report.problem.c_str());
			return 1;
		}
		if (!report.cache_exists) {
			printf("no cache at %s, nothing to empty.\n",
			       ArchiveMount::PathToUtf8(path).c_str());
			return 0;
		}
		printf("Archive cache emptied: removed %d, skipped %d in use, %lld MiB left.\n",
		       report.removed,
		       report.skipped_locked,
		       static_cast<long long>(report.bytes_after / MiB));
		return 0;
	}
	if (action.empty()) {
		fprintf(stderr, "--archive-cache needs 'status' or 'empty'.\n");
	} else {
		fprintf(stderr,
		        "--archive-cache takes 'status' or 'empty', not '%s'.\n",
		        action.c_str());
	}
	return 2;
}

static int sidecar_action(const std::string& action)
{
	using namespace MountArchiveInternal;
	if (action.empty()) {
		fprintf(stderr, "--sidecar needs 'list'.\n");
		return 2;
	}
	if (action != "list") {
		fprintf(stderr, "--sidecar takes 'list', not '%s'.\n", action.c_str());
		return 2;
	}
	const auto settings         = ReadArchiveSettings();
	ArchiveMount::Limits limits = {};
	limits.max_entries          = settings.max_entries;
	limits.max_total_bytes      = settings.max_size_bytes;
	// A house archive answers for the archive it enters (N3); a nested
	// record's chain is followed to its leaf (N5). Both need the store,
	// opened on the first such record only (its open runs a cleanup).
	auto store_why                       = std::string();
	ArchiveMount::ArchiveCache* store    = nullptr;
	bool store_tried                     = false;
	const auto identify = [&](const std::filesystem::path& archive,
	                          const std::string& chain) -> std::optional<std::string> {
		ArchiveMount::ArchiveHelperClient::Options helper = {};
		auto opened = ArchiveMount::ArchiveHelperClient::Open(archive,
		                                                      limits,
		                                                      helper);
		if (opened.error != ArchiveMount::Error::None || !opened.client) {
			return {};
		}
		auto members = std::vector<std::string>();
		if (!chain.empty()) {
			// A leaf after the chain makes SplitChain cut every
			// archive name into a level (a trailing one is a file).
			ArchiveMount::MemberPath spelled = {};
			spelled.archive                  = archive;
			spelled.member                   = chain + "/leaf";
			const auto split = ArchiveMount::SplitChain(spelled);
			if (!split) {
				return {};
			}
			for (const auto& level : split->levels) {
				members.push_back(level.archive_member);
			}
		}
		// A plain host with no house member needs no store.
		if (members.empty() &&
		    !ArchiveMount::HouseArchiveMember(opened.client->Entries())) {
			return opened.client->IdentityHash();
		}
		if (!store_tried) {
			store_tried = true;
			store       = OpenStore(settings, &store_why);
			if (!store) {
				fprintf(stderr, "cannot open the archive cache: %s\n", store_why.c_str());
			}
		}
		if (!store) {
			return {};
		}
		auto entry = EnterForDrive(*opened.client,
		                           archive,
		                           members,
		                           *store,
		                           ChainOptionsFor(settings, limits, helper));
		if (entry.failed || !entry.entered) {
			return {};
		}
		return entry.entered->leaf->IdentityHash();
	};
	auto problem  = std::string();
	auto sidecars = ArchiveManagement::ListSidecars(SavesDirectory(),
	                                                identify,
	                                                &problem);
	if (!problem.empty()) {
		fprintf(stderr, "%s\n", problem.c_str());
		return 1;
	}
	std::sort(sidecars.begin(), sidecars.end(), [](const auto& a, const auto& b) {
		return a.directory < b.directory;
	});
	printf("Sidecars under %s\n",
	       ArchiveMount::PathToUtf8(SavesDirectory()).c_str());
	if (sidecars.empty()) {
		printf("  no sidecars\n");
		return 0;
	}
	for (const auto& s : sidecars) {
		const char* state = "missing";
		switch (s.state) {
		case ArchiveManagement::ArchiveState::Same:
			state = "same";
			break;
		case ArchiveManagement::ArchiveState::Changed:
			state = "changed";
			break;
		case ArchiveManagement::ArchiveState::Unreadable:
			state = "unreadable";
			break;
		case ArchiveManagement::ArchiveState::Missing: break;
		}
		printf("  %s  %lld MiB  %s  %s  %s\n",
		       ArchiveMount::PathToUtf8(s.directory.filename()).c_str(),
		       static_cast<long long>(s.bytes / MiB),
		       state,
		       s.identity_hash.c_str(),
		       s.archive_path.c_str());
	}
	return 0;
}

// Answered before the config folder exists: neither needs it, and neither may
// write a primary config or need HOME.
static std::optional<int> maybe_answer_version_or_help(const CommandLineArguments& args,
                                                       const char* program_name)
{
	if (args.version) {
		printf(version_msg, DOSBOX_PROJECT_NAME, DOSBOX_GetDetailedVersion(), DOSBOX_PART_NUMBER);
		return 0;
	}
	if (args.help) {
		register_command_line_help_message();
		const auto help = format_str(MSG_GetTranslatedRaw("DOSBOX_HELP"),
		                             program_name);
		printf("%s", help.c_str());
		return 0;
	}
	return {};
}

static std::optional<int> maybe_handle_command_line_output_only_actions(
        const CommandLineArguments& args)
{
	if (args.editconf) {
		return edit_primary_config();
	}
	if (args.eraseconf) {
		return erase_primary_config_file();
	}
	if (args.erasemapper) {
		return erase_mapper_file();
	}
	if (args.printconf) {
		return print_primary_config_location();
	}
	if (args.list_countries) {
		list_countries();
		return 0;
	}
	if (args.list_layouts) {
		list_keyboard_layouts();
		return 0;
	}
	if (args.list_code_pages) {
		list_code_pages();
		return 0;
	}
	if (args.list_shaders) {
		list_shaders();
		return 0;
	}
	if (args.archive_cache) {
		return archive_cache_action(*args.archive_cache);
	}
	if (args.sidecar) {
		return sidecar_action(*args.sidecar);
	}
	return {};
}


#if defined(WIN32) && !(C_DEBUGGER)
static void apply_windows_debugger_workaround(const bool is_console_disabled)
{
	// Can't disable the console with debugger enabled
	if (is_console_disabled) {
		FreeConsole();
		// Redirect standard input and standard output
		//
		if (freopen(STDOUT_FILE, "w", stdout) == NULL) {
			// No stdout so don't write messages
			no_stdout = true;
		}
		freopen(STDERR_FILE, "w", stderr);

		// Line buffered
		setvbuf(stdout, NULL, _IOLBF, BUFSIZ);
		// No buffering
		setvbuf(stderr, NULL, _IONBF, BUFSIZ);

	} else {
		if (AllocConsole()) {
			fclose(stdin);
			fclose(stdout);
			fclose(stderr);
			freopen("CONIN$", "r", stdin);
			freopen("CONOUT$", "w", stdout);
			freopen("CONOUT$", "w", stderr);
		}
		SetConsoleTitle("DOSBox Status Window");
	}
}
#endif

static void maybe_create_resource_directories()
{
	auto try_create_resource_dir = [](std_fs::path const& dir) {
		if (!create_dir_if_not_exist(dir)) {
			augra::log_warn("config",
			                "Can't create directory '%s'",
			                dir.string().c_str());
		}
	};
	const auto plugins_dir = get_config_dir() / PluginsDir;
	try_create_resource_dir(plugins_dir);

#if C_OPENGL
	const auto shaders_dir = get_config_dir() / ShadersDir;
	try_create_resource_dir(shaders_dir);
#endif

	const auto soundfonts_dir = get_config_dir() / DefaultSoundfontsDir;
	try_create_resource_dir(soundfonts_dir);

#if C_MT32EMU
	const auto mt32_rom_dir = get_config_dir() / DefaultMt32RomsDir;
	try_create_resource_dir(mt32_rom_dir);
#endif

	const auto soundcanvas_rom_dir = get_config_dir() / DefaultSoundCanvasRomsDir;
	try_create_resource_dir(soundcanvas_rom_dir);

	const auto webserver_dir = get_config_dir() / DefaultWebserverDir;
	try_create_resource_dir(webserver_dir);
}

static void quit_func()
{
	UnionDrive::FlushAtExit();
	// A helper also exits on EOF once we are gone; this ends it now.
	ArchiveMount::ArchiveHelperClient::KillAll();
	GFX_Quit();
#ifdef WIN32
	restore_console_encoding();
#endif
}

static void wait_for_pid(const int wait_pid)
{
#ifdef WIN32
	// Synchronize permission is all we need for WaitForSingleObject()
	constexpr DWORD DesiredAccess = SYNCHRONIZE;
	constexpr BOOL InheritHandles = FALSE;

	HANDLE process = OpenProcess(DesiredAccess, InheritHandles, wait_pid);
	if (process) {
		// Waits for the process to terminate.
		// If we failed to open it, it's probably already dead.
		constexpr DWORD Timeout = INFINITE;
		WaitForSingleObject(process, Timeout);
		CloseHandle(process);
	}
#else
	for (;;) {
		// Signal of 0 does not actually send a signal.
		// It only checks for existance and permissions of the PID.
		constexpr int Signal = 0;

		int ret = kill(wait_pid, Signal);

		// ESRCH means PID does not exist.
		if (ret == -1 && errno == ESRCH) {
			break;
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
#endif
}

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

int main(int argc, char* argv[])
{
	// Exit handlers run in reverse: quit_func still has the logger, and the
	// mark tells what is destroyed after it that the logger is gone.
	augra::Logger::instance();
	atexit(ExitLog::MarkLoggerDown);
#if defined(WIN32)
	// The working folder leaves the DLL search order (ada-qcmf).
	SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
	SetDllDirectoryW(L"");
#endif
	// Ensure we perform SDL cleanup and restore console settings at exit
	atexit(quit_func);

	CommandLine command_line(argc, argv);
	control = std::make_unique<Config>(&command_line);

	const auto arguments = &control->arguments;

	if (arguments->wait_pid) {
		wait_for_pid(*arguments->wait_pid);
	}

#ifdef WIN32
	switch_console_to_utf8();
#endif

	// Set up logging after command line was parsed and trivial arguments
	// have been handled.
	init_logger(*arguments, argc, argv);

	assert(argv && argv[0]);
	if (const auto return_code = maybe_answer_version_or_help(*arguments,
	                                                          argv[0])) {
		return *return_code;
	}

	const auto version_string = DOSBOX_GetDetailedVersion();

	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_NAME_STRING, DOSBOX_PROJECT_NAME);			
	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_VERSION_STRING, version_string);			
	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_IDENTIFIER_STRING, DOSBOX_APP_ID);			
	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_COPYRIGHT_STRING, DOSBOX_COPYRIGHT);			
	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_URL_STRING, DOSBOX_WEBSITE);			

	augra::log_info("dosbox",
	                "%s version %s (%s)",
	                DOSBOX_PROJECT_NAME,
	                version_string,
	                DOSBOX_PART_NUMBER);
	augra::log_info("dosbox", "---");

	augra::log_info("dosbox",
	                "Loguru version %d.%d.%d initialised",
	                LOGURU_VERSION_MAJOR,
	                LOGURU_VERSION_MINOR,
	                LOGURU_VERSION_PATCH);

	if (const auto refusal = HomeFolders::CheckHost()) {
		augra::log_error("config", "%s", refusal->c_str());
		return 1;
	}

	int return_code = 0;

	try {
		if (!arguments->working_dir.empty()) {
			std::error_code ec;
			std_fs::current_path(arguments->working_dir, ec);
			if (ec) {
				augra::log_error("dosbox",
				                 "Cannot set working directory to '%s'",
				                 arguments->working_dir.c_str());
			}
		}

		// Create or determine the location of the config directory
		// (e.g., in portable mode, the config directory is the
		// executable dir).
		//
		// TODO Consider forcing portable mode in secure mode (this
		// could be accomplished by passing a flag to init_config_dir);.
		//
		init_config_dir();

		// Register essential DOS messages needed by some command line
		// switches and during startup or reboot.
		register_command_line_help_message();

		// We need to call this before initialising the modules to to
		// support the '--list-countries' and '--list-layouts' command
		// line options.
		DOS_Locale_AddMessages();

		// We need to call this before initialising the modules to to
		// support the '--list-shaders' command line option.
		RENDER_AddMessages();

		GFX_AddConfigSection();

		// Register the config sections and messages of all the other
		// modules.
		DOSBOX_InitModuleConfigsAndMessages();

		maybe_write_primary_config(*arguments);

		// After DOSBOX_InitModuleConfigsAndMessages() all the config
		// sections have been registered, so we're ready to parse the
		// config files.
		control->ParseConfigFiles(get_config_dir(), [&] {
			// The package start reads --set's archive settings; it is
			// applied again below to win over the confs.
			control->ApplySetCommands(arguments->set, false);
			PackageStart::LoadCommandLinePackage(*control);
		});

		// Handle command line options that don't start the emulator but
		// only perform some actions and print the results to the console.
		// Before the display-less actions: --set reaches a status query
		// or an empty the same way it reaches the emulator.
		control->ApplySetCommands(arguments->set);

		if (const auto return_code = maybe_handle_command_line_output_only_actions(
		            *arguments);
		    return_code) {

			// Exit to the command line
			return *return_code;
		}

#if defined(WIN32) && !(C_DEBUGGER)
		apply_windows_debugger_workaround(arguments->noconsole);
#endif

#if defined(WIN32)
		SetConsoleCtrlHandler((PHANDLER_ROUTINE)console_event_handler, TRUE);
#endif

		maybe_create_resource_directories();

		GFX_InitSdl();
		DOSBOX_InitModules();
		MOUNT::ArchiveCacheStartup();
		GFX_InitAndStartGui();

		// All subsystems' hotkeys need to be registered at this point
		// to ensure their hotkeys appear in the graphical mapper.
		MAPPER_BindKeys(get_sdl_section());

		if (arguments->startmapper) {
			MAPPER_DisplayUI();
		}

		// Start emulation
		SHELL_InitAndRun();

		DOSBOX_DestroyModules();
		GFX_Destroy();

	} catch (char* error) {
		// TODO Maybe show popup dialog with the error in addition to
		// logging it (use the tiny osdialog lib).
		augra::log_error("dosbox", "Unexpected error: %s", error);
		return_code = 1;

	} catch (const std::exception& e) {
		// TODO Maybe show popup dialog with the error in addition to
		// logging it (use the tiny osdialog lib).
		augra::log_error("dosbox", "Standard library exception: %s", e.what());
		return_code = 1;

	} catch (...) {
		return_code = 1;
	}

	// We already do this at exit, but do clean up earlier in case of normal
	// exit; this works around problems when 'atexit()' order clashes with SDL
	// 2 cleanup order. Happens with SDL_VIDEODRIVER=wayland as of SDL 2.0.12.
	GFX_Quit();

	return return_code;
}
