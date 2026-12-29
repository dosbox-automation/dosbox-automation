// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
// A moved cache folder stands for the engine's hidden folders (ada-g2q4). Its
// host name is upper case, so a typed name reaches it past the directory
// cache, as on a case-insensitive host.

#include "dos/drives.h"

#include "dos/dos.h"
#include "dos/programs/mount_policy.h"
#include "dosbox.h"
#include "dosbox_test_fixture.h"
#include "misc/cross.h"
#include "misc/support.h"
#include "test_temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

constexpr int DriveC = 2;

class EngineFilesHiddenTest : public DOSBoxTestFixture {
protected:
	void SetUp() override
	{
		DOSBoxTestFixture::SetUp();
		root = TestTempDir::MakeUnique("engine_files_");
		ASSERT_FALSE(root.empty());
		root = fs::canonical(root);
		Write(root / "CACHE" / "SAVE.DAT", "secret");
		Write(root / "other" / "SAVE.DAT", "plain");
		Write(root / "GAME.TXT", "game");
		MountPolicy::SetArchiveFolders({root / "CACHE"});
	}

	void TearDown() override
	{
		Drives.at(DriveC) = nullptr;
		drive.reset();
		MountPolicy::SetArchiveFolders({});
		std::error_code ec = {};
		fs::remove_all(root, ec);
		DOSBoxTestFixture::TearDown();
	}

	static void Write(const fs::path& path, const std::string& text)
	{
		fs::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary) << text;
	}

	static std::string Read(const fs::path& path)
	{
		std::ifstream in(path, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), {});
	}

	void Mount(const fs::path& folder)
	{
		// MOUNT ends the folder with the host's separator.
		drive = std::make_shared<localDrive>(
		        (folder.string() + CROSS_FILESPLIT).c_str(),
		        512,
		        32,
		        32765,
		        16000,
		        248,
		        false,
		        true);
		Drives.at(DriveC) = drive;
	}

	static std::vector<std::string> Dir(const char* search)
	{
		std::vector<std::string> names = {};
		FatAttributeFlags attr         = {};
		attr.directory                 = true;
		if (!DOS_FindFirst(search, attr, false)) {
			return names;
		}
		for (;;) {
			DOS_DTA dta(dos.dta());
			DOS_DTA::Result result = {};
			dta.GetResult(result);
			names.push_back(result.name);
			if (!DOS_FindNext()) {
				break;
			}
		}
		return names;
	}

	fs::path root                     = {};
	std::shared_ptr<localDrive> drive = {};
};

} // namespace

TEST_F(EngineFilesHiddenTest, TheFolderIsNotListed)
{
	Mount(root);
	const auto names = Dir("C:\\*.*");
	EXPECT_NE(std::find(names.begin(), names.end(), "OTHER"), names.end());
	EXPECT_NE(std::find(names.begin(), names.end(), "GAME.TXT"), names.end());
	EXPECT_EQ(std::find(names.begin(), names.end(), "CACHE"), names.end());
	const auto inside = Dir("C:\\CACHE\\*.*");
	EXPECT_TRUE(inside.empty()) << testing::PrintToString(inside);
}

TEST_F(EngineFilesHiddenTest, NothingInItOpensOrExists)
{
	Mount(root);
	EXPECT_EQ(drive->FileOpen("CACHE\\SAVE.DAT", OPEN_READ), nullptr);
	// DOS answers as for a folder that is not there.
	uint16_t handle = 0;
	EXPECT_FALSE(DOS_OpenFile("C:\\NOSUCH\\SAVE.DAT", OPEN_READ, &handle, true));
	const auto missing = dos.errorcode;
	EXPECT_FALSE(DOS_OpenFile("C:\\CACHE\\SAVE.DAT", OPEN_READ, &handle, true));
	EXPECT_EQ(dos.errorcode, missing);
	EXPECT_FALSE(drive->FileExists("CACHE\\SAVE.DAT"));
	FatAttributeFlags attr = {};
	EXPECT_FALSE(drive->GetFileAttr("CACHE\\SAVE.DAT", &attr));
	EXPECT_FALSE(drive->TestDir("CACHE"));
	EXPECT_NE(drive->FileOpen("OTHER\\SAVE.DAT", OPEN_READ), nullptr);
}

TEST_F(EngineFilesHiddenTest, NothingIsCreatedInIt)
{
	Mount(root);
	EXPECT_EQ(drive->FileCreate("CACHE\\NEW.DAT", {}), nullptr);
	EXPECT_EQ(dos.errorcode, DOSERR_ACCESS_DENIED);
	EXPECT_FALSE(fs::exists(root / "CACHE" / "NEW.DAT"));
	EXPECT_FALSE(drive->MakeDir("CACHE\\SUB"));
	EXPECT_FALSE(fs::exists(root / "CACHE" / "SUB"));
}

TEST_F(EngineFilesHiddenTest, NothingIsRenamedIntoOrOutOfIt)
{
	Mount(root);
	EXPECT_FALSE(drive->Rename("GAME.TXT", "CACHE\\GAME.TXT"));
	EXPECT_TRUE(fs::exists(root / "GAME.TXT"));
	EXPECT_FALSE(fs::exists(root / "CACHE" / "GAME.TXT"));
	EXPECT_FALSE(drive->Rename("CACHE\\SAVE.DAT", "STOLEN.DAT"));
	EXPECT_EQ(Read(root / "CACHE" / "SAVE.DAT"), "secret");
	EXPECT_FALSE(fs::exists(root / "STOLEN.DAT"));
	EXPECT_FALSE(drive->Rename("CACHE", "OPEN"));
	EXPECT_TRUE(fs::is_directory(root / "CACHE"));
}

TEST_F(EngineFilesHiddenTest, NothingInItIsDeleted)
{
	Mount(root);
	EXPECT_FALSE(drive->FileUnlink("CACHE\\SAVE.DAT"));
	EXPECT_EQ(dos.errorcode, DOSERR_FILE_NOT_FOUND);
	EXPECT_EQ(Read(root / "CACHE" / "SAVE.DAT"), "secret");
	EXPECT_FALSE(drive->RemoveDir("CACHE"));
	EXPECT_TRUE(fs::is_directory(root / "CACHE"));
	EXPECT_TRUE(drive->FileUnlink("OTHER\\SAVE.DAT"));
}

// The owner may mount an engine folder itself; it hides only what lies below
// a drive's folder.
TEST_F(EngineFilesHiddenTest, ADriveOfTheFolderItselfSeesItsContent)
{
	// MOUNT hands the drive its folder with a trailing separator.
	const auto hidden = MountPolicy::HiddenBelow((root / "CACHE").string() +
	                                             CROSS_FILESPLIT);
	EXPECT_TRUE(hidden.IsEmpty()) << testing::PrintToString(hidden.folders)
	                              << testing::PrintToString(hidden.files);
	Mount(root / "CACHE");
	EXPECT_NE(drive->FileOpen("SAVE.DAT", OPEN_READ), nullptr);
}

#if !defined(WIN32)
TEST_F(EngineFilesHiddenTest, ALinkIntoTheFolderReachesNothing)
{
	fs::create_directory_symlink(root / "CACHE", root / "LINK");
	Mount(root);
	EXPECT_EQ(drive->FileOpen("LINK\\SAVE.DAT", OPEN_READ), nullptr);
	const auto inside = Dir("C:\\LINK\\*.*");
	EXPECT_TRUE(inside.empty()) << testing::PrintToString(inside);
}
#endif

#if !defined(WIN32)
// A link the guest did not make, as a game folder unpacked from a tar has.
TEST_F(EngineFilesHiddenTest, ALinkOutOfTheDriveReachesNothing)
{
	fs::create_directory_symlink(root / "CACHE", root / "other" / "LINK");
	fs::create_symlink(get_executable_file(), root / "other" / "ENGINE.EXE");
	Mount(root / "other");
	EXPECT_EQ(drive->FileOpen("LINK\\SAVE.DAT", OPEN_READ), nullptr);
	EXPECT_EQ(drive->FileCreate("LINK\\NEW.DAT", {}), nullptr);
	EXPECT_FALSE(fs::exists(root / "CACHE" / "NEW.DAT"));
	EXPECT_EQ(drive->FileOpen("ENGINE.EXE", OPEN_READ), nullptr);
	const auto inside = Dir("C:\\LINK\\*.*");
	EXPECT_TRUE(inside.empty()) << testing::PrintToString(inside);
	EXPECT_NE(drive->FileOpen("SAVE.DAT", OPEN_READ), nullptr);
}
#endif

// The overlay opens its own folder's names directly, past the base drive.
TEST_F(EngineFilesHiddenTest, ALinkInAnOverlayReachesNothing)
{
	fs::create_directories(root / "ovl");
	fs::create_directory_symlink(root / "CACHE", root / "ovl" / "LINK");
	fs::create_symlink(get_executable_file(), root / "ovl" / "ENGINE.EXE");
	uint8_t error = 0;
	auto overlay  = std::make_shared<Overlay_Drive>(
                ((root / "other").string() + CROSS_FILESPLIT).c_str(),
                ((root / "ovl").string() + CROSS_FILESPLIT).c_str(),
                512,
                32,
                32765,
                16000,
                248,
                error);
	ASSERT_EQ(error, 0);
	Drives.at(DriveC) = overlay;
	EXPECT_EQ(overlay->FileOpen("LINK\\SAVE.DAT", OPEN_READ), nullptr);
	EXPECT_FALSE(overlay->FileExists("LINK\\SAVE.DAT"));
	FatAttributeFlags attr = {};
	EXPECT_FALSE(overlay->GetFileAttr("LINK\\SAVE.DAT", &attr));
	EXPECT_EQ(overlay->FileCreate("LINK\\NEW.DAT", {}), nullptr);
	EXPECT_FALSE(fs::exists(root / "CACHE" / "NEW.DAT"));
	EXPECT_FALSE(overlay->FileUnlink("LINK\\SAVE.DAT"));
	EXPECT_EQ(Read(root / "CACHE" / "SAVE.DAT"), "secret");
	EXPECT_FALSE(overlay->Rename("LINK\\SAVE.DAT", "STOLEN.DAT"));
	EXPECT_FALSE(fs::exists(root / "ovl" / "STOLEN.DAT"));
	EXPECT_FALSE(overlay->MakeDir("LINK\\SUB"));
	EXPECT_FALSE(fs::exists(root / "CACHE" / "SUB"));
	EXPECT_EQ(overlay->FileOpen("ENGINE.EXE", OPEN_READ), nullptr);
	const auto inside = Dir("C:\\LINK\\*.*");
	EXPECT_TRUE(inside.empty()) << testing::PrintToString(inside);
	EXPECT_NE(overlay->FileCreate("NEW.DAT", {}), nullptr);
	EXPECT_TRUE(fs::exists(root / "ovl" / "NEW.DAT"));
	Drives.at(DriveC) = nullptr;
}

// What the program loads lies beside it: libraries by name, lib/, plugins/.
TEST(EngineFilesHidden, TheProgramFolderKeepsItsCode)
{
	const auto program = fs::weakly_canonical(get_executable_file()).parent_path();
	for (const auto& root : {program.parent_path(), program}) {
		const auto hidden = MountPolicy::DriveHiddenPaths(root);
		EXPECT_TRUE(hidden.Hides(program / "LIBSLIRP.DLL")) << root;
		EXPECT_TRUE(hidden.Hides(program / "libSDL3.so.0")) << root;
		EXPECT_TRUE(hidden.Hides(program / "libz.so")) << root;
		EXPECT_TRUE(hidden.Hides(program / "libfoo.dylib")) << root;
		EXPECT_TRUE(hidden.Hides(program / "lib" / "libSDL3.so.0")) << root;
		EXPECT_TRUE(hidden.Hides(program / "plugins" / "x.clap")) << root;
		EXPECT_FALSE(hidden.Hides(program / "GAME.DAT")) << root;
		EXPECT_FALSE(hidden.Hides(program / "NEWGAME")) << root;
		EXPECT_FALSE(hidden.Hides(program / "CMakeFiles" / "GAME.DLL"))
		        << root;
	}
}

// The host runs these: a tarball's launcher one folder up, the clients.
TEST(EngineFilesHidden, TheScriptsWeShipAreHidden)
{
	const auto program = fs::weakly_canonical(get_executable_file()).parent_path();
	const auto root   = program.parent_path();
	const auto hidden = MountPolicy::DriveHiddenPaths(root.parent_path());
	for (const auto& folder : {program, root}) {
		for (const auto* name : {"dosbox-automation",
		                         "dosboxctl",
		                         "cheat-workbench.sh",
		                         "cheat-workbench.cmd"}) {
			EXPECT_TRUE(hidden.Hides(folder / name)) << folder / name;
		}
	}
	EXPECT_FALSE(hidden.Hides(root / "GAME.EXE"));
}

// The engine loads .clap plugins from every one of these.
TEST(EngineFilesHidden, EveryPluginFolderIsClosed)
{
	const auto program = fs::weakly_canonical(get_executable_file()).parent_path();
	const auto closed = MountPolicy::EngineClosedFolders();
	for (const auto& folder : {fs::current_path() / "plugins",
	                           program / "plugins",
	                           program.parent_path() / "plugins"}) {
		EXPECT_TRUE(MountPolicy::IsUnderAnyRoot(
		        fs::weakly_canonical(folder) / "x.clap", closed))
		        << folder;
	}
}

// The webserver serves its pages from the resources, on the API's origin.
TEST(EngineFilesHidden, TheResourcesTheWebserverServesAreClosed)
{
	const auto web = get_resource_path("webserver");
	ASSERT_FALSE(web.empty());
	const auto closed = MountPolicy::EngineClosedFolders();
	EXPECT_TRUE(MountPolicy::IsUnderAnyRoot(fs::weakly_canonical(web) / "x.js",
	                                        closed))
	        << testing::PrintToString(closed);
}

TEST(EngineFilesHidden, TheExecutableBelowADriveIsHidden)
{
	const auto exe    = fs::weakly_canonical(get_executable_file());
	const auto hidden = MountPolicy::HiddenBelow(exe.parent_path());
	EXPECT_TRUE(hidden.Hides(exe));
	EXPECT_FALSE(hidden.Hides(exe.parent_path() / "not-the-engine"));
	EXPECT_FALSE(MountPolicy::HiddenBelow(exe).Hides(exe));
}

TEST_F(EngineFilesHiddenTest, AnOverlayFolderHoldingTheFolderIsRefused)
{
	EXPECT_TRUE(MountPolicy::OverlayFolderReachesEngineFiles(root));
	EXPECT_TRUE(MountPolicy::OverlayFolderReachesEngineFiles(
	        root.string() + CROSS_FILESPLIT));
}

TEST_F(EngineFilesHiddenTest, AnOverlayFolderAtOrInsideTheFolderIsRefused)
{
	fs::create_directories(root / "CACHE" / "SUB");
	EXPECT_TRUE(MountPolicy::OverlayFolderReachesEngineFiles(root / "CACHE"));
	EXPECT_TRUE(MountPolicy::OverlayFolderReachesEngineFiles(root / "CACHE" /
	                                                         "SUB"));
}

TEST_F(EngineFilesHiddenTest, AnOverlayFolderBesideTheFolderIsAllowed)
{
	EXPECT_FALSE(MountPolicy::OverlayFolderReachesEngineFiles(root / "other"));
}

TEST_F(EngineFilesHiddenTest, AnOverlayFolderThatDoesNotResolveIsRefused)
{
	EXPECT_TRUE(MountPolicy::OverlayFolderReachesEngineFiles(root / "NOSUCH"));
}

TEST(EngineFilesHidden, AnOverlayFolderHoldingTheExecutableIsRefused)
{
	const auto exe = fs::weakly_canonical(get_executable_file());
	EXPECT_TRUE(MountPolicy::OverlayFolderReachesEngineFiles(exe.parent_path()));
}

TEST(EngineFilesHidden, AnOverlayFolderAtTheConfigFolderIsRefused)
{
	init_config_dir();
	const auto config = get_config_dir();
	fs::create_directories(config);
	EXPECT_TRUE(MountPolicy::OverlayFolderReachesEngineFiles(config));
	EXPECT_TRUE(MountPolicy::OverlayFolderReachesEngineFiles(
	        config.parent_path()));
}

TEST(EngineFilesHidden, TheTokenFolderIsClosed)
{
	init_config_dir();
	const auto token_folder = fs::weakly_canonical(get_config_dir() /
	                                               DefaultWebserverDir);
	const auto closed       = MountPolicy::EngineClosedFolders();
	EXPECT_NE(std::find(closed.begin(), closed.end(), token_folder), closed.end())
	        << testing::PrintToString(closed);
	for (const auto& folder : MountPolicy::EngineFolders()) {
		EXPECT_NE(std::find(closed.begin(), closed.end(), folder),
		          closed.end())
		        << folder;
	}
}

// Renaming a folder that holds a closed one would move it out of the list.
TEST_F(EngineFilesHiddenTest, AFolderHoldingTheFolderIsNotRenamed)
{
	Write(root / "deep" / "CACHE" / "SAVE.DAT", "secret");
	MountPolicy::SetArchiveFolders({root / "deep" / "CACHE"});
	Mount(root);
	EXPECT_FALSE(DOS_Rename("C:\\DEEP", "C:\\OPEN"));
	EXPECT_TRUE(fs::is_directory(root / "deep" / "CACHE"));
	EXPECT_FALSE(fs::exists(root / "OPEN"));
}

// A prepared tree must not become a closed folder's missing parent.
TEST_F(EngineFilesHiddenTest, NothingIsRenamedAboveTheFolder)
{
	MountPolicy::SetArchiveFolders({root / "LATER" / "CACHE"});
	Mount(root);
	ASSERT_TRUE(drive->MakeDir("PREP"));
	ASSERT_TRUE(drive->MakeDir("PREP\\CACHE"));
	EXPECT_FALSE(DOS_Rename("C:\\PREP", "C:\\LATER"));
	EXPECT_FALSE(fs::exists(root / "LATER"));
	EXPECT_TRUE(fs::is_directory(root / "PREP"));
	EXPECT_TRUE(DOS_Rename("C:\\PREP", "C:\\ELSE"));
}

#if !defined(WIN32)
// weakly_canonical does not follow a link whose target is missing.
TEST_F(EngineFilesHiddenTest, ALinkToAMissingFileInTheFolderCreatesNothing)
{
	fs::create_symlink(root / "CACHE" / "NEW.LUA", root / "other" / "L.TXT");
	Mount(root / "other");
	EXPECT_EQ(drive->FileCreate("L.TXT", {}), nullptr);
	EXPECT_FALSE(fs::exists(root / "CACHE" / "NEW.LUA"));
}
#endif

// A hidden entry takes no ~N tail from a visible one beside it.
TEST_F(EngineFilesHiddenTest, AHiddenFolderTakesNoShortName)
{
	Write(root / "dosbox-automation" / "dosbox-automation.conf", "[cpu]");
	Write(root / "dosbox-games" / "LIST.TXT", "list");
	MountPolicy::SetArchiveFolders({root / "CACHE", root / "dosbox-automation"});
	Mount(root);
	const auto names = Dir("C:\\DOSBOX*");
	EXPECT_EQ(names, std::vector<std::string>{"DOSBOX~1"});
	EXPECT_NE(drive->FileOpen("DOSBOX~1\\LIST.TXT", OPEN_READ), nullptr);
}

// A name DOS writes in code page 437, beside the hidden folder (ada-f4ta).
TEST_F(EngineFilesHiddenTest, ANameDosMadeUpBesideItOpensWhileItStaysHidden)
{
	Mount(root);
	ASSERT_NE(drive->FileCreate("\x8E.TXT", {}), nullptr);
	EXPECT_NE(drive->FileOpen("\x8E.TXT", OPEN_READ), nullptr);
	EXPECT_EQ(drive->FileOpen("CACHE\\SAVE.DAT", OPEN_READ), nullptr);
	const auto names = Dir("C:\\*.*");
	EXPECT_EQ(std::find(names.begin(), names.end(), "CACHE"), names.end());
}

#if defined(WIN32)
// Fail closed: a path the rules cannot be compared against is hidden.
TEST_F(EngineFilesHiddenTest, APathThatCannotBeConvertedCountsAsHidden)
{
	const auto hidden = MountPolicy::HiddenBelow(root);
	ASSERT_FALSE(hidden.IsEmpty());
	const auto lone_surrogate = root / std::wstring(1, wchar_t{0xD800});
	EXPECT_NO_THROW(EXPECT_TRUE(hidden.Hides(lone_surrogate)));
}
#endif
