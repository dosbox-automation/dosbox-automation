// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#include "misc/host_browser.h"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#if !defined(WIN32)
#include <unistd.h>
#endif

#include "augra/log.h"
#include "inheritance_probe.h"
#include "test_home.h"
#include "test_temp_dir.h"

namespace {

using HostBrowser::Argv;

TEST(HostBrowser, SplitsOnWhitespace)
{
	EXPECT_EQ(HostBrowser::SplitCommand("brave-browser --new-window %s"),
	          (Argv{"brave-browser", "--new-window", "%s"}));
	EXPECT_EQ(HostBrowser::SplitCommand("  firefox\t-P  work "),
	          (Argv{"firefox", "-P", "work"}));
}

TEST(HostBrowser, DoubleQuotesGroupAWord)
{
	EXPECT_EQ(HostBrowser::SplitCommand(
	                  "\"C:\\Program Files\\Brave\\brave.exe\" --incognito %s"),
	          (Argv{"C:\\Program Files\\Brave\\brave.exe", "--incognito", "%s"}));
}

TEST(HostBrowser, EmptyInputGivesNoWords)
{
	EXPECT_TRUE(HostBrowser::SplitCommand("").empty());
	EXPECT_TRUE(HostBrowser::SplitCommand("   \t ").empty());
}

TEST(HostBrowser, UnterminatedQuoteTakesTheRest)
{
	EXPECT_EQ(HostBrowser::SplitCommand("\"open with spaces here"),
	          (Argv{"open with spaces here"}));
}

TEST(HostBrowser, BrowserNameExpandsToItsExecutables)
{
	const auto c = HostBrowser::Candidates("", "brave");
	ASSERT_EQ(c.size(), 2u);
	EXPECT_EQ(c[0], (Argv{"brave-browser"}));
	EXPECT_EQ(c[1], (Argv{"brave"}));
}

TEST(HostBrowser, NameLookupIgnoresCase)
{
	const auto c = HostBrowser::Candidates("", "Chromium");
	ASSERT_EQ(c.size(), 2u);
	EXPECT_EQ(c[0], (Argv{"chromium"}));
	EXPECT_EQ(c[1], (Argv{"chromium-browser"}));
}

TEST(HostBrowser, UnknownWordIsTheExecutable)
{
	const auto c = HostBrowser::Candidates("", "qutebrowser");
	ASSERT_EQ(c.size(), 1u);
	EXPECT_EQ(c[0], (Argv{"qutebrowser"}));
}

TEST(HostBrowser, CommandLineIsOneCandidateAsGiven)
{
	const auto c = HostBrowser::Candidates("", "brave-browser --new-window %s");
	ASSERT_EQ(c.size(), 1u);
	EXPECT_EQ(c[0], (Argv{"brave-browser", "--new-window", "%s"}));
}

TEST(HostBrowser, AutoAndEmptyContributeNothing)
{
	EXPECT_TRUE(HostBrowser::Candidates("", "auto").empty());
	EXPECT_TRUE(HostBrowser::Candidates("", "AUTO").empty());
	EXPECT_TRUE(HostBrowser::Candidates("", "").empty());
	EXPECT_TRUE(HostBrowser::Candidates("", "   ").empty());
}

TEST(HostBrowser, EnvEntriesComeBeforeTheSetting)
{
	const auto c = HostBrowser::Candidates("firefox:vivaldi %s", "brave");
	ASSERT_EQ(c.size(), 4u);
	EXPECT_EQ(c[0], (Argv{"firefox"}));
	EXPECT_EQ(c[1], (Argv{"vivaldi", "%s"}));
	EXPECT_EQ(c[2], (Argv{"brave-browser"}));
	EXPECT_EQ(c[3], (Argv{"brave"}));
}

TEST(HostBrowser, EnvListSkipsEmptyEntries)
{
	const auto c = HostBrowser::Candidates("::firefox::", "auto");
	ASSERT_EQ(c.size(), 1u);
	EXPECT_EQ(c[0], (Argv{"firefox"}));
}

TEST(HostBrowser, EnvEntryMayBeABrowserName)
{
	const auto c = HostBrowser::Candidates("edge", "auto");
	ASSERT_EQ(c.size(), 2u);
	EXPECT_EQ(c[0], (Argv{"microsoft-edge"}));
	EXPECT_EQ(c[1], (Argv{"microsoft-edge-stable"}));
}

TEST(HostBrowser, DriveLetterColonIsNotAListSeparator)
{
	const auto c = HostBrowser::Candidates("\"C:\\Program Files\\Brave\\brave.exe\" %s",
	                                       "auto");
	ASSERT_EQ(c.size(), 1u);
	EXPECT_EQ(c[0], (Argv{"C:\\Program Files\\Brave\\brave.exe", "%s"}));
}

TEST(HostBrowser, PlaceholderInsideAnArgumentTakesTheUrl)
{
	EXPECT_EQ(HostBrowser::BuildArgv({"x", "--url=%s"}, "http://127.0.0.1:8386/a"),
	          (Argv{"x", "--url=http://127.0.0.1:8386/a"}));
}

TEST(HostBrowser, UrlIsAppendedWhenNoPlaceholder)
{
	EXPECT_EQ(HostBrowser::BuildArgv({"firefox", "-P", "work"}, "http://h/p"),
	          (Argv{"firefox", "-P", "work", "http://h/p"}));
}

TEST(HostBrowser, PlaceholderReplacedOncePerArgument)
{
	// A URL containing %s must not be expanded again.
	EXPECT_EQ(HostBrowser::BuildArgv({"x", "%s"}, "http://h/?q=%s"),
	          (Argv{"x", "http://h/?q=%s"}));
	EXPECT_EQ(HostBrowser::BuildArgv({"x", "%s", "%s"}, "http://h/"),
	          (Argv{"x", "http://h/", "http://h/"}));
}

TEST(HostBrowser, UrlStaysOneArgumentWhateverItContains)
{
	const std::string hostile = "http://h/a b;c&&d$(e)`f`|g";
	const auto argv           = HostBrowser::BuildArgv({"x"}, hostile);
	ASSERT_EQ(argv.size(), 2u);
	EXPECT_EQ(argv[1], hostile);
}

using HostBrowser::Environment;

TEST(HostBrowser, AppImageVariablesAreRemoved)
{
	Environment env = {
	        {    "APPDIR",            "/mnt/app"},
	        {  "APPIMAGE", "/home/u/da.AppImage"},
	        {       "OWD",             "/home/u"},
	        {     "ARGV0",       "./da.AppImage"},
	        {"SHARUN_DIR",            "/mnt/app"},
	        {"LD_PRELOAD",  "libgamemodeauto.so"},
	        {      "HOME",             "/home/u"},
	        {      "PATH",            "/usr/bin"},
	};
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_EQ(env,
	          (Environment{
	                  {"HOME",  "/home/u"},
                          {"PATH", "/usr/bin"}
        }));
}

TEST(HostBrowser, XdgDataDirsLosesTheAppImageAndNixEntries)
{
	Environment env = {
	        {       "APPDIR","/mnt/app"                                 },
	        {"XDG_DATA_DIRS",
	         "/mnt/app/share:/run/current-system/sw/share:"
	         "/run/opengl-driver/share:/usr/local/share:/usr/share"},
	};
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_EQ(env.at("XDG_DATA_DIRS"), "/usr/local/share:/usr/share");
	EXPECT_FALSE(env.contains("APPDIR"));
}

TEST(HostBrowser, XdgDataDirsKeepsOrderOfTheRest)
{
	Environment env = {
	        {       "APPDIR",                "/mnt/app"},
	        {"XDG_DATA_DIRS", "/a:/mnt/app/share:/b:/c"},
	};
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_EQ(env.at("XDG_DATA_DIRS"), "/a:/b:/c");
}

TEST(HostBrowser, AlsaPathsInsideTheAppImageAreRemoved)
{
	Environment env = {
	        {         "APPDIR",            "/mnt/app"},
	        {"ALSA_CONFIG_DIR", "/mnt/app/share/alsa"},
	        {"ALSA_PLUGIN_DIR",   "/mnt/app/lib/alsa"},
	        {           "HOME",             "/home/u"},
	};
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_FALSE(env.contains("ALSA_CONFIG_DIR"));
	EXPECT_FALSE(env.contains("ALSA_PLUGIN_DIR"));
	EXPECT_EQ(env.at("HOME"), "/home/u");
}

TEST(HostBrowser, AlsaPathsOfTheHostAreKept)
{
	Environment env = {
	        {         "APPDIR",	                   "/mnt/app"},
	        {"ALSA_CONFIG_DIR",                    "/usr/share/alsa"},
	        {"ALSA_PLUGIN_DIR", "/usr/lib/x86_64-linux-gnu/alsa-lib"},
	};
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_EQ(env.at("ALSA_CONFIG_DIR"), "/usr/share/alsa");
	EXPECT_EQ(env.at("ALSA_PLUGIN_DIR"), "/usr/lib/x86_64-linux-gnu/alsa-lib");
}

TEST(HostBrowser, AlsaPathBesideTheAppImageIsKept)
{
	Environment env = {
	        {         "APPDIR",       "/mnt/app"},
	        {"ALSA_CONFIG_DIR", "/mnt/app2/alsa"},
	};
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_EQ(env.at("ALSA_CONFIG_DIR"), "/mnt/app2/alsa");
}

TEST(HostBrowser, DecorationPathsInsideTheAppImageAreRemoved)
{
	Environment env = {
	        {             "APPDIR",                        "/mnt/app"},
	        {"LIBDECOR_PLUGIN_DIR", "/mnt/app/lib/libdecor/plugins-1"},
	        {  "DOSBOX_DECOR_ICON",  "/mnt/app/dosbox-automation.png"},
	        {               "HOME",	                 "/home/u"},
	};
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_FALSE(env.contains("LIBDECOR_PLUGIN_DIR"));
	EXPECT_FALSE(env.contains("DOSBOX_DECOR_ICON"));
	EXPECT_EQ(env.at("HOME"), "/home/u");
}

TEST(HostBrowser, DecorationPathsOfTheHostAreKept)
{
	Environment env = {
	        {             "APPDIR",                      "/mnt/app"},
	        {"LIBDECOR_PLUGIN_DIR", "/usr/lib64/libdecor/plugins-1"},
	        {  "DOSBOX_DECOR_ICON",        "/home/u/icons/mine.png"},
	};
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_EQ(env.at("LIBDECOR_PLUGIN_DIR"), "/usr/lib64/libdecor/plugins-1");
	EXPECT_EQ(env.at("DOSBOX_DECOR_ICON"), "/home/u/icons/mine.png");
}

TEST(HostBrowser, AlsaPathsWithoutAppImageAreKept)
{
	const Environment before = {
	        {"ALSA_CONFIG_DIR", "/opt/da/share/dosbox-automation/alsa"},
	};
	Environment env = before;
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_EQ(env, before);
}

TEST(HostBrowser, EnvironmentWithoutAppImageIsUntouched)
{
	const Environment before = {
	        {         "HOME",                     "/home/u"},
	        {"XDG_DATA_DIRS", "/usr/local/share:/usr/share"},
	        {      "BROWSER",                       "brave"},
	};
	Environment env = before;
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_EQ(env, before);
}

TEST(HostBrowser, EmptyXdgDataDirsStaysEmpty)
{
	Environment env = {
	        {       "APPDIR", "/mnt/app"},
                {"XDG_DATA_DIRS",         ""}
        };
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_EQ(env.at("XDG_DATA_DIRS"), "");
}

TEST(HostBrowser, XdgDataDirsRemovedWhenNothingIsLeft)
{
	Environment env = {
	        {       "APPDIR",       "/mnt/app"},
                {"XDG_DATA_DIRS", "/mnt/app/share"}
        };
	HostBrowser::CleanChildEnvironment(env);
	EXPECT_FALSE(env.contains("XDG_DATA_DIRS"));
}

#if !defined(WIN32)
// Restores the variable on every exit, a failed ASSERT included.
class ScopedEnvironmentVariable {
public:
	ScopedEnvironmentVariable(const char* name, const std::string& value)
	        : name(name)
	{
		if (const char* previous = std::getenv(name)) {
			saved = previous;
		}
		setenv(name, value.c_str(), 1);
	}

	~ScopedEnvironmentVariable()
	{
		if (saved) {
			setenv(name, saved->c_str(), 1);
		} else {
			unsetenv(name);
		}
	}

	ScopedEnvironmentVariable(const ScopedEnvironmentVariable&) = delete;
	ScopedEnvironmentVariable& operator=(const ScopedEnvironmentVariable&) = delete;

private:
	const char* name                 = nullptr;
	std::optional<std::string> saved = {};
};

TEST(ScopedEnvironmentVariable, RestoresThePreviousValue)
{
	setenv("DOSBOX_TEST_ENV_GUARD", "before", 1);
	{
		const ScopedEnvironmentVariable guard("DOSBOX_TEST_ENV_GUARD",
		                                      "during");
		EXPECT_STREQ(std::getenv("DOSBOX_TEST_ENV_GUARD"), "during");
	}
	EXPECT_STREQ(std::getenv("DOSBOX_TEST_ENV_GUARD"), "before");
	unsetenv("DOSBOX_TEST_ENV_GUARD");
}

TEST(ScopedEnvironmentVariable, RemovesAVariableThatWasUnset)
{
	unsetenv("DOSBOX_TEST_ENV_GUARD");
	{
		const ScopedEnvironmentVariable guard("DOSBOX_TEST_ENV_GUARD",
		                                      "during");
		EXPECT_STREQ(std::getenv("DOSBOX_TEST_ENV_GUARD"), "during");
	}
	EXPECT_EQ(std::getenv("DOSBOX_TEST_ENV_GUARD"), nullptr);
}

// /bin/true is Linux-only; FreeBSD and macOS keep it in /usr/bin.
std::optional<std::string> FindTrueExecutable()
{
	constexpr std::array<const char*, 2> candidates = {"/usr/bin/true",
	                                                   "/bin/true"};
	for (const auto* candidate : candidates) {
		if (access(candidate, X_OK) == 0) {
			return candidate;
		}
	}
	return std::nullopt;
}

// Never let this reach SDL_OpenURL: on a desktop it starts the real
// browser. A BROWSER entry that exits at once proves the spawn path.
TEST(HostBrowser, OpenUrlSpawnsTheBrowserNamedInTheEnvironment)
{
	const auto true_path = FindTrueExecutable();
	if (!true_path) {
		GTEST_SKIP() << "no executable true in /usr/bin or /bin";
	}
	const ScopedEnvironmentVariable browser("BROWSER", *true_path);

	std::vector<std::string> opened = {};
	augra::Logger::instance().add_sink([&](augra::LogLevel,
	                                       const char* component,
	                                       const std::string& message) {
		if (std::string_view(component) == "host_browser") {
			opened.push_back(message);
		}
	});

	EXPECT_TRUE(HostBrowser::OpenUrl("http://127.0.0.1:1/"));
	augra::Logger::instance().clear_sinks();

	ASSERT_EQ(opened.size(), 1u);
	EXPECT_EQ(opened[0], "opened http://127.0.0.1:1/ with " + *true_path);
}
#endif

#if defined(WIN32)
struct ProbeScript {
	std::filesystem::path script = {};
	std::filesystem::path marker = {};
};

// A script that marks when it runs and then lives for three seconds. Its
// short path has no spaces, and its only colon follows the drive letter.
std::optional<ProbeScript> WriteProbeScript(const std::filesystem::path& dir)
{
	const auto short_dir = InheritanceProbe::ShortPath(dir);
	if (!short_dir) {
		return {};
	}
	auto probe   = ProbeScript{};
	probe.script = std::filesystem::path(*short_dir) / "probe.cmd";
	probe.marker = std::filesystem::path(*short_dir) / "up.txt";
	auto* f      = std::fopen(probe.script.string().c_str(), "wb");
	if (!f) {
		return {};
	}
	const auto body = "@echo up>" + probe.marker.string() +
	                  "\r\n@ping -n 4 127.0.0.1 >nul\r\n";
	std::fwrite(body.data(), 1, body.size(), f);
	std::fclose(f);
	return probe;
}

// Both ways the engine opens a page: a browser lives long, and one holding an
// engine handle keeps a capture file or a disk image locked for its lifetime.
enum class PageRoute { ConfiguredBrowser, DefaultBrowser };

void ExpectNoEngineHandleInThePage(const PageRoute route)
{
	using namespace InheritanceProbe;
	const auto dir = TestTempDir::MakeUnique("browser_inherit_");
	ASSERT_FALSE(dir.empty());
	const auto probe = WriteProbeScript(dir);
	ASSERT_TRUE(probe) << dir.string();
	const bool configured = route == PageRoute::ConfiguredBrowser;
	const TestHome::ScopedEnv browser(
	        "BROWSER",
	        configured ? std::optional<std::string>(probe->script.string())
	                   : std::nullopt);
	const auto file   = dir / "held.bin";
	const HANDLE ours = OpenInheritable(file);
	ASSERT_NE(ours, INVALID_HANDLE_VALUE);
	const bool opened = HostBrowser::OpenUrl(
	        configured ? "http://127.0.0.1:1/" : probe->script.string());
	CloseHandle(ours);
	ASSERT_TRUE(opened);
	ASSERT_TRUE(WaitForFile(probe->marker, std::chrono::milliseconds(10000)));

	EXPECT_TRUE(OpensExclusively(file));
	std::error_code ec = {};
	std::filesystem::remove_all(dir, ec);
}

TEST(HostBrowser, AConfiguredBrowserGetsNoEngineHandle)
{
	ExpectNoEngineHandleInThePage(PageRoute::ConfiguredBrowser);
}

// Without BROWSER and with browser = auto the shell starts what the URL
// names; a script here, so the test can see what it holds.
TEST(HostBrowser, TheDefaultBrowserPathGetsNoEngineHandle)
{
	ExpectNoEngineHandleInThePage(PageRoute::DefaultBrowser);
}
#endif

} // namespace
