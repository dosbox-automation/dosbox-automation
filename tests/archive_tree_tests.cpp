// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "dos/archive/archive_tree.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace ArchiveMount;

namespace {

Entry File(const int ordinal, const std::string& utf8, const std::string& dos,
           const int64_t size, const int64_t mtime = 631152000)
{
	Entry e     = {};
	e.ordinal   = ordinal;
	e.utf8_path = utf8;
	e.dos_path  = dos;
	e.size      = size;
	e.mtime     = mtime;
	return e;
}

Entry Dir(const int ordinal, const std::string& utf8, const std::string& dos)
{
	auto e   = File(ordinal, utf8, dos, 0);
	e.is_dir = true;
	return e;
}

std::vector<Entry> Game()
{
	return {
	        Dir(0, "game", "GAME"),
	        File(1, "game/doom.exe", "GAME\\DOOM.EXE", 700),
	        Dir(2, "game/data", "GAME\\DATA"),
	        File(3, "game/data/level.wad", "GAME\\DATA\\LEVEL.WAD", 5000),
	        File(4, "game/readme.txt", "GAME\\README.TXT", 12),
	};
}

TEST(ArchiveTree, BuildsTheTreeInIndexOrder)
{
	auto error      = std::string();
	const auto tree = ArchiveTree::Build(Game(), "", &error);
	ASSERT_TRUE(tree) << error;
	const auto& root = tree->Root();
	EXPECT_TRUE(root.is_dir);
	EXPECT_EQ(root.entry_index, -1);
	ASSERT_EQ(root.children.size(), 1u);
	const auto& game = tree->Node(root.children[0]);
	EXPECT_EQ(game.name, "GAME");
	EXPECT_EQ(game.dos_path, "GAME");
	ASSERT_EQ(game.children.size(), 3u);
	EXPECT_EQ(tree->Node(game.children[0]).name, "DOOM.EXE");
	EXPECT_EQ(tree->Node(game.children[1]).name, "DATA");
	EXPECT_EQ(tree->Node(game.children[2]).name, "README.TXT");
	EXPECT_EQ(tree->TotalBytes(), 5712);
	EXPECT_EQ(tree->FileCount(), 3);
}

TEST(ArchiveTree, FindsByDosPathAndTheRootByTheEmptyString)
{
	auto error      = std::string();
	const auto tree = ArchiveTree::Build(Game(), "", &error);
	ASSERT_TRUE(tree) << error;
	EXPECT_EQ(tree->Find(""), &tree->Root());
	const auto* wad = tree->Find("GAME\\DATA\\LEVEL.WAD");
	ASSERT_TRUE(wad);
	EXPECT_EQ(wad->ordinal, 3);
	EXPECT_EQ(wad->size, 5000);
	EXPECT_FALSE(wad->is_dir);
	EXPECT_FALSE(tree->Find("GAME\\DATA\\NOPE.WAD"));
	EXPECT_FALSE(tree->Find("game\\data\\level.wad")); // DOS passes uppercase
	EXPECT_FALSE(tree->Find("\\GAME"));
	EXPECT_FALSE(tree->Find("GAME\\"));
}

TEST(ArchiveTree, ARootPathMakesThatDirectoryTheRoot)
{
	auto error      = std::string();
	const auto tree = ArchiveTree::Build(Game(), "GAME", &error);
	ASSERT_TRUE(tree) << error;
	ASSERT_EQ(tree->Root().children.size(), 3u);
	const auto* wad = tree->Find("DATA\\LEVEL.WAD");
	ASSERT_TRUE(wad);
	EXPECT_EQ(wad->ordinal, 3);
	EXPECT_FALSE(tree->Find("GAME"));
	EXPECT_FALSE(tree->Find("GAME\\DOOM.EXE"));
	EXPECT_EQ(tree->TotalBytes(), 5712);
	EXPECT_FALSE(ArchiveTree::Build(Game(), "NOPE", &error));
	EXPECT_FALSE(ArchiveTree::Build(Game(), "GAME\\DOOM.EXE", &error));
}

// Staging's automount layout as the command line's start follows it: a
// drives/<letter> folder at the root, letters a to y, whatever lies beside.
TEST(ArchiveTree, TheAutomountLayoutIsADriveLetterFolderUnderDrives)
{
	EXPECT_TRUE(IsAutomountLayout(
	        {Dir(0, "drives", "DRIVES"),
	         Dir(1, "drives/c", "DRIVES\\C"),
	         File(2, "drives/c/game.exe", "DRIVES\\C\\GAME.EXE", 1),
	         File(3, "dosbox.conf", "DOSBOX.CON", 1)}));
	EXPECT_TRUE(IsAutomountLayout(
	        {File(0, "DRIVES/C/GAME.EXE", "DRIVES\\C\\GAME.EXE", 1)}));
	EXPECT_TRUE(IsAutomountLayout(
	        {File(0, "drives/c/game.exe", "DRIVES\\C\\GAME.EXE", 1),
	         File(1, "game.exe", "GAME.EXE", 1)}));
	EXPECT_TRUE(IsAutomountLayout({Dir(0, "drives/d/", "DRIVES\\D")}));
	EXPECT_FALSE(IsAutomountLayout({File(0, "drives", "DRIVES", 1)}));
	EXPECT_FALSE(IsAutomountLayout({File(0, "drives/c", "DRIVES\\C", 1)}));
	EXPECT_FALSE(IsAutomountLayout(
	        {File(0, "drives/readme.txt", "DRIVES\\README.TXT", 1)}));
	EXPECT_FALSE(
	        IsAutomountLayout({File(0, "drives/c.conf", "DRIVES\\C.CON", 1)}));
	EXPECT_FALSE(IsAutomountLayout(
	        {File(0, "drives/z/x.exe", "DRIVES\\Z\\X.EXE", 1)}));
	EXPECT_FALSE(IsAutomountLayout(
	        {File(0, "drives/cd/x.exe", "DRIVES\\CD\\X.EXE", 1)}));
	EXPECT_FALSE(IsAutomountLayout(
	        {File(0, "kq4/drives/c/x.exe", "KQ4\\DRIVES\\C\\X.EXE", 1)}));
	EXPECT_FALSE(IsAutomountLayout({File(0, "dosbox.conf", "DOSBOX.CON", 1)}));
	EXPECT_FALSE(IsAutomountLayout(
	        {Dir(0, "x", "X"), File(1, "x/dosbox.conf", "X\\DOSBOX.CON", 1)}));
	EXPECT_FALSE(IsAutomountLayout({}));
}

TEST(ArchiveTree, SoloRootDirectoryIsTheOneTopDirectoryEverythingLivesUnder)
{
	EXPECT_EQ(SoloRootDirectory(Game()), "GAME");
	auto two = Game();
	two.push_back(File(5, "other.txt", "OTHER.TXT", 1));
	EXPECT_EQ(SoloRootDirectory(two), "");
	EXPECT_EQ(SoloRootDirectory({}), "");
	EXPECT_EQ(SoloRootDirectory({Dir(0, "a", "A"), Dir(1, "b", "B")}), "");
	// A lone top-level file is not a directory to enter.
	EXPECT_EQ(SoloRootDirectory({File(0, "x.exe", "X.EXE", 1)}), "");
	// An implied directory counts: the zip had no header for it.
	auto implied       = Game();
	implied[0].ordinal = ImpliedOrdinal;
	EXPECT_EQ(SoloRootDirectory(implied), "GAME");
}

TEST(ArchiveTree, HouseArchiveMemberIsTheOneArchiveBesideInfoToml)
{
	const auto house = std::vector<Entry>{
	        File(0, "info.toml", "INFO.TOML", 300),
	        File(1, "game.store.zip", "GAME~1.ZIP", 5000),
	};
	const auto* member = HouseArchiveMember(house);
	ASSERT_NE(member, nullptr);
	EXPECT_EQ(member->utf8_path, "game.store.zip");
	// The inner archive alone is a house archive too.
	const auto alone_entries = std::vector<Entry>{
	        File(0, "game.zip", "GAME.ZIP", 5000)};
	const auto* alone = HouseArchiveMember(alone_entries);
	ASSERT_NE(alone, nullptr);
	EXPECT_EQ(alone->ordinal, 0);
	// Case does not matter for info.toml.
	const auto upper = std::vector<Entry>{File(0, "INFO.TOML", "INFO.TOML", 1),
	                                      File(1, "x.7z", "X.7Z", 1)};
	EXPECT_NE(HouseArchiveMember(upper), nullptr);
}

TEST(ArchiveTree, HouseArchiveMemberRefusesTheNearMisses)
{
	// An archive plus a readme: a wild archive, a file on the drive.
	EXPECT_EQ(HouseArchiveMember({File(0, "game.zip", "GAME.ZIP", 1),
	                              File(1, "readme.txt", "README.TXT", 1)}),
	          nullptr);
	// Two archives.
	EXPECT_EQ(HouseArchiveMember({File(0, "a.zip", "A.ZIP", 1),
	                              File(1, "b.zip", "B.ZIP", 1)}),
	          nullptr);
	// A directory beside the archive, even an empty one.
	EXPECT_EQ(HouseArchiveMember({Dir(0, "docs", "DOCS"),
	                              File(1, "game.zip", "GAME.ZIP", 1)}),
	          nullptr);
	// info.toml in a subdirectory is not the house layout.
	EXPECT_EQ(HouseArchiveMember({Dir(0, "meta", "META"),
	                              File(1, "meta/info.toml", "META\\INFO.TOML", 1),
	                              File(2, "game.zip", "GAME.ZIP", 1)}),
	          nullptr);
	// A directory named like an archive is not a member to enter.
	EXPECT_EQ(HouseArchiveMember({Dir(0, "game.zip", "GAME.ZIP")}), nullptr);
	// Only info.toml, or nothing.
	EXPECT_EQ(HouseArchiveMember({File(0, "info.toml", "INFO.TOML", 1)}), nullptr);
	EXPECT_EQ(HouseArchiveMember({}), nullptr);
	// A disk image is not an archive name.
	EXPECT_EQ(HouseArchiveMember({File(0, "info.toml", "INFO.TOML", 1),
	                              File(1, "disk1.img", "DISK1.IMG", 1)}),
	          nullptr);
	// An ISO beside info.toml is a flat package (N3, Mother 2026-10-12):
	// a CD image on the drive, not a door.
	EXPECT_EQ(HouseArchiveMember({File(0, "info.toml", "INFO.TOML", 1),
	                              File(1, "game.iso", "GAME.ISO", 1)}),
	          nullptr);
}

TEST(ArchiveTree, RefusesAMissingParentADuplicateAndAFileUsedAsADirectory)
{
	auto error = std::string();
	EXPECT_FALSE(ArchiveTree::Build({File(0, "a/b.txt", "A\\B.TXT", 1)}, "", &error));
	EXPECT_NE(error.find("A\\B.TXT"), std::string::npos);
	EXPECT_FALSE(ArchiveTree::Build({File(0, "a.txt", "A.TXT", 1),
	                                 File(1, "A.txt", "A.TXT", 2)},
	                                "",
	                                &error));
	EXPECT_FALSE(ArchiveTree::Build(
	        {File(0, "a", "A", 1), File(1, "a/b", "A\\B", 1)}, "", &error));
	EXPECT_FALSE(ArchiveTree::Build({Dir(0, "a", "A"), File(1, "a", "A", 1)},
	                                "",
	                                &error));
	EXPECT_FALSE(ArchiveTree::Build({File(0, "x", "", 1)}, "", &error));
	EXPECT_FALSE(ArchiveTree::Build({File(0, "x", "\\X", 1)}, "", &error));
	EXPECT_FALSE(ArchiveTree::Build({File(0, "x", "X\\", 1)}, "", &error));
	EXPECT_FALSE(ArchiveTree::Build({File(0, "x", "X\\\\Y", 1)}, "", &error));
}

TEST(ArchiveTree, PacksDosDatesLikeTheEngine)
{
	// 1990-01-01 00:00:00 UTC; in any time zone the date is 1989-12-31
	// or 1990-01-01, and the packed fields follow the local calendar.
	const auto d = PackDosDateTime(631152000);
	EXPECT_TRUE(d.date == ((10 << 9) | (1 << 5) | 1) ||
	            d.date == ((9 << 9) | (12 << 5) | 31))
	        << d.date;
	// Before the FAT epoch: clamped to 1980-01-01 00:00.
	const auto early = PackDosDateTime(0);
	EXPECT_EQ(early.date, (0 << 9) | (1 << 5) | 1);
	EXPECT_EQ(early.time, 0);
	// 2107-12-31 23:59:58 UTC is the last representable second; later is
	// clamped.
	const auto late = PackDosDateTime(4354819199);
	EXPECT_EQ(late.date >> 9, 127);
	auto error = std::string();
	const auto tree = ArchiveTree::Build({File(0, "x", "X", 1, 0)}, "", &error);
	ASSERT_TRUE(tree) << error;
	EXPECT_EQ(tree->Find("X")->dos_date, early.date);
}

} // namespace
