// SPDX-FileCopyrightText:  2020-2026 The DOSBox Staging Team
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 dosbox-automation contributors

#include "dos/dos.h"
#include "dos/dos_system.h"
#include "misc/cross.h"
#include "misc/support.h"
#include "utils/fs_utils.h"

#include "test_temp_dir.h"

#include <gtest/gtest.h>

#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>

namespace {

TEST(PathExists, DirExists)
{
	EXPECT_TRUE(path_exists("tests"));
}

TEST(PathExists, FileExists)
{
	EXPECT_TRUE(path_exists("tests/fs_utils_tests.cpp"));
}

TEST(PathExists, MissingPath)
{
	EXPECT_FALSE(path_exists("foobar"));
}

TEST(PathExists, ExistingPathAsString)
{
	const std::string path = "tests/fs_utils_tests.cpp";
	EXPECT_TRUE(path_exists(path));
}

TEST(PathExists, MissingPathAsString)
{
	const std::string path = "barbaz";
	EXPECT_FALSE(path_exists("foobar"));
}

TEST(PathConversion, SimpleTest)
{
	constexpr auto expected_result = "tests/files/paths/empty.txt";
	constexpr auto input = "tests\\files\\PATHS\\EMPTY.TXT";
	ASSERT_TRUE(path_exists(expected_result));
	EXPECT_TRUE(path_exists(to_native_path(input)));
#if !defined(WIN32)
#if defined(MACOSX)
    // macOS file systems are case-insensitive but case-preserving
    EXPECT_NE(expected_result, to_native_path(input));
#else
	EXPECT_EQ(expected_result, to_native_path(input));
#endif // MACOSX
#endif // WIN32
}

TEST(PathConversion, MissingFile)
{
	constexpr auto nonexistent_file = "tests/files/paths/missing.txt";
	ASSERT_FALSE(path_exists(nonexistent_file));
	EXPECT_FALSE(path_exists(to_native_path(nonexistent_file)));
}

constexpr char TEST_DIR[] = "tests/files/no_path";

struct CreateDirTest : public testing::Test {
	~CreateDirTest() override {
		if (path_exists(TEST_DIR)) {
			std::error_code ec = {};
			std_fs::remove(TEST_DIR, ec);
		}
	}
};

TEST(SimplifyPath, Nominal)
{
	const std_fs::path original = "tests/files/paths";
	const auto simplified       = simplify_path(original);
	EXPECT_EQ(original, simplified);
}

TEST(SimplifyPath, CanBeSimplifiedEasy)
{
	const std_fs::path original = "tests/files/paths/../../";
	const auto simplified       = simplify_path(original);
	EXPECT_TRUE(simplified.string().length() < original.string().length());
}

TEST(SimplifyPath, CanBeSimplifiedComplex)
{
	const std_fs::path original = "./tests123/../valid/tests456///1/..//2/../3/../..";
	const std_fs::path expected = "valid/";
	EXPECT_EQ(simplify_path(original), expected);
}

TEST_F(CreateDirTest, CreateDirWithoutFail)
{
	ASSERT_FALSE(path_exists(TEST_DIR));
	EXPECT_EQ(create_dir_if_not_exist(TEST_DIR), true);
	EXPECT_TRUE(path_exists(TEST_DIR));
	EXPECT_EQ(create_dir_if_not_exist(TEST_DIR), true);
}

TEST_F(CreateDirTest, FailDueToFileExisting)
{
	constexpr char path[] = "tests/files/paths/empty.txt";
	ASSERT_TRUE(path_exists(path));
	EXPECT_EQ(create_dir_if_not_exist(path), false);
}

#if defined(WIN32)
// Regression: open_native_file lacked FILE_FLAG_BACKUP_SEMANTICS,
// so opening a directory handle failed and FindNext returned wrong
// timestamps (00/06/1980 0:00a) for all directories.
TEST(NativeFile, OpenDirectoryForTimestamp)
{
	const auto handle = open_native_file("tests/files/paths", false);
	ASSERT_NE(handle, InvalidNativeFileHandle);

	const auto date_time = get_dos_file_time(handle);
	EXPECT_TRUE(date_time.date != 1 || date_time.time != 1);

	close_native_file(handle);
}

TEST(HostPathToUtf16, AHostNameInUtf8KeepsItsCharacters)
{
	wchar_t out[MAX_PATH] = {};
	ASSERT_TRUE(host_path_to_utf16("C:\\f\xC3\xBCr\\B.TXT", out));
	EXPECT_EQ(std::wstring(out), L"C:\\f\u00FCr\\B.TXT");
}

TEST(HostPathToUtf16, ANameDosMadeUpIsReadInCodePage437)
{
	wchar_t out[MAX_PATH] = {};
	ASSERT_TRUE(host_path_to_utf16("C:\\\x8E.TXT", out));
	EXPECT_EQ(std::wstring(out), L"C:\\\u00C4.TXT");
}

TEST(HostPathToUtf16, APathLongerThanTheBufferIsRefused)
{
	wchar_t out[8] = {};
	EXPECT_FALSE(host_path_to_utf16("C:\\f\xC3\xBCr\\LONGNAME.TXT", out));
	EXPECT_FALSE(host_path_to_utf16("C:\\\x8E\x8E\x8E\x8E\x8E\x8E\x8E\x8E", out));
}

// A mount base from the host in UTF-8, a name below it made up by DOS.
TEST(HostPathToUtf16, AMixedPathIsReadOneComponentAtATime)
{
	wchar_t out[MAX_PATH] = {};
	EXPECT_TRUE(host_path_to_utf16("C:\\f\xC3\xBCr\\\x8E.TXT", out));
	EXPECT_EQ(std::wstring(out), L"C:\\f\u00FCr\\\u00C4.TXT");
	EXPECT_TRUE(host_path_to_utf16("C:/f\xC3\xBCr/\x8E/f\xC3\xBCr", out));
	EXPECT_EQ(std::wstring(out), L"C:/f\u00FCr/\u00C4/f\u00FCr");
}

TEST(HostPathToUtf16, APathThatFillsTheBufferExactlyFits)
{
	wchar_t out[8] = {};
	EXPECT_TRUE(host_path_to_utf16("C:\\A.TX", out));
	EXPECT_EQ(std::wstring(out), L"C:\\A.TX");
	EXPECT_TRUE(host_path_to_utf16("C:\\\x8E.TX", out));
	EXPECT_EQ(std::wstring(out), L"C:\\\u00C4.TX");
	EXPECT_FALSE(host_path_to_utf16("C:\\AB.TXT", out));
	EXPECT_FALSE(host_path_to_utf16("C:\\\x8E" "B.TX", out));
}
#endif // WIN32

TEST(GetFileNameFromPath, SuccessWithPath)
{
	const std_fs::path input   = std_fs::path("foo") / std_fs::path("bar.txt");
	const std::string expected = "bar.txt";
	EXPECT_EQ(get_file_name_from_path(input), expected);
}

TEST(GetFileNameFromPath, SuccessWithoutPath)
{
	const std_fs::path input   = "foobar.txt";
	const std::string expected = "foobar.txt";
	EXPECT_EQ(get_file_name_from_path(input), expected);
}

TEST(GetFileNameFromPath, FailDueToEmptyPath)
{
	const std_fs::path input   = {};
	const std::string expected = {};
	EXPECT_EQ(get_file_name_from_path(input), expected);
}

// The host file layer takes engine text, UTF-8 (ada-f4ta).
class LocalDriveLayerTest : public ::testing::Test {
protected:
	void SetUp() override
	{
		dir = TestTempDir::MakeUnique("drive_layer_");
		ASSERT_FALSE(dir.empty());
		base = (dir / "").string();
	}
	void TearDown() override
	{
		std::error_code ec = {};
		std_fs::remove_all(dir, ec);
	}
	std::string At(const std::string& utf8_name) const
	{
		return base + utf8_name;
	}
	static bool Write(const std::string& path, const char* text)
	{
		FILE* file = local_drive_fopen(path, "wb");
		if (!file) {
			return false;
		}
		const auto ok = fputs(text, file) >= 0;
		return fclose(file) == 0 && ok;
	}
	int EntriesInDir() const
	{
		int count = 0;
		for ([[maybe_unused]] const auto& entry : std_fs::directory_iterator(dir)) {
			++count;
		}
		return count;
	}
	bool OnlyFilesInDir() const
	{
		for (const auto& entry : std_fs::directory_iterator(dir)) {
			if (!entry.is_regular_file()) {
				return false;
			}
		}
		return true;
	}

	std_fs::path dir = {};
	std::string base = {};
};

TEST_F(LocalDriveLayerTest, StatReadsAFileByItsUtf8Name)
{
	std::ofstream(dir / std_fs::path(u8"für.txt"), std::ios::binary) << "abc";
	const auto status = local_drive_stat(At("f\xC3\xBCr.txt"));
	ASSERT_TRUE(status);
	EXPECT_EQ(status->size_bytes, 3);
	EXPECT_EQ(status->mode & S_IFDIR, 0u);
	EXPECT_GT(status->mtime, 0);
}

TEST_F(LocalDriveLayerTest, StatSeesADirectory)
{
	std_fs::create_directory(dir / std_fs::path(u8"DÄR"));
	const auto status = local_drive_stat(At("D\xC3\x84R"));
	ASSERT_TRUE(status);
	EXPECT_NE(status->mode & S_IFDIR, 0u);

	for (const auto separator : {'/', CROSS_FILESPLIT}) {
		const auto with_separator = local_drive_stat(At("D\xC3\x84R") + separator);
		ASSERT_TRUE(with_separator) << separator;
		EXPECT_NE(with_separator->mode & S_IFDIR, 0u);
	}
	const auto root = local_drive_stat(dir.root_path().string());
	ASSERT_TRUE(root) << dir.root_path().string();
	EXPECT_NE(root->mode & S_IFDIR, 0u);
}

TEST_F(LocalDriveLayerTest, AMissingNameIsNothing)
{
	EXPECT_FALSE(local_drive_stat(At("none.txt")));
	EXPECT_EQ(local_drive_fopen(At("none.txt"), "rb"), nullptr);
}

TEST_F(LocalDriveLayerTest, FopenWritesAUtf8NameAsOneFile)
{
	ASSERT_TRUE(Write(At("\xE2\x82\xAC und \xC2\xA5.txt"), "x"));
	EXPECT_TRUE(std_fs::is_regular_file(dir / std_fs::path(u8"€ und ¥.txt")));
	EXPECT_EQ(EntriesInDir(), 1);
}

// A path that stops at a NUL would reach the file before it.
TEST_F(LocalDriveLayerTest, APathHoldingANulIsRefused)
{
	ASSERT_TRUE(Write(At("plain.txt"), "x"));
	const auto with_nul = At("plain.txt") + std::string(1, '\0') + "../x";
	EXPECT_FALSE(local_drive_stat(with_nul));
	EXPECT_EQ(local_drive_fopen(with_nul, "rb"), nullptr);
	EXPECT_FALSE(local_drive_fs_path(with_nul));
}

// Fullwidth slashes and the yen sign become a backslash under Windows' best
// fit in the narrow calls (DEVCORE, WorstFit, 2025-01-09).
TEST_F(LocalDriveLayerTest, LookalikeSlashesStayInsideTheirName)
{
	ASSERT_TRUE(Write(At("a\xEF\xBC\x8F" "b.txt"), "1"));
	ASSERT_TRUE(Write(At("c\xEF\xBC\xBC" "d.txt"), "2"));
	ASSERT_TRUE(Write(At("e\xC2\xA5" "f.txt"), "3"));
	ASSERT_TRUE(Write(At("g\xE2\x82\xA9" "h.txt"), "4"));
	EXPECT_EQ(EntriesInDir(), 4);
	EXPECT_TRUE(OnlyFilesInDir());
}

TEST_F(LocalDriveLayerTest, AnOverlongSlashStaysInsideItsName)
{
	ASSERT_TRUE(Write(At("a\xC0\xAF" "b.txt"), "x"));
	EXPECT_EQ(EntriesInDir(), 1);
	EXPECT_TRUE(OnlyFilesInDir());
	EXPECT_FALSE(std_fs::exists(dir / "a"));
	EXPECT_FALSE(std_fs::exists(dir / "b.txt"));
}

TEST_F(LocalDriveLayerTest, AModeOutsideAsciiIsRefused)
{
	EXPECT_EQ(local_drive_fopen(At("x.txt"), "w\xC3\xBC"), nullptr);
	EXPECT_FALSE(std_fs::exists(dir / "x.txt"));
}



#if !defined(WIN32)
// The DOS attribute store on POSIX hosts: xattr on Linux and macOS,
// extattr on FreeBSD (ada-425p). Hidden has no host-permission fallback,
// so it proves the store itself.
TEST(LocalDriveAttributes, HiddenRoundTripsThroughTheHostStore)
{
	const auto dir = TestTempDir::MakeUnique("fs_attr_");
	ASSERT_FALSE(dir.empty());
	const auto file = (dir / "a.txt").string();
	std::ofstream(file) << "a";
	FatAttributeFlags hidden = {};
	hidden.hidden            = true;
	EXPECT_EQ(local_drive_set_attributes(file.c_str(), hidden), DOSERR_NONE);
	FatAttributeFlags back = {};
	EXPECT_EQ(local_drive_get_attributes(file.c_str(), back), DOSERR_NONE);
	EXPECT_TRUE(back.hidden);
	EXPECT_FALSE(back.read_only);
	FatAttributeFlags ro = {};
	ro.read_only         = true;
	EXPECT_EQ(local_drive_set_attributes(file.c_str(), ro), DOSERR_NONE);
	EXPECT_EQ(local_drive_get_attributes(file.c_str(), back), DOSERR_NONE);
	EXPECT_TRUE(back.read_only);
	EXPECT_FALSE(back.hidden);
	std::error_code ec = {};
	std::filesystem::permissions(file, std::filesystem::perms::owner_write,
	                             std::filesystem::perm_options::add, ec);
	std::filesystem::remove_all(dir, ec);
}
#endif

} // namespace
