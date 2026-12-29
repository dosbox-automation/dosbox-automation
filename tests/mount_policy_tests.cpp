// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#include "dos/programs/mount_policy.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include <gtest/gtest.h>

#include "archive_fixtures.h"
#include "cd_image_fixtures.h"
#include "misc/cross.h"
#include "misc/support.h"
#include "test_home.h"
#include "test_temp_dir.h"

#if !defined(WIN32)
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace {

namespace fs = std::filesystem;

// A system directory the host does not reach through a symlink
#if defined(__APPLE__)
constexpr auto kPlainSystemDir = "/private/etc";
#elif !defined(WIN32)
constexpr auto kPlainSystemDir = "/etc";
#endif

// -- Test fixture: temp directory with automatic cleanup --

class MountPolicyTest : public testing::Test {
protected:
	fs::path tmp_dir = {};

	void SetUp() override
	{
		tmp_dir = TestTempDir::MakeUnique("mount_policy_");
		ASSERT_FALSE(tmp_dir.empty());
	}

	void TearDown() override
	{
		MountPolicy::SetInjectionPossible(false);
		if (!tmp_dir.empty() && fs::exists(tmp_dir)) {
			fs::remove_all(tmp_dir);
		}
	}

	// Create a file with given content
	fs::path CreateFile(const std::string& name, const std::string& content = "")
	{
		const auto path = tmp_dir / name;
		fs::create_directories(path.parent_path());
		auto out = std::ofstream(path, std::ios::binary);
		out << content;
		return path;
	}

	// Create a directory
	fs::path CreateDir(const std::string& name)
	{
		const auto path = tmp_dir / name;
		fs::create_directories(path);
		return path;
	}

	// Create a symlink. Directory targets need a directory symlink:
	// on Windows file and directory symlinks are distinct link types,
	// and a file symlink to a directory does not resolve as one.
	fs::path CreateSymlink(const fs::path& target, const std::string& link_name)
	{
		const auto link_path = tmp_dir / link_name;
		std::error_code ec   = {};
		if (fs::is_directory(target)) {
			fs::create_directory_symlink(target, link_path, ec);
		} else {
			fs::create_symlink(target, link_path, ec);
		}
		EXPECT_FALSE(ec) << "symlink creation failed: " << ec.message();
		return link_path;
	}

	// Windows permits symlink creation only with Developer Mode or
	// SeCreateSymbolicLinkPrivilege; symlink tests skip where absent
	bool SymlinksAvailable()
	{
		const auto probe   = tmp_dir / "symlink_probe";
		std::error_code ec = {};
		fs::create_directory_symlink(tmp_dir, probe, ec);
		if (ec) {
			return false;
		}
		fs::remove(probe, ec);
		return true;
	}

	// Write a minimal FAT boot sector image (512 bytes, 0x55AA at 510)
	fs::path CreateFatImage(const std::string& name)
	{
		const auto path = tmp_dir / name;
		fs::create_directories(path.parent_path());
		auto out = std::ofstream(path, std::ios::binary);
		auto buf = std::array<uint8_t, 512>{};
		buf[510] = 0x55;
		buf[511] = 0xAA;
		out.write(reinterpret_cast<const char*>(buf.data()), buf.size());
		return path;
	}

	// Write a minimal ISO 9660 image with "CD001" at offset 0x8001
	fs::path CreateIsoImage(const std::string& name)
	{
		const auto path = tmp_dir / name;
		fs::create_directories(path.parent_path());
		auto out = std::ofstream(path, std::ios::binary);
		// Write zeros up to 0x8001, then "CD001"
		auto zeroes = std::vector<char>(0x8001, '\0');
		out.write(zeroes.data(),
		          static_cast<std::streamsize>(zeroes.size()));
		out.write("CD001", 5);
		return path;
	}

	// Write a CUE sheet
	fs::path CreateCueSheet(const std::string& name)
	{
		return CreateFile(name,
		                  "FILE \"game.bin\" BINARY\n"
		                  "  TRACK 01 MODE1/2352\n"
		                  "    INDEX 01 00:00:00\n");
	}

	// Write a floppy image of the given size (all zeroes, no boot
	// signature - like early-80s self-booting game disks)
	fs::path CreateFloppyImage(const std::string& name, std::size_t size = 1474560)
	{
		const auto path = tmp_dir / name;
		fs::create_directories(path.parent_path());
		auto out = std::ofstream(path, std::ios::binary);
		auto buf = std::vector<char>(size, '\0');
		out.write(buf.data(), static_cast<std::streamsize>(buf.size()));
		return path;
	}
};

// -- CanonicalizeExisting --

TEST_F(MountPolicyTest, CanonicalizeExistingDir)
{
	const auto dir    = CreateDir("gamedir");
	const auto result = MountPolicy::CanonicalizeExisting(dir);
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(*result, fs::canonical(dir));
}

TEST_F(MountPolicyTest, CanonicalizeNonexistent)
{
	const auto result = MountPolicy::CanonicalizeExisting(tmp_dir /
	                                                      "does_not_exist");
	EXPECT_FALSE(result.has_value());
}

TEST_F(MountPolicyTest, CanonicalizeResolvesTraversal)
{
	const auto dir       = CreateDir("a/b");
	const auto traversal = dir / ".." / "b";
	const auto result    = MountPolicy::CanonicalizeExisting(traversal);
	ASSERT_TRUE(result.has_value());
	EXPECT_EQ(*result, fs::canonical(dir));
}

// -- HasSymlinkComponent --

TEST_F(MountPolicyTest, NoSymlinksInPath)
{
	const auto dir = CreateDir("clean/sub");
	EXPECT_FALSE(MountPolicy::HasSymlinkComponent(dir));
}

TEST_F(MountPolicyTest, SymlinkInPath)
{
	if (!SymlinksAvailable()) {
		GTEST_SKIP() << "symlink creation not permitted on this host";
	}
	const auto real_dir = CreateDir("real_target");
	const auto link     = CreateSymlink(real_dir, "link_to_target");
	EXPECT_TRUE(MountPolicy::HasSymlinkComponent(link));
}

TEST_F(MountPolicyTest, SymlinkAsIntermediateComponent)
{
	if (!SymlinksAvailable()) {
		GTEST_SKIP() << "symlink creation not permitted on this host";
	}
	const auto real_dir = CreateDir("real_parent/child");
	const auto link = CreateSymlink(real_dir.parent_path(), "link_parent");
	const auto through_link = tmp_dir / "link_parent" / "child";
	EXPECT_TRUE(MountPolicy::HasSymlinkComponent(through_link));
}

// -- IsUnderSystemPath --

#if !defined(WIN32)
TEST(MountPolicySystemPath, RootIsSystemPath)
{
	EXPECT_TRUE(MountPolicy::IsUnderSystemPath(fs::path("/")));
}

TEST(MountPolicySystemPath, EtcIsSystemPath)
{
	EXPECT_TRUE(MountPolicy::IsUnderSystemPath(fs::path("/etc")));
}

TEST(MountPolicySystemPath, EtcShadowIsSystemPath)
{
	EXPECT_TRUE(MountPolicy::IsUnderSystemPath(fs::path("/etc/shadow")));
}

TEST(MountPolicySystemPath, ProcIsSystemPath)
{
	EXPECT_TRUE(MountPolicy::IsUnderSystemPath(fs::path("/proc")));
}

TEST(MountPolicySystemPath, EtceteraIsNotSystemPath)
{
	// "/etcetera" must NOT match "/etc"
	EXPECT_FALSE(MountPolicy::IsUnderSystemPath(fs::path("/etcetera")));
}

TEST(MountPolicySystemPath, HomeIsNotSystemPath)
{
	EXPECT_FALSE(MountPolicy::IsUnderSystemPath(fs::path("/home/user")));
}

TEST(MountPolicySystemPath, OptIsNotSystemPath)
{
	EXPECT_FALSE(MountPolicy::IsUnderSystemPath(fs::path("/opt/games")));
}
#endif

// -- Windows reserved device names (aug-4tvb) --
// Pure string logic compiled on every platform; only the validator
// call sites are Windows-gated, so these tests run on Linux too.

TEST(WindowsReservedNames, RecognizesEveryReservedName)
{
	const char* reserved[] = {"CON",
	                          "PRN",
	                          "AUX",
	                          "NUL",
	                          "CLOCK$",
	                          "CONIN$",
	                          "CONOUT$",
	                          "COM1",
	                          "COM5",
	                          "COM9",
	                          "LPT1",
	                          "LPT5",
	                          "LPT9"};
	for (const auto* name : reserved) {
		EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName(name)) << name;
	}
}

TEST(WindowsReservedNames, MatchesCaseInsensitive)
{
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("con"));
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("Com1"));
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("lpt9"));
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("clock$"));
}

TEST(WindowsReservedNames, MatchesStemBeforeFirstDot)
{
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("CON.txt"));
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("com1.img"));
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("NUL.tar.gz"));
}

TEST(WindowsReservedNames, TrimsTrailingDotsAndSpaces)
{
	// Win32 strips trailing dots and spaces before name resolution,
	// so "CON." and "CON " reach the CON device.
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("CON."));
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("CON..."));
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("AUX   "));
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("COM1 .txt"));
}

TEST(WindowsReservedNames, MatchesSuperscriptDigits)
{
	// COM and LPT with superscript one, two, three are reserved too
	// (Win32 file naming rules); UTF-8 encodings of U+00B9/B2/B3.
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("COM\xC2\xB9"));
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("COM\xC2\xB2"));
	EXPECT_TRUE(MountPolicy::IsWindowsReservedDeviceName("LPT\xC2\xB3"));
}

TEST(WindowsReservedNames, RejectsNearMisses)
{
	const char* clean[] = {"COM0",
	                       "COM10",
	                       "LPT0",
	                       "LPT10",
	                       "COM",
	                       "LPT",
	                       "CONSOLE",
	                       "NULL",
	                       "CONX",
	                       "XCON",
	                       "CLOCK",
	                       "CONIN",
	                       "disk1.img",
	                       ""};
	for (const auto* name : clean) {
		EXPECT_FALSE(MountPolicy::IsWindowsReservedDeviceName(name)) << name;
	}
}

TEST(WindowsReservedNames, ChecksEveryPathComponent)
{
	EXPECT_TRUE(MountPolicy::HasWindowsReservedComponent(
	        fs::path("C:\\games\\AUX\\disk.img")));
	EXPECT_TRUE(MountPolicy::HasWindowsReservedComponent(fs::path("COM1.img")));
	EXPECT_FALSE(MountPolicy::HasWindowsReservedComponent(
	        fs::path("C:\\games\\doom\\disk.img")));
}

// -- Windows system path list construction (aug-4tvb) --

static std::string FakeEnv(const char* var)
{
	const std::string name = var;
	if (name == "SYSTEMROOT") {
		return "C:\\Temp";
	}
	if (name == "TEMP") {
		return "C:\\Users\\test\\AppData\\Local\\Temp";
	}
	return {};
}

TEST(WindowsSystemPaths, LiteralBaselineSurvivesLyingEnvironment)
{
	// SYSTEMROOT=C:\Temp must not unblock the real C:\Windows: the
	// list is fixed literals UNIONED with the environment, never the
	// environment alone.
	const auto paths = MountPolicy::BuildWindowsSystemPaths(&FakeEnv);

	auto contains = [&](const char* p) {
		for (const auto& entry : paths) {
			if (entry.string() == p) {
				return true;
			}
		}
		return false;
	};

	EXPECT_TRUE(contains("C:\\Windows"));
	EXPECT_TRUE(contains("C:\\Windows\\System32"));
	EXPECT_TRUE(contains("C:\\Windows\\SysWOW64"));
	EXPECT_TRUE(contains("C:\\Program Files"));
	EXPECT_TRUE(contains("C:\\Program Files (x86)"));
	EXPECT_TRUE(contains("C:\\ProgramData"));
	EXPECT_TRUE(contains("C:\\Temp"));
	EXPECT_TRUE(contains("C:\\Users\\test\\AppData\\Local\\Temp"));
}

TEST(WindowsSystemPaths, TempBlockedOnEveryDriveLetter)
{
	const auto paths = MountPolicy::BuildWindowsSystemPaths(&FakeEnv);

	auto contains = [&](const std::string& p) {
		for (const auto& entry : paths) {
			if (entry.string() == p) {
				return true;
			}
		}
		return false;
	};

	for (char drive = 'A'; drive <= 'Z'; ++drive) {
		const auto d = std::string(1, drive);
		EXPECT_TRUE(contains(d + ":\\Temp")) << drive;
		EXPECT_TRUE(contains(d + ":\\TMP")) << drive;
		EXPECT_TRUE(contains(d + ":\\TmpDir")) << drive;
		EXPECT_TRUE(contains(d + ":\\Windows\\Temp")) << drive;
	}
}

#if defined(WIN32)
TEST(WindowsSystemPaths, HostsDirectoryCoveredByThePrefixes)
{
	// The hosts directory needs a test, not an entry: it lives under
	// System32, so the prefix rules must reach it with no entry of
	// its own. Prefix matching with backslash separators is compiled
	// only on Windows, so this runs on the builder VM.
	const auto paths = MountPolicy::BuildWindowsSystemPaths(&FakeEnv);
	EXPECT_TRUE(MountPolicy::IsUnderAnyRoot(
	        fs::path("C:\\Windows\\System32\\drivers\\etc"), paths));
}
#endif

TEST(WindowsSystemPaths, EmptyEnvironmentStillYieldsLiterals)
{
	const auto paths = MountPolicy::BuildWindowsSystemPaths(
	        [](const char*) { return std::string{}; });

	ASSERT_FALSE(paths.empty());
	bool has_windows = false;
	for (const auto& entry : paths) {
		if (entry.string() == "C:\\Windows") {
			has_windows = true;
		}
	}
	EXPECT_TRUE(has_windows);
}

// -- IsUnderAnyRoot --

TEST_F(MountPolicyTest, PathUnderRoot)
{
	const auto root = CreateDir("allowed");
	const auto sub  = CreateDir("allowed/game1");
	EXPECT_TRUE(MountPolicy::IsUnderAnyRoot(fs::canonical(sub), {root}));
}

TEST_F(MountPolicyTest, PathIsRoot)
{
	const auto root = CreateDir("allowed");
	EXPECT_TRUE(MountPolicy::IsUnderAnyRoot(fs::canonical(root), {root}));
}

TEST_F(MountPolicyTest, PathOutsideRoot)
{
	const auto root    = CreateDir("allowed");
	const auto outside = CreateDir("forbidden");
	EXPECT_FALSE(MountPolicy::IsUnderAnyRoot(fs::canonical(outside), {root}));
}

TEST_F(MountPolicyTest, PathUnderSecondRoot)
{
	const auto root1 = CreateDir("root1");
	const auto root2 = CreateDir("root2");
	const auto sub   = CreateDir("root2/game");
	EXPECT_TRUE(MountPolicy::IsUnderAnyRoot(fs::canonical(sub), {root1, root2}));
}

TEST_F(MountPolicyTest, EmptyRootsRejectsEverything)
{
	const auto dir = CreateDir("anything");
	EXPECT_FALSE(MountPolicy::IsUnderAnyRoot(fs::canonical(dir), {}));
}

// -- ValidateDiskImageStructure --

TEST_F(MountPolicyTest, FatImagePasses)
{
	const auto img = CreateFatImage("test.img");
	EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(img));
}

TEST_F(MountPolicyTest, IsoImagePasses)
{
	const auto img = CreateIsoImage("test.iso");
	EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(img));
}

// ada-deu0: the CD layer reads a raw track under an .iso name; so does the
// policy, by the same volume descriptor probes.
TEST_F(MountPolicyTest, RawIsoTracksPass)
{
	namespace Cd   = CdImageFixtures;
	const auto iso = Cd::ReadAll(Cd::IsoNames / "joliet.iso");
	for (const auto layout :
	     {Cd::Layout::Mode1Raw, Cd::Layout::Mode2Raw, Cd::Layout::Mode2Xa}) {
		const auto path = tmp_dir / "raw.iso";
		Cd::WriteBytes(path, Cd::Wrap(iso, layout));
		EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(path))
		        << "layout " << static_cast<int>(layout);
	}
}

TEST_F(MountPolicyTest, RawSizedImageWithoutVolumeDescriptorRejects)
{
	namespace Cd    = CdImageFixtures;
	const auto path = tmp_dir / "blank.iso";
	Cd::WriteBytes(path, std::vector<uint8_t>(40 * Cd::Raw, 0));
	EXPECT_FALSE(MountPolicy::ValidateDiskImageStructure(path));
}

TEST_F(MountPolicyTest, CueSheetPasses)
{
	const auto cue = CreateCueSheet("test.cue");
	EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(cue));
}

// The CD layer takes a cue sheet by its name in any case; so does the policy.
TEST_F(MountPolicyTest, ACueSheetPassesInAnyCase)
{
	EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(
	        CreateCueSheet("Game.Cue")));
	EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(
	        CreateCueSheet("game.cUE")));
}

TEST_F(MountPolicyTest, FloppyImagePasses)
{
	const auto img = CreateFloppyImage("floppy.img");
	EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(img));
}

TEST_F(MountPolicyTest, EarlyPcFloppySizesPass)
{
	// Pre-DOS-2.0 formats: 160K SS8, 180K SS9, 320K DS8. Self-booting
	// game disks of that era carry no FAT boot signature, so only the
	// size check can admit them (found via Wizardry I 1984 master disk).
	EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(
	        CreateFloppyImage("ss8.img", 163840)));
	EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(
	        CreateFloppyImage("ss9.img", 184320)));
	EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(
	        CreateFloppyImage("ds8.img", 327680)));
}

TEST_F(MountPolicyTest, OddSizeUnsignedImageRejects)
{
	// A size just off the known table with no boot signature must
	// still be rejected - the size gate must not become a wildcard.
	EXPECT_FALSE(MountPolicy::ValidateDiskImageStructure(
	        CreateFloppyImage("odd.img", 327681)));
}

TEST_F(MountPolicyTest, GeometryTableFloppySizesPass)
{
	// The size gate accepts every size the BIOS geometry table can
	// mount, including the 10-sector booters (200K/400K) and the
	// XDF/DMF formats - signature-less booter disks exist in all of
	// them (aug-55a2, table sync with disk_geometry_list).
	constexpr std::array<std::uintmax_t, 14> sizes = {163840,
	                                                  184320,
	                                                  204800,
	                                                  327680,
	                                                  368640,
	                                                  409600,
	                                                  737280,
	                                                  1228800,
	                                                  1474560,
	                                                  1556480,
	                                                  1720320,
	                                                  1761280,
	                                                  1884160,
	                                                  2949120};
	for (const auto size : sizes) {
		EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(
		        CreateFloppyImage("geom.img", size)))
		        << "size " << size << " refused";
	}
}

TEST_F(MountPolicyTest, RandomFileRejectsAsImage)
{
	const auto junk = CreateFile("junk.dat", "this is not a disk image");
	EXPECT_FALSE(MountPolicy::ValidateDiskImageStructure(junk));
}

TEST_F(MountPolicyTest, EmptyFileRejectsAsImage)
{
	const auto empty = CreateFile("empty.img");
	EXPECT_FALSE(MountPolicy::ValidateDiskImageStructure(empty));
}

TEST_F(MountPolicyTest, CueWithoutFileLine)
{
	const auto bad_cue = CreateFile("bad.cue",
	                                "REM this is not a valid cue\n"
	                                "TRACK 01 AUDIO\n");
	EXPECT_FALSE(MountPolicy::ValidateDiskImageStructure(bad_cue));
}

// -- ValidateDirectoryMount --

TEST_F(MountPolicyTest, DirMountUnderConfAnchor)
{
	const auto anchor   = CreateDir("game_conf");
	const auto game_dir = CreateDir("game_conf/data");

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        game_dir, anchor, {}, DirMountPolicy::WhitelistEnforced);

	EXPECT_TRUE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::None);
}

TEST_F(MountPolicyTest, DirMountOutsideWhitelist)
{
	const auto anchor  = CreateDir("game_conf");
	const auto outside = CreateDir("somewhere_else");

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        outside, anchor, {}, DirMountPolicy::WhitelistEnforced);

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::OutsideWhitelist);
}

TEST_F(MountPolicyTest, DirMountUnderAllowedBase)
{
	const auto anchor   = CreateDir("game_conf");
	const auto base     = CreateDir("games_root");
	const auto game_dir = CreateDir("games_root/doom");

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        game_dir, anchor, {base}, DirMountPolicy::WhitelistEnforced);

	EXPECT_TRUE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::None);
}

TEST_F(MountPolicyTest, DirMountOwnerTrustedSkipsWhitelist)
{
	const auto anchor   = CreateDir("game_conf");
	const auto anywhere = CreateDir("random_place");

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        anywhere, anchor, {}, DirMountPolicy::OwnerTrusted);

	EXPECT_TRUE(verdict.allowed);
}

#if !defined(WIN32)
TEST_F(MountPolicyTest, DirMountSystemPathRejectedEvenOwnerTrusted)
{
	// A system directory that is not itself a symlink: on macOS /etc
	// points into /private, and the symlink check runs first
	const auto verdict =
	        MountPolicy::ValidateDirectoryMount(fs::path(kPlainSystemDir),
	                                            fs::path(kPlainSystemDir),
	                                            {},
	                                            DirMountPolicy::OwnerTrusted);

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SystemPath);
}
#endif

TEST_F(MountPolicyTest, DirMountNonexistentPath)
{
	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        tmp_dir / "nope", tmp_dir, {}, DirMountPolicy::WhitelistEnforced);

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::DoesNotResolve);
}

TEST_F(MountPolicyTest, DirMountRefusesRegularFile)
{
	const auto anchor = CreateDir("confdir");
	const auto file   = CreateFile("confdir/notadir.txt", "x");

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        file, anchor, {}, DirMountPolicy::WhitelistEnforced);

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotADirectory);
}

TEST_F(MountPolicyTest, DirMountRefusesRegularFileEvenOwnerTrusted)
{
	// A type error is not a trust question; the check runs before the
	// OwnerTrusted early-return by design.
	const auto anchor = CreateDir("confdir");
	const auto file   = CreateFile("confdir/notadir.txt", "x");

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        file, anchor, {}, DirMountPolicy::OwnerTrusted);

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotADirectory);
}

TEST_F(MountPolicyTest, DirMountThroughSymlink)
{
	if (!SymlinksAvailable()) {
		GTEST_SKIP() << "symlink creation not permitted on this host";
	}
	const auto real = CreateDir("real_game");
	const auto link = CreateSymlink(real, "link_game");

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        link, tmp_dir, {}, DirMountPolicy::WhitelistEnforced);

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SymlinkComponent);
}

TEST_F(MountPolicyTest, DirMountTraversalOutOfAnchor)
{
	const auto anchor    = CreateDir("anchor");
	const auto outside   = CreateDir("outside");
	const auto traversal = anchor / ".." / "outside";

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        traversal, anchor, {}, DirMountPolicy::WhitelistEnforced);

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::OutsideWhitelist);
}

TEST_F(MountPolicyTest, BundledDrivesRootAllowedAsBase)
{
	// Simulates the InitPolicyConfig fix: the bundled drives/ root is
	// added to allowed_bases, so drives/y (or any letter) passes the
	// whitelist, while a directory outside it is still denied.
	const auto anchor   = CreateDir("conf");
	const auto drives   = CreateDir("drives");
	const auto drives_y = CreateDir("drives/y");
	const auto outside  = CreateDir("hostile");

	const std::vector<fs::path> bases = {fs::canonical(drives)};

	const auto allowed = MountPolicy::ValidateDirectoryMount(
	        drives_y, anchor, bases, DirMountPolicy::WhitelistEnforced);
	EXPECT_TRUE(allowed.allowed);
	EXPECT_EQ(allowed.reason, DenyReason::None);

	const auto denied = MountPolicy::ValidateDirectoryMount(
	        outside, anchor, bases, DirMountPolicy::WhitelistEnforced);
	EXPECT_FALSE(denied.allowed);
	EXPECT_EQ(denied.reason, DenyReason::OutsideWhitelist);
}

#if !defined(WIN32)
TEST_F(MountPolicyTest, BundledDrivesBaseDoesNotOpenSystemPaths)
{
	// Even with drives/ in allowed_bases, /etc is still blocked by
	// IsUnderSystemPath which runs before the whitelist check.
	const auto anchor = CreateDir("conf");
	const auto drives = CreateDir("drives");

	const std::vector<fs::path> bases = {fs::canonical(drives)};

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        fs::path(kPlainSystemDir), anchor, bases, DirMountPolicy::WhitelistEnforced);
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SystemPath);
}
#endif

// -- ValidateImagePath --

TEST_F(MountPolicyTest, ImagePathValidFat)
{
	const auto img = CreateFatImage("disk.img");

	const auto verdict = MountPolicy::ValidateImagePath(img,
	                                                    MountOrigin::GuestCommand,
	                                                    {});

	EXPECT_TRUE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::None);
}

TEST_F(MountPolicyTest, ImagePathValidIso)
{
	const auto img = CreateIsoImage("game.iso");

	const auto verdict = MountPolicy::ValidateImagePath(img,
	                                                    MountOrigin::GuestCommand,
	                                                    {});

	EXPECT_TRUE(verdict.allowed);
}

TEST_F(MountPolicyTest, ImagePathJunkFile)
{
	const auto junk = CreateFile("notadisk.dat", "definitely not a disk image");

	const auto verdict = MountPolicy::ValidateImagePath(junk,
	                                                    MountOrigin::GuestCommand,
	                                                    {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotADiskImage);
}

TEST_F(MountPolicyTest, ImagePathNonexistent)
{
	const auto verdict = MountPolicy::ValidateImagePath(tmp_dir / "missing.iso",
	                                                    MountOrigin::GuestCommand,
	                                                    {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::DoesNotResolve);
}

TEST_F(MountPolicyTest, ImagePathDirectory)
{
	const auto dir = CreateDir("not_a_file");

	const auto verdict = MountPolicy::ValidateImagePath(dir,
	                                                    MountOrigin::GuestCommand,
	                                                    {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotRegularFile);
}

TEST_F(MountPolicyTest, ImagePathSymlink)
{
	if (!SymlinksAvailable()) {
		GTEST_SKIP() << "symlink creation not permitted on this host";
	}
	const auto real = CreateFatImage("real.img");
	const auto link = CreateSymlink(real, "link.img");

	const auto verdict = MountPolicy::ValidateImagePath(link,
	                                                    MountOrigin::GuestCommand,
	                                                    {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SymlinkComponent);
}

// Characterisation, not TDD: is_regular_file already refuses every
// non-regular type; these pin that invariant per type (aug-slxw).
#if !defined(WIN32)
TEST_F(MountPolicyTest, ImagePathRefusesFifo)
{
	const auto fifo = tmp_dir / "pipe.img";
	ASSERT_EQ(mkfifo(fifo.c_str(), 0600), 0);

	const auto verdict =
	        MountPolicy::ValidateImagePath(fifo, MountOrigin::Api, {}, {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotRegularFile);
}

TEST_F(MountPolicyTest, ImagePathRefusesUnixSocket)
{
	const auto sock_path = tmp_dir / "sock.img";
	const int fd         = socket(AF_UNIX, SOCK_STREAM, 0);
	ASSERT_GE(fd, 0);

	auto addr           = sockaddr_un{};
	addr.sun_family     = AF_UNIX;
	const auto path_str = sock_path.string();
	ASSERT_LT(path_str.size(), sizeof(addr.sun_path));
	std::strncpy(addr.sun_path, path_str.c_str(), sizeof(addr.sun_path) - 1);
	ASSERT_EQ(bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)), 0);
	close(fd);

	const auto verdict = MountPolicy::ValidateImagePath(sock_path,
	                                                    MountOrigin::Api,
	                                                    {},
	                                                    {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotRegularFile);
}

TEST_F(MountPolicyTest, ImagePathRefusesCharacterDevice)
{
	if (!fs::exists("/dev/zero")) {
		GTEST_SKIP() << "/dev/zero not available";
	}
	const auto verdict = MountPolicy::ValidateImagePath(fs::path("/dev/zero"),
	                                                    MountOrigin::Api,
	                                                    {},
	                                                    {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotRegularFile);
}

TEST_F(MountPolicyTest, ImagePathRefusesSymlinkToCharacterDevice)
{
	// The aug-cbly finding as a unit test: the type check catches this
	// before the symlink check ever runs, and must keep doing so.
	if (!fs::exists("/dev/zero") || !SymlinksAvailable()) {
		GTEST_SKIP() << "/dev/zero or symlinks not available";
	}
	const auto link = CreateSymlink(fs::path("/dev/zero"), "zero.img");

	const auto verdict =
	        MountPolicy::ValidateImagePath(link, MountOrigin::Api, {}, {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotRegularFile);
}
#endif

#if !defined(WIN32)
TEST_F(MountPolicyTest, ImagePathUnderSystemDir)
{
	// /etc/passwd, not /etc/hostname: FreeBSD has no /etc/hostname
	if (!fs::is_regular_file("/etc/passwd") ||
	    MountPolicy::HasSymlinkComponent("/etc/passwd")) {
		GTEST_SKIP() << "/etc/passwd missing or reached through a symlink";
	}
	const auto verdict = MountPolicy::ValidateImagePath(
	        fs::path("/etc/passwd"), MountOrigin::GuestCommand, {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SystemPath);
}
#endif

#if defined(__APPLE__)
TEST_F(MountPolicyTest, MacosPasswdUnderPrivateEtcIsASystemPath)
{
	// The symlink-free spelling: /etc/passwd is refused for the symlink
	// component, /private/etc/passwd has to be refused as a system path
	if (!fs::is_regular_file("/private/etc/passwd")) {
		GTEST_SKIP() << "/private/etc/passwd missing";
	}
	const auto verdict = MountPolicy::ValidateImagePath(
	        fs::path("/private/etc/passwd"), MountOrigin::GuestCommand, {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SystemPath);
}
#endif

#if defined(__FreeBSD__)
TEST_F(MountPolicyTest, FreebsdRuntimeLinkerIsASystemPath)
{
	if (!fs::is_regular_file("/libexec/ld-elf.so.1")) {
		GTEST_SKIP() << "/libexec/ld-elf.so.1 missing";
	}
	const auto verdict = MountPolicy::ValidateImagePath(
	        fs::path("/libexec/ld-elf.so.1"), MountOrigin::GuestCommand, {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SystemPath);
}
#endif

TEST_F(MountPolicyTest, ImagePathVerdictCarriesCanonicalTarget)
{
	// Characterisation for aug-fuay: callers mount verdict.resolved,
	// so it must be the canonical form of what was validated.
	const auto root      = CreateDir("real_images");
	const auto img       = CreateFatImage("real_images/disk.img");
	const auto traversal = root / ".." / "real_images" / "disk.img";

	const auto verdict = MountPolicy::ValidateImagePath(traversal,
	                                                    MountOrigin::Api,
	                                                    {fs::canonical(root)},
	                                                    {});

	ASSERT_TRUE(verdict.allowed);
	EXPECT_EQ(verdict.resolved, fs::canonical(img));
}

TEST_F(MountPolicyTest, ImagePathApiOutsideAllowedRoots)
{
	const auto allowed   = CreateDir("allowed_images");
	const auto elsewhere = CreateFatImage("elsewhere/disk.img");

	const auto verdict = MountPolicy::ValidateImagePath(elsewhere,
	                                                    MountOrigin::Api,
	                                                    {allowed});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::OutsideImageRoots);
}

TEST_F(MountPolicyTest, ImagePathApiUnderAllowedRoot)
{
	const auto allowed = CreateDir("allowed_images");
	const auto img     = CreateFatImage("allowed_images/disk.img");

	const auto verdict = MountPolicy::ValidateImagePath(img,
	                                                    MountOrigin::Api,
	                                                    {allowed});

	EXPECT_TRUE(verdict.allowed);
}

TEST_F(MountPolicyTest, ImagePathGuestCommandIgnoresRootsWithoutInjection)
{
	// Human at the keyboard, nothing able to type on their behalf: the
	// whitelist protects against an injector that cannot exist here.
	MountPolicy::SetInjectionPossible(false);

	const auto allowed   = CreateDir("allowed_images");
	const auto elsewhere = CreateFatImage("elsewhere/disk.img");

	const auto verdict = MountPolicy::ValidateImagePath(elsewhere,
	                                                    MountOrigin::GuestCommand,
	                                                    {allowed});

	EXPECT_TRUE(verdict.allowed);
}

// -- Conf anchor for API image mounts (aug-fnq2) --
//
// A directory under the conf anchor is already mountable. An image file
// sitting in that same directory was not, so a recipe that swaps disks
// over REST failed on any machine whose primary config did not happen to
// list the path. The anchor now counts as a root here too.

TEST_F(MountPolicyTest, ImagePathApiUnderConfAnchor)
{
	const auto anchor = CreateDir("confdir");
	const auto img    = CreateFatImage("confdir/disk2.img");

	const auto verdict = MountPolicy::ValidateImagePath(img,
	                                                    MountOrigin::Api,
	                                                    {},
	                                                    anchor);

	EXPECT_TRUE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::None);
}

TEST_F(MountPolicyTest, ImagePathApiOutsideConfAnchorAndRoots)
{
	const auto anchor    = CreateDir("confdir");
	const auto elsewhere = CreateFatImage("elsewhere/disk.img");

	const auto verdict = MountPolicy::ValidateImagePath(elsewhere,
	                                                    MountOrigin::Api,
	                                                    {},
	                                                    anchor);

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::OutsideImageRoots);
}

TEST_F(MountPolicyTest, ImagePathApiNoAnchorNoRootsBlocks)
{
	const auto img = CreateFatImage("somewhere/disk.img");

	const auto verdict =
	        MountPolicy::ValidateImagePath(img, MountOrigin::Api, {}, {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::OutsideImageRoots);
}

TEST_F(MountPolicyTest, ImagePathApiAnchorAndRootsAreAdditive)
{
	const auto anchor = CreateDir("confdir");
	const auto extra  = CreateDir("extra_images");
	const auto img    = CreateFatImage("extra_images/disk.img");

	const auto verdict = MountPolicy::ValidateImagePath(img,
	                                                    MountOrigin::Api,
	                                                    {extra},
	                                                    anchor);

	EXPECT_TRUE(verdict.allowed);
}

TEST_F(MountPolicyTest, ImagePathGuestCommandUnaffectedByAnchorWithoutInjection)
{
	MountPolicy::SetInjectionPossible(false);

	const auto anchor    = CreateDir("confdir");
	const auto elsewhere = CreateFatImage("elsewhere/disk.img");

	const auto verdict = MountPolicy::ValidateImagePath(
	        elsewhere, MountOrigin::GuestCommand, {}, anchor);

	EXPECT_TRUE(verdict.allowed);
}

// -- Guest commands under an injector (aug-32ok, aug-onxm) --
//
// MOUNT and BOOT typed into the guest shell were trusted unconditionally,
// so anything that could type - the input API, an autoexec line, a Lua
// script - reached any image on the host, read-write. Trust now follows
// whether an injector exists, and the policy decides that, not the caller.

TEST_F(MountPolicyTest, ImagePathGuestCommandDeniedOutsideRootsWhenInjectionPossible)
{
	MountPolicy::SetInjectionPossible(true);

	const auto allowed   = CreateDir("allowed_images");
	const auto elsewhere = CreateFatImage("elsewhere/disk.img");

	const auto verdict = MountPolicy::ValidateImagePath(elsewhere,
	                                                    MountOrigin::GuestCommand,
	                                                    {allowed});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::OutsideImageRoots);
}

TEST_F(MountPolicyTest, ImagePathGuestCommandUnderAllowedRootWhenInjectionPossible)
{
	MountPolicy::SetInjectionPossible(true);

	const auto allowed = CreateDir("allowed_images");
	const auto img     = CreateFatImage("allowed_images/disk.img");

	const auto verdict = MountPolicy::ValidateImagePath(img,
	                                                    MountOrigin::GuestCommand,
	                                                    {allowed});

	EXPECT_TRUE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::None);
}

TEST_F(MountPolicyTest, ImagePathGuestCommandUnderConfAnchorWhenInjectionPossible)
{
	MountPolicy::SetInjectionPossible(true);

	const auto anchor = CreateDir("confdir");
	const auto img    = CreateFatImage("confdir/disk2.img");

	const auto verdict = MountPolicy::ValidateImagePath(
	        img, MountOrigin::GuestCommand, {}, anchor);

	EXPECT_TRUE(verdict.allowed);
}

TEST_F(MountPolicyTest, ImagePathGuestCommandNoRootsNoAnchorDeniedWhenInjectionPossible)
{
	// The inversion that makes this shape right: a future call site that
	// forgets to pass roots is refused, where the old code trusted it.
	MountPolicy::SetInjectionPossible(true);

	const auto img = CreateFatImage("somewhere/disk.img");

	const auto verdict = MountPolicy::ValidateImagePath(
	        img, MountOrigin::GuestCommand, {}, {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::OutsideImageRoots);
}

TEST_F(MountPolicyTest, ImagePathApiEnforcesWithoutInjection)
{
	// The API is an injector by definition; its enforcement never
	// depends on the flag.
	MountPolicy::SetInjectionPossible(false);

	const auto img = CreateFatImage("somewhere/disk.img");

	const auto verdict =
	        MountPolicy::ValidateImagePath(img, MountOrigin::Api, {}, {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::OutsideImageRoots);
}

TEST_F(MountPolicyTest, InjectionNotPossibleByDefault)
{
	EXPECT_FALSE(MountPolicy::IsInjectionPossible());
}

#if !defined(WIN32)
TEST_F(MountPolicyTest, ImagePathApiAnchorDoesNotUnblockSystemPath)
{
	// The anchor widens the whitelist. It must not reach past the
	// system-path denylist, which is checked first.
	if (!fs::is_regular_file("/etc/passwd") ||
	    MountPolicy::HasSymlinkComponent("/etc/passwd")) {
		GTEST_SKIP() << "/etc/passwd missing or reached through a symlink";
	}
	const auto verdict = MountPolicy::ValidateImagePath(
	        fs::path("/etc/passwd"), MountOrigin::Api, {}, fs::path("/etc"));

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SystemPath);
}
#endif

// -- Attack scenarios --

TEST_F(MountPolicyTest, HardlinkToPasswdCaughtByStructuralValidation)
{
	// A hardlink to /etc/passwd would pass symlink checks but fail
	// structural validation because /etc/passwd is not a disk image.
	// We simulate this with a non-image regular file.
	const auto fake = CreateFile("hardlink_target.img",
	                             "root:x:0:0:root:/root:/bin/bash\n");

	const auto verdict = MountPolicy::ValidateImagePath(fake,
	                                                    MountOrigin::GuestCommand,
	                                                    {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotADiskImage);
}

TEST_F(MountPolicyTest, SymlinkToEtcShadowViaDirectory)
{
	// Attacker creates a symlink disguised as a game directory
	// pointing to /etc
	if (!fs::exists("/etc")) {
		GTEST_SKIP() << "/etc not available";
	}
	if (!SymlinksAvailable()) {
		GTEST_SKIP() << "symlink creation not permitted on this host";
	}
	const auto link = CreateSymlink(fs::path("/etc"), "innocent_game");

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        link, tmp_dir, {}, DirMountPolicy::WhitelistEnforced);

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SymlinkComponent);
}

TEST_F(MountPolicyTest, TraversalEscapeFromConfAnchor)
{
	// Malicious conf tries to mount ../../etc from within the
	// anchor directory
	const auto anchor         = CreateDir("confined");
	const auto malicious_path = anchor / ".." / ".." / "etc";

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        malicious_path, anchor, {}, DirMountPolicy::WhitelistEnforced);

	// Either DoesNotResolve (if /etc doesn't canonicalize to
	// something under our roots) or SystemPath or OutsideWhitelist.
	// Any of these is correct rejection.
	EXPECT_FALSE(verdict.allowed);
}

// -- Lock --

TEST(MountPolicyLock, InitiallyUnlocked)
{
	// Lock is a global one-way latch. If a prior test already locked
	// it, this test is not meaningful - but we cannot unlatch.
	// In a fresh run it starts unlocked.
	if (MountPolicy::IsLocked()) {
		GTEST_SKIP() << "Lock already set by a prior test";
	}
	EXPECT_FALSE(MountPolicy::IsLocked());
}

TEST(MountPolicyLock, LockIsOneWay)
{
	MountPolicy::Lock();
	EXPECT_TRUE(MountPolicy::IsLocked());

	// Locking again doesn't crash or toggle
	MountPolicy::Lock();
	EXPECT_TRUE(MountPolicy::IsLocked());
}

// -- Config parsing --

TEST_F(MountPolicyTest, ParseValidConfig)
{
	const auto dir1 = CreateDir("games");
	const auto dir2 = CreateDir("images");

	const auto cfg = CreateFile("test.conf",
	                            "[webserver]\n"
	                            "mount_allowed_bases = " +
	                                    dir1.string() + ";" + dir2.string() +
	                                    "\n"
	                                    "mount_allowed_image_roots = " +
	                                    dir1.string() + "\n");

	const auto paths = MountPolicy::ParsePolicyConfig(cfg);
	EXPECT_EQ(paths.allowed_bases.size(), 2u);
	EXPECT_EQ(paths.allowed_image_roots.size(), 1u);
}

TEST_F(MountPolicyTest, ParseIgnoresOtherSections)
{
	const auto dir = CreateDir("games");

	const auto cfg = CreateFile("test.conf",
	                            "[dosbox]\n"
	                            "mount_allowed_bases = " +
	                                    dir.string() + "\n");

	const auto paths = MountPolicy::ParsePolicyConfig(cfg);
	EXPECT_TRUE(paths.allowed_bases.empty());
}

TEST_F(MountPolicyTest, ParseCapAtFive)
{
	auto list = std::string();
	for (const auto* name : {"a", "b", "c", "d", "e", "f"}) {
		const auto dir = CreateDir(name);
		if (!list.empty()) {
			list += ";";
		}
		list += dir.string();
	}

	const auto cfg = CreateFile("test.conf",
	                            "[webserver]\n"
	                            "mount_allowed_bases = " +
	                                    list +
	                                    "\n"
	                                    "mount_allowed_image_roots = " +
	                                    list + "\n");

	const auto paths = MountPolicy::ParsePolicyConfig(cfg);
	EXPECT_EQ(paths.allowed_bases.size(), 5u);
	EXPECT_EQ(paths.allowed_image_roots.size(), 5u);
	// The first five survive in order; only the sixth is dropped
	EXPECT_EQ(paths.allowed_bases.front(), fs::canonical(tmp_dir / "a"));
	EXPECT_EQ(paths.allowed_bases.back(), fs::canonical(tmp_dir / "e"));
}

TEST_F(MountPolicyTest, ParseNonexistentPathDropped)
{
	const auto cfg = CreateFile("test.conf",
	                            "[webserver]\n"
	                            "mount_allowed_bases = "
	                            "/nonexistent/path/xyz123\n");

	const auto paths = MountPolicy::ParsePolicyConfig(cfg);
	EXPECT_TRUE(paths.allowed_bases.empty());
}

TEST_F(MountPolicyTest, ParseEmptyFileGivesEmpty)
{
	const auto cfg = CreateFile("empty.conf");

	const auto paths = MountPolicy::ParsePolicyConfig(cfg);
	EXPECT_TRUE(paths.allowed_bases.empty());
	EXPECT_TRUE(paths.allowed_image_roots.empty());
}

TEST_F(MountPolicyTest, ParseMissingFileGivesEmpty)
{
	const auto paths = MountPolicy::ParsePolicyConfig(tmp_dir /
	                                                  "does_not_exist.conf");
	EXPECT_TRUE(paths.allowed_bases.empty());
	EXPECT_TRUE(paths.allowed_image_roots.empty());
}

TEST_F(MountPolicyTest, ParseIgnoresComments)
{
	const auto dir = CreateDir("games");

	const auto cfg = CreateFile("test.conf",
	                            "[webserver]\n"
	                            "# mount_allowed_bases = " +
	                                    dir.string() + "\n");

	const auto paths = MountPolicy::ParsePolicyConfig(cfg);
	EXPECT_TRUE(paths.allowed_bases.empty());
}

TEST_F(MountPolicyTest, ParseEnvExpansion)
{
	// $HOME is always set on Linux
	const auto home = std::string(std::getenv("HOME"));
	if (home.empty()) {
		GTEST_SKIP() << "HOME not set";
	}

	// Use a path that actually exists under HOME
	const auto cfg = CreateFile("test.conf",
	                            "[webserver]\n"
	                            "mount_allowed_bases = $HOME\n");

	const auto paths = MountPolicy::ParsePolicyConfig(cfg);
	ASSERT_EQ(paths.allowed_bases.size(), 1u);
	EXPECT_EQ(paths.allowed_bases[0], fs::canonical(home));
}

// -- Review fixes: additional coverage --

TEST_F(MountPolicyTest, ApiEmptyRootsDeniesAll)
{
	const auto img = CreateFatImage("any_image.img");

	const auto verdict = MountPolicy::ValidateImagePath(img, MountOrigin::Api, {});

	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::OutsideImageRoots);
}

TEST_F(MountPolicyTest, CueCommentNotMatchedAsFile)
{
	// REM line containing FILE should not trigger a false positive
	const auto bad_cue = CreateFile("comment.cue",
	                                "REM this FILE is just a comment\n"
	                                "TRACK 01 AUDIO\n");
	EXPECT_FALSE(MountPolicy::ValidateDiskImageStructure(bad_cue));
}

TEST_F(MountPolicyTest, CueWithIndentedFileDirective)
{
	const auto cue = CreateFile("indented.cue",
	                            "  FILE \"game.bin\" BINARY\n"
	                            "    TRACK 01 MODE1/2352\n"
	                            "      INDEX 01 00:00:00\n");
	EXPECT_TRUE(MountPolicy::ValidateDiskImageStructure(cue));
}

// -- Windows-specific tests --

#if defined(WIN32)

TEST(MountPolicyWindows, CaseInsensitiveSystemPathMatch)
{
	// On Windows, C:\Windows and c:\windows must both be blocked.
	// This test uses the actual system paths, so it only runs on Windows.
	const auto lower = std::filesystem::path("c:\\windows\\system32");
	const auto upper = std::filesystem::path("C:\\Windows\\System32");

	// Both casings should be recognized as system paths (assuming
	// the system drive has a Windows directory).
	if (std::filesystem::exists(lower)) {
		EXPECT_TRUE(MountPolicy::IsUnderSystemPath(lower));
		EXPECT_TRUE(MountPolicy::IsUnderSystemPath(upper));
	} else {
		GTEST_SKIP() << "C:\\Windows not found on this system";
	}
}

TEST(MountPolicyWindows, HostsFileDirectoryBlocked)
{
	// A mounted drivers\etc means a rewritable hosts file (DNS
	// redirection). Covered by the SYSTEMROOT prefix block; this
	// pins it so a SystemPaths() change cannot silently drop it.
	const auto etc = std::filesystem::path("C:\\Windows\\System32\\drivers\\etc");

	if (!std::filesystem::exists(etc)) {
		GTEST_SKIP() << "drivers\\etc not found on this system";
	}
	EXPECT_TRUE(MountPolicy::IsUnderSystemPath(etc));

	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        etc,
	        std::filesystem::temp_directory_path(),
	        {},
	        DirMountPolicy::WhitelistEnforced);
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SystemPath);
}

TEST(MountPolicyWindows, CaseInsensitiveRootMatch)
{
	const auto root = std::filesystem::path("C:\\AllowedRoot");
	const auto file_match = std::filesystem::path("c:\\allowedroot\\game.img");
	const auto file_nomatch = std::filesystem::path("C:\\OtherRoot\\game.img");

	const std::vector<std::filesystem::path> roots = {root};

	EXPECT_TRUE(MountPolicy::IsUnderAnyRoot(file_match, roots));
	EXPECT_FALSE(MountPolicy::IsUnderAnyRoot(file_nomatch, roots));
}

TEST(MountPolicyWindows, DeviceNamespacePathRejected)
{
	// Device namespace paths must never reach the filesystem layer.
	EXPECT_TRUE(MountPolicy::IsDeviceNamespacePath("\\\\.\\PhysicalDrive0"));
	EXPECT_TRUE(MountPolicy::IsDeviceNamespacePath("\\\\?\\C:\\file.img"));
	EXPECT_FALSE(MountPolicy::IsDeviceNamespacePath("C:\\normal\\path"));
	EXPECT_FALSE(MountPolicy::IsDeviceNamespacePath("\\\\server\\share"));
}

#endif // WIN32

// -- ValidateArchivePath --

std::filesystem::path BuiltArchive(const std::filesystem::path& dir,
                                   const std::string& name,
                                   const ArchiveFixtures::Kind kind)
{
	const auto path = dir / name;
	auto error      = std::string();
	EXPECT_TRUE(ArchiveFixtures::WriteArchive(path,
	                                          kind,
	                                          {
	                                                  {"game/", "", true},
	                                                  {"game/doom.exe", "xx"}
        },
	                                          nullptr,
	                                          &error))
	        << error;
	return path;
}

TEST_F(MountPolicyTest, ArchivePathZipIsAllowedWithItsSniff)
{
	const auto zip = BuiltArchive(tmp_dir,
	                              "game.zip",
	                              ArchiveFixtures::Kind::ZipStored);
	const auto v   = MountPolicy::ValidateArchivePath(
                zip, MountOrigin::GuestCommand, {}, {}, false);
	EXPECT_TRUE(v.verdict.allowed);
	EXPECT_EQ(v.verdict.reason, DenyReason::None);
	EXPECT_EQ(v.verdict.resolved, std::filesystem::canonical(zip));
	EXPECT_EQ(v.sniff.kind, ArchiveMount::HeadKind::Zip);
	ASSERT_TRUE(v.sniff.access);
	EXPECT_EQ(*v.sniff.access, ArchiveMount::Access::PerMember);
}

TEST_F(MountPolicyTest, ArchivePathIsoPassesUnderItsOwnNameOnly)
{
	// N2: an ISO host is judged by its sector 16; D12's rule that the
	// name and the bytes agree holds for it as for every archive.
	const auto iso   = ArchiveFixtures::MinimalIso();
	const auto bytes = std::vector<uint8_t>(iso.begin(), iso.end());
	ArchiveFixtures::WriteBytes(tmp_dir / "disc.iso", bytes);
	ArchiveFixtures::WriteBytes(tmp_dir / "isobytes.zip", bytes);
	const auto as_iso = MountPolicy::ValidateArchivePath(
	        tmp_dir / "disc.iso", MountOrigin::GuestCommand, {}, {}, false);
	EXPECT_TRUE(as_iso.verdict.allowed)
	        << MountPolicy::DenyReasonText(as_iso.verdict.reason);
	EXPECT_EQ(as_iso.sniff.kind, ArchiveMount::HeadKind::Iso9660);
	const auto as_zip = MountPolicy::ValidateArchivePath(
	        tmp_dir / "isobytes.zip", MountOrigin::GuestCommand, {}, {}, false);
	EXPECT_FALSE(as_zip.verdict.allowed);
	EXPECT_EQ(as_zip.verdict.reason, DenyReason::NotAnArchive);
}

// The archive the user named on the command line is theirs to mount, with
// the webserver on too; its neighbours stay under the whitelist.
TEST_F(MountPolicyTest, TheCommandLinesArchiveIsAnAllowedRoot)
{
	const auto zip   = BuiltArchive(tmp_dir, "game.zip", ArchiveFixtures::Kind::ZipStored);
	const auto other = BuiltArchive(tmp_dir, "other.zip", ArchiveFixtures::Kind::ZipStored);
	init_config_dir();
	MountPolicy::InitPolicyConfig({}, zip);

	const auto named = MountPolicy::ValidateArchivePath(
	        zip, MountOrigin::Api, MountPolicy::AllowedImageRoots(), {}, false);
	EXPECT_TRUE(named.verdict.allowed)
	        << MountPolicy::DenyReasonText(named.verdict.reason);
	const auto neighbour = MountPolicy::ValidateArchivePath(
	        other, MountOrigin::Api, MountPolicy::AllowedImageRoots(), {}, false);
	EXPECT_FALSE(neighbour.verdict.allowed);
	MountPolicy::InitPolicyConfig({});
}

TEST_F(MountPolicyTest, ArchivePathJunkIsNotAnArchive)
{
	const auto junk = tmp_dir / "notes.zip";
	{
		std::ofstream out(junk, std::ios::binary);
		out << std::string(600, 'a');
	}
	const auto v = MountPolicy::ValidateArchivePath(
	        junk, MountOrigin::GuestCommand, {}, {}, false);
	EXPECT_FALSE(v.verdict.allowed);
	EXPECT_EQ(v.verdict.reason, DenyReason::NotAnArchive);
	EXPECT_EQ(v.sniff.kind, ArchiveMount::HeadKind::Unknown);
}

TEST_F(MountPolicyTest, ArchivePathSequentialIsRefusedUnlessAllowed)
{
	const auto tgz     = BuiltArchive(tmp_dir,
                                      "game.tar.gz",
                                      ArchiveFixtures::Kind::TarGz);
	const auto refused = MountPolicy::ValidateArchivePath(
	        tgz, MountOrigin::GuestCommand, {}, {}, false);
	EXPECT_FALSE(refused.verdict.allowed);
	EXPECT_EQ(refused.verdict.reason, DenyReason::ArchiveSequential);
	EXPECT_EQ(refused.sniff.kind, ArchiveMount::HeadKind::Gzip);
	const auto allowed = MountPolicy::ValidateArchivePath(
	        tgz, MountOrigin::GuestCommand, {}, {}, true);
	EXPECT_TRUE(allowed.verdict.allowed);
}

// Plan 4b: one compressed image is one pass for one member, so the
// sequential refusal does not apply when the name and the head agree.
TEST_F(MountPolicyTest, ArchivePathSequentialPassesForACompressedImage)
{
	const auto image = tmp_dir / "disk1.img.xz";
	ASSERT_TRUE(ArchiveFixtures::WriteCompressed(image,
	                                             ArchiveFixtures::Filter::Xz,
	                                             std::string(4096, 'd')));
	const auto img = MountPolicy::ValidateArchivePath(
	        image, MountOrigin::GuestCommand, {}, {}, false);
	EXPECT_TRUE(img.verdict.allowed);
	EXPECT_EQ(img.sniff.kind, ArchiveMount::HeadKind::Xz);

	const auto isz = tmp_dir / "cd.isz";
	ASSERT_TRUE(ArchiveFixtures::WriteIsz(isz,
	                                      ArchiveFixtures::MinimalIso(),
	                                      ArchiveFixtures::IszChunk::Zlib));
	const auto cd = MountPolicy::ValidateArchivePath(
	        isz, MountOrigin::GuestCommand, {}, {}, false);
	EXPECT_TRUE(cd.verdict.allowed);
	EXPECT_EQ(cd.sniff.kind, ArchiveMount::HeadKind::Isz);

	const auto txz = BuiltArchive(tmp_dir,
	                              "game.tar.xz",
	                              ArchiveFixtures::Kind::TarXz);
	EXPECT_EQ(MountPolicy::ValidateArchivePath(
	                  txz, MountOrigin::GuestCommand, {}, {}, false)
	                  .verdict.reason,
	          DenyReason::ArchiveSequential);
	// A tar.gz renamed to an xz image name: the head is not what the name
	// says.
	const auto tgz      = BuiltArchive(tmp_dir,
                                      "set.tar.gz",
                                      ArchiveFixtures::Kind::TarGz);
	const auto disguise = tmp_dir / "set.img.xz";
	std::filesystem::copy_file(tgz, disguise);
	EXPECT_EQ(MountPolicy::ValidateArchivePath(
	                  disguise, MountOrigin::GuestCommand, {}, {}, false)
	                  .verdict.reason,
	          DenyReason::ArchiveSequential);
}

TEST_F(MountPolicyTest, ArchivePathRunsTheHostStepsBeforeTheSniff)
{
	const auto zip = BuiltArchive(tmp_dir,
	                              "game.zip",
	                              ArchiveFixtures::Kind::ZipStored);
	// Outside the whitelist for the API origin, although a fine zip.
	const auto api = MountPolicy::ValidateArchivePath(
	        zip, MountOrigin::Api, {tmp_dir / "elsewhere"}, {}, false);
	EXPECT_FALSE(api.verdict.allowed);
	EXPECT_EQ(api.verdict.reason, DenyReason::OutsideImageRoots);
	// Under a whitelisted root it passes.
	const auto api_ok = MountPolicy::ValidateArchivePath(
	        zip, MountOrigin::Api, {tmp_dir}, {}, false);
	EXPECT_TRUE(api_ok.verdict.allowed);
	// Missing.
	const auto missing = MountPolicy::ValidateArchivePath(
	        tmp_dir / "nope.zip", MountOrigin::GuestCommand, {}, {}, false);
	EXPECT_EQ(missing.verdict.reason, DenyReason::DoesNotResolve);
	// A directory.
	const auto dir = MountPolicy::ValidateArchivePath(
	        tmp_dir, MountOrigin::GuestCommand, {}, {}, false);
	EXPECT_EQ(dir.verdict.reason, DenyReason::NotRegularFile);
#if !defined(WIN32)
	// A link to a junk file is refused as a link, not as junk: the
	// host steps run first.
	std::filesystem::create_symlink(tmp_dir / "notes.zip", tmp_dir / "link.zip");
	{
		std::ofstream out(tmp_dir / "notes.zip", std::ios::binary);
		out << "junk";
	}
	const auto link = MountPolicy::ValidateArchivePath(
	        tmp_dir / "link.zip", MountOrigin::GuestCommand, {}, {}, false);
	EXPECT_EQ(link.verdict.reason, DenyReason::SymlinkComponent);
#endif
}

TEST_F(MountPolicyTest, ArchivePathFiresTheVerdictHook)
{
	const auto zip = BuiltArchive(tmp_dir,
	                              "game.zip",
	                              ArchiveFixtures::Kind::ZipStored);
	static std::vector<std::pair<std::filesystem::path, MountVerdict>> seen = {};
	seen.clear();
	MountPolicy::verdict_hook = [](const std::filesystem::path& raw,
	                               const MountVerdict& verdict) {
		seen.emplace_back(raw, verdict);
	};
	MountPolicy::ValidateArchivePath(zip, MountOrigin::GuestCommand, {}, {}, false);
	MountPolicy::verdict_hook = nullptr;
	ASSERT_EQ(seen.size(), 1u);
	EXPECT_EQ(seen[0].first, zip);
	EXPECT_TRUE(seen[0].second.allowed);
}

TEST(MountPolicyArchive, AnUnsupportedMethodHasAMessageOfItsOwn)
{
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::ArchiveUnsupported),
	             "PROGRAM_MOUNT_ARCHIVE_UNSUPPORTED");
}

TEST(MountPolicyArchiveErrors, EveryIndexErrorHasAReasonAndAText)
{
	using ArchiveMount::Error;
	const std::pair<Error, DenyReason> table[] = {
	        {            Error::None,                    DenyReason::None},
	        {      Error::OpenFailed,          DenyReason::ArchiveCorrupt},
	        {    Error::NotAnArchive,            DenyReason::NotAnArchive},
	        {        Error::TooLarge,         DenyReason::ArchiveTooLarge},
	        {  Error::TooManyEntries,         DenyReason::ArchiveTooLarge},
	        {       Error::Encrypted,        DenyReason::ArchiveEncrypted},
	        {     Error::MultiVolume,      DenyReason::ArchiveMultiVolume},
	        {Error::SolidUnsupported, DenyReason::ArchiveSolidUnsupported},
	        {   Error::EntryRejected,    DenyReason::ArchiveEntryRejected},
	        {         Error::Corrupt,          DenyReason::ArchiveCorrupt},
	        {         Error::Changed,          DenyReason::ArchiveChanged},
	        {     Error::Unsupported,      DenyReason::ArchiveUnsupported},
	        {        Error::NotFound,          DenyReason::ArchiveCorrupt},
	        {    Error::HelperFailed,     DenyReason::ArchiveHelperFailed},
	        {         Error::Timeout,     DenyReason::ArchiveHelperFailed},
	};
	for (const auto& [error, reason] : table) {
		EXPECT_EQ(MountPolicy::DenyReasonForArchiveError(error), reason)
		        << ArchiveMount::ErrorText(error);
		if (reason != DenyReason::None) {
			EXPECT_STRNE(MountPolicy::DenyReasonText(reason), "");
			EXPECT_STRNE(MountPolicy::DenyMessageId(reason), "");
		}
	}
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::ArchiveSequential),
	             "PROGRAM_MOUNT_ARCHIVE_SEQUENTIAL");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::CacheUnavailable),
	             "PROGRAM_MOUNT_ARCHIVE_CACHE");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::SidecarUnavailable),
	             "PROGRAM_MOUNT_ARCHIVE_SIDECAR");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::ArchiveRootNotFound),
	             "PROGRAM_MOUNT_ARCHIVE_ROOT");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::NotAnArchive),
	             "PROGRAM_MOUNT_ERROR_2");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::ArchiveCorrupt),
	             "PROGRAM_MOUNT_ARCHIVE_REFUSED");
}

TEST(MountPolicyArchiveErrors, MemberRefusalsUseTheArchiveRefusedMessage)
{
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::ArchiveMemberNotFound),
	             "PROGRAM_MOUNT_ARCHIVE_REFUSED");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::ArchiveCueRejected),
	             "PROGRAM_MOUNT_ARCHIVE_REFUSED");
	EXPECT_STREQ(MountPolicy::DenyReasonText(DenyReason::ArchiveMemberNotFound),
	             "no such member in the archive");
	EXPECT_STREQ(MountPolicy::DenyReasonText(DenyReason::ArchiveCueRejected),
	             "the cue sheet cannot be served from the archive");
}

TEST(MountPolicyArchiveErrors, ASecondArchiveUsesTheArchiveRefusedMessage)
{
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::ArchiveOnePerDrive),
	             "PROGRAM_MOUNT_ARCHIVE_REFUSED");
	EXPECT_STREQ(MountPolicy::DenyReasonText(DenyReason::ArchiveOnePerDrive),
	             "an archive drive takes one archive");
}

} // namespace

// A folder that exists must never be reported as missing (Vivalinux, 2026-09-06).
TEST(MountPolicyMessages, EveryDenyReasonHasDistinctText)
{
	const std::array reasons   = {DenyReason::DoesNotResolve,
	                              DenyReason::NotRegularFile,
	                              DenyReason::SymlinkComponent,
	                              DenyReason::SystemPath,
	                              DenyReason::OutsideWhitelist,
	                              DenyReason::OutsideImageRoots,
	                              DenyReason::NotADiskImage,
	                              DenyReason::NotADirectory,
	                              DenyReason::ReservedDeviceName};
	std::set<std::string> seen = {};
	for (const auto reason : reasons) {
		const std::string text = MountPolicy::DenyReasonText(reason);
		EXPECT_FALSE(text.empty());
		EXPECT_TRUE(seen.insert(text).second) << text;
	}
	EXPECT_STREQ(MountPolicy::DenyReasonText(DenyReason::None), "");
}

TEST(MountPolicyMessages, ExistenceReasonsKeepTheirPlainMessages)
{
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::DoesNotResolve),
	             "PROGRAM_MOUNT_ERROR_1");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::NotADirectory),
	             "PROGRAM_MOUNT_ERROR_2");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::NotADiskImage),
	             "PROGRAM_MOUNT_ERROR_2");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::NotRegularFile),
	             "PROGRAM_MOUNT_ERROR_2");
}

TEST(MountPolicyMessages, PolicyReasonsGetTheRefusedMessage)
{
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::OutsideWhitelist),
	             "PROGRAM_MOUNT_POLICY_REFUSED");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::OutsideImageRoots),
	             "PROGRAM_MOUNT_POLICY_REFUSED_FILE");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::SystemPath),
	             "PROGRAM_MOUNT_POLICY_SYSTEM");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::ReservedDeviceName),
	             "PROGRAM_MOUNT_POLICY_SYSTEM");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::SymlinkComponent),
	             "PROGRAM_MOUNT_POLICY_SYMLINK");
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::None), "");
}

// -- The engine's own folders (ada-fl3c) --

TEST_F(MountPolicyTest, AnAnchorAtInOrAboveAnEngineFolderOpensNothing)
{
	const auto engine = fs::canonical(CreateDir("home/.config/dosbox-automation"));
	const auto inside = fs::canonical(
	        CreateDir("home/.config/dosbox-automation/webserver"));
	const auto games = fs::canonical(CreateDir("games"));
	const std::vector<fs::path> engine_folders = {engine};

	EXPECT_TRUE(MountPolicy::AnchorFor(engine, engine_folders).empty());
	EXPECT_TRUE(MountPolicy::AnchorFor(inside, engine_folders).empty());
	EXPECT_TRUE(MountPolicy::AnchorFor(fs::canonical(tmp_dir / "home"), engine_folders)
	                    .empty());
	EXPECT_EQ(MountPolicy::AnchorFor(games, engine_folders), games);
}

// A game folder may hold its own saves or cache folder; the drive hides it.
TEST_F(MountPolicyTest, AnArchiveFolderBelowTheConfFolderLeavesItsAnchor)
{
	const auto game  = fs::canonical(CreateDir("game"));
	const auto saves = fs::canonical(CreateDir("game/saves"));
	const auto sub   = fs::canonical(CreateDir("game/saves/sub"));
	const std::vector<fs::path> engine_folders = {saves};
	const std::vector<fs::path> archive        = {saves};

	EXPECT_EQ(MountPolicy::AnchorFor(game, engine_folders, {}, archive), game);
	EXPECT_TRUE(MountPolicy::AnchorFor(saves, engine_folders, {}, archive).empty());
	EXPECT_TRUE(MountPolicy::AnchorFor(sub, engine_folders, {}, archive).empty());
}

TEST_F(MountPolicyTest, OnlyArchiveFoldersBelowTheConfFolderAreLeftOut)
{
	const auto home = fs::canonical(CreateDir("home"));
	const auto config = fs::canonical(CreateDir("home/.config/dosbox-automation"));
	const auto data = fs::canonical(
	        CreateDir("home/.local/share/dosbox-automation"));
	const auto saves  = fs::canonical(CreateDir("home/saves"));
	const auto inside = fs::canonical(
	        CreateDir("home/.local/share/dosbox-automation/x"));
	const std::vector<fs::path> engine_folders = {config, data, saves};
	const std::vector<fs::path> archive        = {saves};

	EXPECT_TRUE(MountPolicy::AnchorFor(home, engine_folders, {}, archive).empty());
	EXPECT_TRUE(MountPolicy::AnchorFor(fs::canonical(tmp_dir / "home/.config"),
	                                   engine_folders,
	                                   {},
	                                   archive)
	                    .empty());
	EXPECT_TRUE(MountPolicy::AnchorFor(inside, engine_folders, {}, archive).empty());
}

TEST_F(MountPolicyTest, APortableProgramFolderAnchorsOnlyBelowItself)
{
	const auto program = fs::canonical(CreateDir("portable"));
	const auto games   = fs::canonical(CreateDir("portable/games"));

	EXPECT_TRUE(MountPolicy::AnchorFor(program, {}, program).empty());
	EXPECT_TRUE(MountPolicy::AnchorFor(fs::canonical(tmp_dir), {}, program).empty());
	EXPECT_EQ(MountPolicy::AnchorFor(games, {}, program), games);
}

TEST_F(MountPolicyTest, TheEnginesOwnDrivesFolderOpensInsideTheDataFolder)
{
	const auto data   = get_data_dir();
	const auto drives = data / "drives";
	fs::create_directories(drives / "y");
	fs::create_directories(data / "saves");
	MountPolicy::SetDrivesRootOverride(drives);
	MountPolicy::InitPolicyConfig({});

	const auto inside = MountPolicy::ValidateDirectoryMount(
	        drives / "y",
	        {},
	        MountPolicy::AllowedBases(),
	        DirMountPolicy::WhitelistEnforced);
	EXPECT_TRUE(inside.allowed) << MountPolicy::DenyReasonText(inside.reason);
	const auto beside = MountPolicy::ValidateDirectoryMount(
	        data / "saves",
	        {},
	        MountPolicy::AllowedBases(),
	        DirMountPolicy::WhitelistEnforced);
	EXPECT_EQ(beside.reason, DenyReason::EngineFolder);

	MountPolicy::SetDrivesRootOverride({});
	MountPolicy::InitPolicyConfig({});
	fs::remove_all(drives);
	fs::remove_all(data / "saves");
}

TEST_F(MountPolicyTest, EngineFoldersAreTheConfigDataAndCacheFolders)
{
	const auto folders = MountPolicy::EngineFolders();
	for (const auto& folder :
	     {get_config_dir(), get_data_dir(), get_cache_dir()}) {
		const auto expected = fs::weakly_canonical(folder);
		EXPECT_NE(std::find(folders.begin(), folders.end(), expected),
		          folders.end())
		        << expected;
	}
}

TEST_F(MountPolicyTest, TheWhitelistNeverOpensAnEngineFolder)
{
	const auto base = fs::canonical(TestHome::Root());
	for (const auto& folder :
	     {get_config_dir(), get_data_dir(), get_cache_dir()}) {
		const auto below = folder / "below";
		fs::create_directories(below);
		for (const auto& target : {folder, below}) {
			const auto verdict = MountPolicy::ValidateDirectoryMount(
			        target, {}, {base}, DirMountPolicy::WhitelistEnforced);
			EXPECT_FALSE(verdict.allowed) << target;
			EXPECT_EQ(verdict.reason, DenyReason::EngineFolder) << target;
		}
		fs::remove_all(below);
	}
}

// archive_cache_path and archive_sidecar_path can move the cache and the saves
// out of the engine folders; MOUNT hands the effective ones over at start.
TEST_F(MountPolicyTest, ArchiveFoldersHandedOverAreEngineFolders)
{
	const auto base  = fs::canonical(TestHome::Root());
	const auto games = base / "games";
	const auto cache = games / "cache";
	const auto saves = games / "saves";
	for (const auto& folder : {cache / "below", saves / "below"}) {
		fs::create_directories(folder);
	}
	MountPolicy::SetArchiveFolders({cache, saves});
	for (const auto& target : {cache, cache / "below", saves, saves / "below"}) {
		const auto verdict = MountPolicy::ValidateDirectoryMount(
		        target, {}, {base}, DirMountPolicy::WhitelistEnforced);
		EXPECT_FALSE(verdict.allowed) << target;
		EXPECT_EQ(verdict.reason, DenyReason::EngineFolder) << target;
	}
	const auto above = MountPolicy::ValidateDirectoryMount(
	        games, {}, {base}, DirMountPolicy::WhitelistEnforced);
	EXPECT_TRUE(above.allowed);

	const auto copy = cache / "probe.img";
	fs::copy_file(CreateFatImage("probe.img"),
	              copy,
	              fs::copy_options::overwrite_existing);
	const auto image = MountPolicy::ValidateImagePath(copy,
	                                                  MountOrigin::Api,
	                                                  {base},
	                                                  {});
	EXPECT_FALSE(image.allowed);
	EXPECT_EQ(image.reason, DenyReason::EngineFolder);

	MountPolicy::SetArchiveFolders({});
	const auto folders = MountPolicy::EngineFolders();
	EXPECT_EQ(std::find(folders.begin(), folders.end(), cache), folders.end());
	fs::remove_all(games);
}

TEST_F(MountPolicyTest, TheOwnerAtTheKeyboardStillReachesTheConfigFolder)
{
	const auto verdict = MountPolicy::ValidateDirectoryMount(
	        get_config_dir(), {}, {}, DirMountPolicy::OwnerTrusted);
	EXPECT_TRUE(verdict.allowed);
}

TEST_F(MountPolicyTest, AnImageInAnEngineFolderIsRefusedOverTheApi)
{
	const auto cache = get_cache_dir();
	fs::create_directories(cache);
	const auto img  = CreateFatImage("probe.img");
	const auto copy = cache / "probe.img";
	fs::copy_file(img, copy, fs::copy_options::overwrite_existing);

	const auto verdict = MountPolicy::ValidateImagePath(
	        copy, MountOrigin::Api, {fs::canonical(TestHome::Root())}, {});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::EngineFolder);
	fs::remove(copy);
}

TEST(MountPolicyMessages, AnEngineFolderGetsTheSystemFolderMessage)
{
	EXPECT_STREQ(MountPolicy::DenyMessageId(DenyReason::EngineFolder),
	             "PROGRAM_MOUNT_POLICY_SYSTEM");
	EXPECT_STRNE(MountPolicy::DenyReasonText(DenyReason::EngineFolder), "");
}

// MAKEIMG's target: a file that may not exist yet.

TEST_F(MountPolicyTest, ANewFileIsJudgedByItsFolder)
{
	const auto folder  = fs::canonical(CreateDir("images"));
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        folder / "new.img", MountOrigin::GuestCommand, {}, {});
	EXPECT_TRUE(verdict.allowed);
	EXPECT_EQ(verdict.resolved, folder / "new.img");
	EXPECT_FALSE(fs::exists(folder / "new.img"));
}

TEST_F(MountPolicyTest, ANewFileReplacesADiskImage)
{
	const auto file    = fs::canonical(CreateFatImage("images/old.img"));
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        file, MountOrigin::GuestCommand, {}, {});
	EXPECT_TRUE(verdict.allowed);
	EXPECT_EQ(verdict.resolved, file);
}

TEST_F(MountPolicyTest, ANewFileReplacesNoFileThatIsNoDiskImage)
{
	const auto file    = fs::canonical(CreateFile("images/game.zip", "PK"));
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        file, MountOrigin::GuestCommand, {}, {});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotADiskImage);
}

// The package is a root of its own file, and an ISO passes as a disk image.
TEST_F(MountPolicyTest, TheStartPackageIsNoNewFile)
{
	const auto iso = fs::canonical(CreateIsoImage("game/game.iso"));
	MountPolicy::InitPolicyConfig({}, iso);
	MountPolicy::SetInjectionPossible(true);
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        iso, MountOrigin::GuestCommand, MountPolicy::AllowedImageRoots(), {});
	MountPolicy::InitPolicyConfig({});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::StartPackage);
}

TEST_F(MountPolicyTest, ANewFileInAMissingFolderDoesNotResolve)
{
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        tmp_dir / "nosuch" / "new.img", MountOrigin::GuestCommand, {}, {});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::DoesNotResolve);
}

TEST_F(MountPolicyTest, ANewFileOverAFolderIsRefused)
{
	const auto folder  = CreateDir("images/sub.img");
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        folder, MountOrigin::GuestCommand, {}, {});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotRegularFile);
}

TEST_F(MountPolicyTest, ANewFileInAnEngineFolderIsRefusedToTheOwnerToo)
{
	for (const auto& folder : MountPolicy::EngineClosedFolders()) {
		if (!TestHome::Contains(folder)) {
			continue;
		}
		fs::create_directories(folder);
		const auto verdict = MountPolicy::ValidateNewFilePath(
		        folder / "new.img", MountOrigin::GuestCommand, {}, {});
		EXPECT_FALSE(verdict.allowed) << folder;
		EXPECT_EQ(verdict.reason, DenyReason::EngineFolder) << folder;
	}
}

TEST_F(MountPolicyTest, ThePrimaryConfigIsNoNewFile)
{
	init_config_dir();
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        get_primary_config_path(), MountOrigin::GuestCommand, {}, {});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::EngineFolder);
}

TEST_F(MountPolicyTest, TheEngineExecutableIsNoNewFile)
{
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        get_executable_file(), MountOrigin::GuestCommand, {}, {});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::EngineFolder);
}

TEST_F(MountPolicyTest, ANewFileOutsideTheImageRootsIsRefusedWhileInjectionIsPossible)
{
	const auto folder = fs::canonical(CreateDir("images"));
	MountPolicy::SetInjectionPossible(true);
	const auto outside = MountPolicy::ValidateNewFilePath(
	        folder / "new.img", MountOrigin::GuestCommand, {}, {});
	EXPECT_FALSE(outside.allowed);
	EXPECT_EQ(outside.reason, DenyReason::OutsideImageRoots);
	const auto root = MountPolicy::ValidateNewFilePath(
	        folder / "new.img", MountOrigin::GuestCommand, {folder}, {});
	EXPECT_TRUE(root.allowed);
	const auto anchor = MountPolicy::ValidateNewFilePath(
	        folder / "new.img", MountOrigin::GuestCommand, {}, folder);
	EXPECT_TRUE(anchor.allowed);
}

TEST_F(MountPolicyTest, ANewFileOutsideTheImageRootsIsRefusedOverTheApi)
{
	const auto folder = fs::canonical(CreateDir("images"));
	const auto verdict = MountPolicy::ValidateNewFilePath(folder / "new.img",
	                                                      MountOrigin::Api,
	                                                      {},
	                                                      {});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::OutsideImageRoots);
}

#if !defined(WIN32)
TEST_F(MountPolicyTest, ANewFileBelowASystemPathIsRefused)
{
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        "/etc/new.img", MountOrigin::GuestCommand, {}, {});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SystemPath);
}

TEST_F(MountPolicyTest, ANewFileOverAFifoIsRefused)
{
	const auto fifo = fs::canonical(CreateDir("images")) / "pipe.img";
	ASSERT_EQ(mkfifo(fifo.c_str(), 0600), 0);
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        fifo, MountOrigin::GuestCommand, {}, {});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::NotRegularFile);
}
#endif

TEST_F(MountPolicyTest, ANewFileThroughALinkedFolderIsRefused)
{
	if (!SymlinksAvailable()) {
		GTEST_SKIP() << "no symlink privilege";
	}
	const auto real    = CreateDir("real");
	const auto link    = CreateSymlink(real, "link");
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        link / "new.img", MountOrigin::GuestCommand, {}, {});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SymlinkComponent);
}

// fopen "wb+" writes through a link to wherever it points.
TEST_F(MountPolicyTest, ANewFileThatIsALinkIsRefused)
{
	if (!SymlinksAvailable()) {
		GTEST_SKIP() << "no symlink privilege";
	}
	const auto target = CreateFile("elsewhere/keep.txt", "keep");
	CreateDir("images");
	const auto link    = CreateSymlink(target, "images/new.img");
	const auto verdict = MountPolicy::ValidateNewFilePath(
	        link, MountOrigin::GuestCommand, {}, {});
	EXPECT_FALSE(verdict.allowed);
	EXPECT_EQ(verdict.reason, DenyReason::SymlinkComponent);

	const auto dangling         = CreateSymlink(tmp_dir / "nowhere.txt",
                                            "images/gone.img");
	const auto dangling_verdict = MountPolicy::ValidateNewFilePath(
	        dangling, MountOrigin::GuestCommand, {}, {});
	EXPECT_FALSE(dangling_verdict.allowed);
	EXPECT_EQ(dangling_verdict.reason, DenyReason::SymlinkComponent);
}
