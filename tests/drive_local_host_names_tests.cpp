// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
// Host names outside ASCII on a local drive (ada-qx4k). On Windows the host
// spells them in UTF-8 and DOS makes up its own in code page 437; both must
// reach the right file.

#include "dos/drives.h"

#include "dos/dos.h"
#include "dosbox_test_fixture.h"
#include "test_temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

constexpr int DriveC = 2;

class LocalHostNamesTest : public DOSBoxTestFixture {
protected:
	void SetUp() override
	{
		DOSBoxTestFixture::SetUp();
		root = TestTempDir::MakeUnique("host_names_");
		ASSERT_FALSE(root.empty());
		root = fs::canonical(root);
		Write(root / fs::path(u8"f\u00FCr") / "B.TXT", "b");
		Write(root / "PLAIN" / "A.TXT", "a");
		drive = std::make_shared<localDrive>(
		        (root.string() + CROSS_FILESPLIT).c_str(),
		        512,
		        32,
		        32765,
		        16000,
		        248,
		        false,
		        false);
		Drives.at(DriveC) = drive;
	}

	void TearDown() override
	{
		Drives.at(DriveC) = nullptr;
		drive.reset();
		std::error_code ec = {};
		fs::remove_all(root, ec);
		DOSBoxTestFixture::TearDown();
	}

	static void Write(const fs::path& path, const std::string& text)
	{
		fs::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary) << text;
	}

	// The names DIR shows, without the . and .. entries.
	static std::vector<std::string> Dir(const std::string& search)
	{
		std::vector<std::string> names = {};
		FatAttributeFlags attr         = {};
		attr.directory                 = true;
		if (!DOS_FindFirst(search.c_str(), attr, false)) {
			return names;
		}
		for (;;) {
			DOS_DTA dta(dos.dta());
			DOS_DTA::Result result = {};
			dta.GetResult(result);
			const std::string name = result.name;
			if (name != "." && name != "..") {
				names.push_back(name);
			}
			if (!DOS_FindNext()) {
				break;
			}
		}
		return names;
	}

	// The DOS name the drive lists for the host folder f\u00FCr.
	std::string ListedUmlautFolder()
	{
		std::string found = {};
		for (const auto& name : Dir("C:\\*.*")) {
			if (name != "PLAIN") {
				found = name;
			}
		}
		return found;
	}

	fs::path root                     = {};
	std::shared_ptr<localDrive> drive = {};
};

// The mount base itself outside ASCII, as under a user profile with an umlaut.
class LocalDriveUnderNonAsciiBaseTest : public DOSBoxTestFixture {
protected:
	void SetUp() override
	{
		DOSBoxTestFixture::SetUp();
		root = TestTempDir::MakeUnique("host_base_");
		ASSERT_FALSE(root.empty());
		base = fs::canonical(root) / fs::path(u8"f\u00FCr");
		ASSERT_TRUE(fs::create_directory(base));
		const auto utf8_base = base.u8string();
		const auto start = std::string(utf8_base.begin(), utf8_base.end()) +
		                   CROSS_FILESPLIT;
		drive = std::make_shared<localDrive>(
		        start.c_str(), 512, 32, 32765, 16000, 248, false, false);
		Drives.at(DriveC) = drive;
	}

	void TearDown() override
	{
		Drives.at(DriveC) = nullptr;
		drive.reset();
		std::error_code ec = {};
		fs::remove_all(root, ec);
		DOSBoxTestFixture::TearDown();
	}

	// The host spelling of a name DOS wrote in code page 437.
	static fs::path HostName437(const std::string& dos_name,
	                            const std::u8string& utf8)
	{
#if defined(WIN32)
		(void)dos_name;
		return fs::path(utf8);
#else
		(void)utf8;
		return fs::path(dos_name);
#endif
	}

	fs::path root                     = {};
	fs::path base                     = {};
	std::shared_ptr<localDrive> drive = {};
};

} // namespace

TEST_F(LocalHostNamesTest, AFolderWithANonAsciiNameIsListedAndEntered)
{
	const auto names = Dir("C:\\*.*");
	ASSERT_EQ(names.size(), 2u) << testing::PrintToString(names);
	const auto folder = ListedUmlautFolder();
	ASSERT_FALSE(folder.empty());
	EXPECT_EQ(Dir("C:\\" + folder + "\\*.*"), std::vector<std::string>{"B.TXT"});
}

TEST_F(LocalHostNamesTest, AFileInItHasAttributesOpensRenamesAndGoes)
{
	const auto folder = ListedUmlautFolder();
	ASSERT_FALSE(folder.empty());
	const auto file = folder + "\\B.TXT";

	FatAttributeFlags attr = {};
	EXPECT_TRUE(drive->GetFileAttr(file.c_str(), &attr));
	EXPECT_FALSE(attr.directory);
	EXPECT_NE(drive->FileOpen(file.c_str(), OPEN_READ), nullptr);

	const auto renamed = folder + "\\C.TXT";
	ASSERT_TRUE(drive->Rename(file.c_str(), renamed.c_str()));
	EXPECT_TRUE(fs::exists(root / fs::path(u8"f\u00FCr") / "C.TXT"));
	EXPECT_FALSE(fs::exists(root / fs::path(u8"f\u00FCr") / "B.TXT"));

	EXPECT_TRUE(drive->FileUnlink(renamed.c_str()));
	EXPECT_TRUE(drive->RemoveDir(folder.c_str()));
	EXPECT_FALSE(fs::exists(root / fs::path(u8"f\u00FCr")));
}

TEST_F(LocalHostNamesTest, ASubfolderMadeInItIsThereOnTheHost)
{
	const auto folder = ListedUmlautFolder();
	ASSERT_FALSE(folder.empty());
	EXPECT_TRUE(drive->MakeDir((folder + "\\SUB").c_str()));
	EXPECT_TRUE(fs::is_directory(root / fs::path(u8"f\u00FCr") / "SUB"));
	EXPECT_TRUE(drive->TestDir((folder + "\\SUB").c_str()));
}

// A name DOS writes in code page 437: 8Eh is A-umlaut.
TEST_F(LocalHostNamesTest, ANameMadeUpByDosIsCreatedAndFoundAgain)
{
	ASSERT_NE(drive->FileCreate("\x8E.TXT", {}), nullptr);
#if defined(WIN32)
	EXPECT_TRUE(fs::exists(root / fs::path(u8"\u00C4.TXT")));
#else
	EXPECT_TRUE(fs::exists(root / std::string("\x8E.TXT")));
#endif
	EXPECT_NE(drive->FileOpen("\x8E.TXT", OPEN_READ), nullptr);
}

// FileExists, FindFirst and the attribute lookup go through other host
// calls than FileCreate and FileOpen.
TEST_F(LocalHostNamesTest, ANameMadeUpByDosExistsAndIsListed)
{
	ASSERT_NE(drive->FileCreate("\x8E.TXT", {}), nullptr);
	EXPECT_TRUE(drive->FileExists("\x8E.TXT"));
	FatAttributeFlags attr = {};
	EXPECT_TRUE(drive->GetFileAttr("\x8E.TXT", &attr));
	EXPECT_EQ(Dir("C:\\"
	              "\x8E.TXT"),
	          std::vector<std::string>{"\x8E.TXT"});
}

TEST_F(LocalDriveUnderNonAsciiBaseTest, ANameMadeUpByDosLandsBelowTheBase)
{
	ASSERT_NE(drive->FileCreate("\x8E.TXT", {}), nullptr);
	EXPECT_TRUE(fs::exists(base / HostName437("\x8E.TXT", u8"\u00C4.TXT")));
	EXPECT_NE(drive->FileOpen("\x8E.TXT", OPEN_READ), nullptr);
}

TEST_F(LocalDriveUnderNonAsciiBaseTest, AFolderMadeUpByDosHoldsAFile)
{
	ASSERT_TRUE(drive->MakeDir("\x8E"));
	ASSERT_NE(drive->FileCreate("\x8E\\B.TXT", {}), nullptr);
	EXPECT_TRUE(fs::exists(base / HostName437("\x8E", u8"\u00C4") / "B.TXT"));
	EXPECT_NE(drive->FileOpen("\x8E\\B.TXT", OPEN_READ), nullptr);
}
