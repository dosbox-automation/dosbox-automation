// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "shell/autoexec_archive.h"

#include "archive_fixtures.h"
#include "dosbox_test_fixture.h"
#include "misc/unicode.h"
#include "test_temp_dir.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace testing;
using ArchiveFixtures::Filter;
using ArchiveFixtures::IszChunk;
using ArchiveFixtures::Kind;
using ArchiveFixtures::MinimalIso;
using ArchiveFixtures::WriteArchive;
using ArchiveFixtures::WriteCompressed;
using ArchiveFixtures::WriteIsz;
using AutoexecArchive::ArchiveLines;
using AutoexecArchive::Argument;
using AutoexecArchive::Classify;

class AutoexecArchiveTest : public Test {
protected:
	void SetUp() override
	{
		tmp = TestTempDir::MakeUnique("autoexec_archive_");
		ASSERT_FALSE(tmp.empty());
	}
	void TearDown() override
	{
		std::error_code ec = {};
		std::filesystem::remove_all(tmp, ec);
	}
	std::filesystem::path Text(const std::string& name, const std::string& text)
	{
		std::ofstream(tmp / name, std::ios::binary) << text;
		return tmp / name;
	}

	std::filesystem::path tmp = {};
};

TEST_F(AutoexecArchiveTest, AZipAndATarGzAreArchives)
{
	ASSERT_TRUE(WriteArchive(tmp / "game.zip",
	                         Kind::ZipStored,
	                         {
	                                 {"GAME.BAT", "x"}
        }));
	ASSERT_TRUE(WriteArchive(tmp / "game.tar.gz",
	                         Kind::TarGz,
	                         {
	                                 {"GAME.BAT", "x"}
        }));
	EXPECT_EQ(Classify(tmp / "game.zip"), Argument::Archive);
	EXPECT_EQ(Classify(tmp / "game.tar.gz"), Argument::Archive);
}

TEST_F(AutoexecArchiveTest, ACompressedFloppyAndAnImzAreDiskContainers)
{
	ASSERT_TRUE(WriteCompressed(tmp / "disk1.img.xz",
	                            Filter::Xz,
	                            std::string(1024, 'f')));
	ASSERT_TRUE(WriteArchive(tmp / "game.imz",
	                         Kind::ZipDeflate,
	                         {
	                                 {"DISK1.IMA", "f"}
        }));
	EXPECT_EQ(Classify(tmp / "disk1.img.xz"), Argument::DiskContainer);
	EXPECT_EQ(Classify(tmp / "game.imz"), Argument::DiskContainer);
}

TEST_F(AutoexecArchiveTest, AnIszAndACompressedCdImageAreCdContainers)
{
	ASSERT_TRUE(WriteIsz(tmp / "game.isz", MinimalIso(), IszChunk::Zlib));
	ASSERT_TRUE(WriteCompressed(tmp / "game.iso.xz", Filter::Xz, MinimalIso()));
	ASSERT_TRUE(WriteCompressed(tmp / "track.bin.gz", Filter::Gzip, MinimalIso()));
	EXPECT_EQ(Classify(tmp / "game.isz"), Argument::CdContainer);
	EXPECT_EQ(Classify(tmp / "game.iso.xz"), Argument::CdContainer);
	EXPECT_EQ(Classify(tmp / "track.bin.gz"), Argument::CdContainer);
}

TEST_F(AutoexecArchiveTest, NamesWithoutTheMatchingBytesAreNothing)
{
	EXPECT_EQ(Classify(Text("junk.zip", "not a zip at all")), std::nullopt);
	EXPECT_EQ(Classify(Text("junk.img.xz", "not xz either")), std::nullopt);
	EXPECT_EQ(Classify(Text("junk.isz", "no IsZ! here")), std::nullopt);
	EXPECT_EQ(Classify(Text("game.exe", "MZ")), std::nullopt);
	EXPECT_EQ(Classify(Text("disk.img", std::string(1024, 'f'))), std::nullopt);
	std::filesystem::create_directories(tmp / "folder.zip");
	EXPECT_EQ(Classify(tmp / "folder.zip"), std::nullopt);
	EXPECT_EQ(Classify(tmp / "missing.zip"), std::nullopt);
}

TEST_F(AutoexecArchiveTest, AfterLetterlessPackageLinesTheRunNamesNoLetter)
{
	EXPECT_EQ(AutoexecArchive::RunAfterLetterlessLines("/games/doom.zip", "GAME.EXE"),
	          "@Z:\\MOUNT.COM \"/games/doom.zip\" -run GAME.EXE -exit");
	EXPECT_EQ(AutoexecArchive::RunAfterLetterlessLines("/games/100%.zip", "A.EXE"),
	          "@Z:\\MOUNT.COM \"/games/100%%.zip\" -run A.EXE -exit");
	EXPECT_EQ(AutoexecArchive::RunAfterLetterlessLines("/games/a\"b.zip", "GAME.EXE"),
	          std::nullopt);
	EXPECT_EQ(AutoexecArchive::RunAfterLetterlessLines("/games/doom.zip", ""),
	          std::nullopt);
}

TEST_F(AutoexecArchiveTest, ArchiveLinesMountCAndLeaveTheProgramToMount)
{
	EXPECT_THAT(ArchiveLines("/games/doom.zip", ""),
	            Optional(ElementsAre("@Z:\\MOUNT.COM -u C >NUL",
	                                 "@Z:\\MOUNT.COM C \"/games/doom.zip\" -run -exit",
	                                 "@C:")));
	EXPECT_THAT(ArchiveLines("/my games/doom.zip", "GAME\\START.EXE"),
	            Optional(ElementsAre("@Z:\\MOUNT.COM -u C >NUL",
	                                 "@Z:\\MOUNT.COM C \"/my games/doom.zip\" -run "
	                                 "GAME\\START.EXE -exit",
	                                 "@C:")));
}

// A package that stops at the prompt: C: mounted without -run, and UniMenu
// after it when [dos] unimenu is on.
TEST_F(AutoexecArchiveTest, MountLinesMountCWithoutRunAndTheMenuLineStartsUniMenu)
{
	EXPECT_THAT(AutoexecArchive::MountLines("/my games/100% doom.zip"),
	            Optional(ElementsAre("@Z:\\MOUNT.COM -u C >NUL",
	                                 "@Z:\\MOUNT.COM C \"/my games/100%% doom.zip\"",
	                                 "@C:")));
	EXPECT_EQ(AutoexecArchive::MountLines("/games/a\"b.zip"), std::nullopt);
	EXPECT_EQ(AutoexecArchive::MenuLine(), "@Y:\\DOS\\UNIMENU.EXE");
}

// AUTOEXEC.BAT goes through the batch expansion, where a lone % ends the
// line and %1 or %PATH% are replaced.
TEST_F(AutoexecArchiveTest, PercentSignsSurviveTheBatchExpansion)
{
	EXPECT_THAT(ArchiveLines("/games/100% Doom %1 %PATH%.zip", "100%.EXE"),
	            Optional(ElementsAre("@Z:\\MOUNT.COM -u C >NUL",
	                                 "@Z:\\MOUNT.COM C \"/games/100%% Doom %%1 "
	                                 "%%PATH%%.zip\" -run 100%%.EXE -exit",
	                                 "@C:")));
}

// The name lands in a batch line, where > < | are redirections.
TEST_F(AutoexecArchiveTest, ARunNameThatIsNoProgramNameIsLeftOut)
{
	for (const auto* name : {"X >C:\\AUTOEXEC.BAT",
	                         "A|B",
	                         "..\\X.EXE",
	                         "C:X.EXE",
	                         "A B.EXE",
	                         "X.EXE -fs none",
	                         "-GAME.EXE"}) {
		EXPECT_THAT(ArchiveLines("/games/doom.zip", name),
		            Optional(ElementsAre("@Z:\\MOUNT.COM -u C >NUL",
		                                 "@Z:\\MOUNT.COM C \"/games/doom.zip\"",
		                                 "@C:")))
		        << name;
	}
}

TEST_F(AutoexecArchiveTest, APathThatCannotBeQuotedIsRefused)
{
	EXPECT_EQ(ArchiveLines("/games/a\"b.zip", ""), std::nullopt);
	EXPECT_EQ(ArchiveLines("/games/a\nb.zip", ""), std::nullopt);
	EXPECT_EQ(ArchiveLines("/games/a\rb.zip", ""), std::nullopt);
	EXPECT_EQ(ArchiveLines(std::string("/games/a\0b.zip", 14), ""), std::nullopt);
	EXPECT_EQ(ArchiveLines("", ""), std::nullopt);
}

} // namespace

// --run on the C: a package mounted; AUTOEXEC.BAT expands '%'.
TEST(AutoexecArchive, RunOnMountedLineDoublesPercent)
{
	EXPECT_EQ(AutoexecArchive::RunOnMountedLine("GAME.EXE"),
	          "@Z:\\MOUNT.COM C -run GAME.EXE -exit");
	EXPECT_EQ(AutoexecArchive::RunOnMountedLine("100%.EXE"),
	          "@Z:\\MOUNT.COM C -run 100%%.EXE -exit");
}

namespace {

using AutoexecArchive::DriveFolderLines;
using AutoexecArchive::DriveFolders;

constexpr auto Kq4 = "/g/kq4.zip";

std::vector<ArchiveMount::Entry> Entries(const std::vector<std::string>& paths)
{
	std::vector<ArchiveMount::Entry> entries = {};
	for (const auto& path : paths) {
		ArchiveMount::Entry e = {};
		e.ordinal             = static_cast<int>(entries.size());
		e.is_dir              = path.ends_with('/');
		e.utf8_path = e.is_dir ? path.substr(0, path.size() - 1) : path;
		entries.push_back(e);
	}
	return entries;
}

DriveFolders FolderLines(const std::string& archive,
                         const std::vector<std::string>& paths,
                         const std::map<std::string, std::string>& confs = {})
{
	return DriveFolderLines(
	        archive,
	        Entries(paths),
	        [&](const ArchiveMount::Entry& e) -> std::optional<std::string> {
		        const auto found = confs.find(e.utf8_path);
		        if (found == confs.end()) {
			        return std::nullopt;
		        }
		        return found->second;
	        });
}

// A drive conf parses through the config, which needs the engine's control.
class AutoexecArchiveDrivesTest : public DOSBoxTestFixture {};

bool AnyNoteHas(const DriveFolders& drives, const std::string_view text)
{
	return std::any_of(drives.notes.begin(),
	                   drives.notes.end(),
	                   [&](const auto& note) {
		                   return note.find(text) != std::string::npos;
	                   });
}

} // namespace

// DOSBox Staging's automount: drives/c of the working folder is C:, beside
// whatever else lies at the root.
TEST_F(AutoexecArchiveDrivesTest, AFolderUnderDrivesIsItsLetter)
{
	const auto drives = FolderLines(Kq4,
	                                {"dosbox.conf",
	                                 "Extras/",
	                                 "Extras/Copy Protection Answers.jpg",
	                                 "drives/",
	                                 "drives/c/",
	                                 "drives/c/SCIV.EXE"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"));
	EXPECT_TRUE(drives.mounts_c);
}

// A zip without directory entries names the folders only in its file paths.
TEST_F(AutoexecArchiveDrivesTest, LettersFollowFromFilePathsAlone)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/d/CD.TXT", "drives/c/GAME.EXE"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL",
	                        "@Z:\\MOUNT.COM D \"/g/kq4.zip\" -root drives/d -nosidecar >NUL"));
}

TEST_F(AutoexecArchiveDrivesTest, TheFolderKeepsItsSpelling)
{
	const auto drives = FolderLines(Kq4, {"DRIVES/C/GAME.EXE"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root DRIVES/C >NUL"));
}

TEST_F(AutoexecArchiveDrivesTest, OnlyOneLetterFoldersAToYUnderTheRootCount)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/zz/A.EXE",
	                                 "drives/z/A.EXE",
	                                 "drives/1/A.EXE",
	                                 "drivesx/c/A.EXE",
	                                 "game/drives/c/A.EXE",
	                                 "drives/c.txt"});
	EXPECT_TRUE(drives.lines.empty());
	EXPECT_FALSE(drives.mounts_c);
}

TEST_F(AutoexecArchiveDrivesTest, NoDrivesFolderGivesNothing)
{
	const auto drives = FolderLines(Kq4, {"dosbox.conf", "GAME.EXE"});
	EXPECT_TRUE(drives.lines.empty());
	EXPECT_TRUE(drives.notes.empty());
}

TEST_F(AutoexecArchiveDrivesTest, TheDriveConfGivesLabelReadOnlyPathAndVerbose)
{
	const auto drives =
	        FolderLines(Kq4,
	                    {
	                            "drives/c.conf", "drives/c/GAME/RUN.BAT"
        },
	                    {{"drives/c.conf",
	                      "[drive]\r\nlabel = KQFOUR\r\nreadonly = true\r\n"
	                      "path = C:\\GAME\r\nverbose = true\r\n"}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c -label KQFOUR -ro",
	                        "@SET PATH=%PATH%;C:\\GAME"));
}

TEST_F(AutoexecArchiveDrivesTest, OverrideDriveMovesTheFolder)
{
	const auto drives = FolderLines(Kq4,
	                                {
	                                        "drives/c.conf", "drives/c/GAME.EXE"
        },
	                                {{"drives/c.conf",
	                                  "[drive]\noverride_drive = e\n"}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM E \"/g/kq4.zip\" -root drives/c >NUL"));
	EXPECT_FALSE(drives.mounts_c);
}

// Staging ignores a type its letter cannot have and mounts the folder.
TEST_F(AutoexecArchiveDrivesTest, ATypeTheLetterCannotHaveIsIgnored)
{
	const auto drives =
	        FolderLines(Kq4,
	                    {
	                            "drives/c.conf", "drives/c/GAME.EXE"
        },
	                    {{"drives/c.conf", "[drive]\ntype = floppy\n"}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"));
}

// MOUNT takes -root only for an archive drive, never with -t cdrom or floppy.
TEST_F(AutoexecArchiveDrivesTest, AFolderTypedAsADeviceIsLeftOutWithANote)
{
	for (const auto* type : {"cdrom", "iso", "overlay"}) {
		const auto drives = FolderLines(
		        Kq4,
		        {
		                "drives/e.conf", "drives/e/SETUP.TXT"
                },
		        {{"drives/e.conf",
		          std::string("[drive]\ntype = ") + type + "\n"}});
		EXPECT_TRUE(drives.lines.empty()) << type;
		EXPECT_TRUE(AnyNoteHas(drives, type)) << type;
	}
	const auto floppy =
	        FolderLines(Kq4,
	                    {
	                            "drives/a.conf", "drives/a/README.TXT"
        },
	                    {{"drives/a.conf", "[drive]\ntype = floppy\n"}});
	EXPECT_TRUE(floppy.lines.empty());
	EXPECT_TRUE(AnyNoteHas(floppy, "floppy"));
}

TEST_F(AutoexecArchiveDrivesTest, FloppyImagesMountInNaturalOrder)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/a/disk10.img",
	                                 "drives/a/disk2.img",
	                                 "drives/a/disk1.IMA",
	                                 "drives/a/README.TXT",
	                                 "drives/a/old/disk3.img"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM A \"/g/kq4.zip/drives/a/disk1.IMA\" "
	                        "\"/g/kq4.zip/drives/a/disk2.img\" "
	                        "\"/g/kq4.zip/drives/a/disk10.img\" -t floppy >NUL"));
}

TEST_F(AutoexecArchiveDrivesTest, ReadOnlyFloppyImages)
{
	const auto drives =
	        FolderLines(Kq4,
	                    {
	                            "drives/b.conf", "drives/b/save.img"
        },
	                    {{"drives/b.conf", "[drive]\nreadonly = true\n"}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM B \"/g/kq4.zip/drives/b/save.img\" "
	                        "-t floppy -ro >NUL"));
}

// MOUNT reads an .iso and a cue sheet inside an archive, not an .mds.
TEST_F(AutoexecArchiveDrivesTest, IsoImagesAndCueSheetsMountOnACdLetter)
{
	const auto drives = FolderLines(
	        Kq4, {"drives/d/game.iso", "drives/d/music.cue", "drives/d/x.mds"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM D \"/g/kq4.zip/drives/d/game.iso\" "
	                        "\"/g/kq4.zip/drives/d/music.cue\" -t iso -fs iso >NUL"));
	EXPECT_FALSE(AnyNoteHas(drives, "music.cue"));
	EXPECT_TRUE(AnyNoteHas(drives, "x.mds"));
}

// The cue sheet names its data track; the .bin is not a drive of its own.
TEST_F(AutoexecArchiveDrivesTest, ACdLetterWithACueSheetMountsTheSheet)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/d/game.cue", "drives/d/game.bin"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM D \"/g/kq4.zip/drives/d/game.cue\" "
	                        "-t iso -fs iso >NUL"));
}

TEST_F(AutoexecArchiveDrivesTest, ACdLetterWithOnlyAnMdsIsLeftOut)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/d/game.mds", "drives/d/game.mdf"});
	EXPECT_TRUE(drives.lines.empty());
	EXPECT_TRUE(AnyNoteHas(drives, "game.mds"));
}

// A typed folder holding images is still mounted as its images.
TEST_F(AutoexecArchiveDrivesTest, ImagesWinOverTheFolderWhenTheTypeAllows)
{
	const auto drives = FolderLines(Kq4,
	                                {
	                                        "drives/d.conf", "drives/d/game.iso"
        },
	                                {{"drives/d.conf", "[drive]\ntype = cdrom\n"}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM D \"/g/kq4.zip/drives/d/game.iso\" "
	                        "-t iso -fs iso >NUL"));
}

// The conf comes from the archive: what the batch line would read as a
// redirection, a pipe, a variable or a quote is not passed on.
TEST_F(AutoexecArchiveDrivesTest, ALabelOrPathTheBatchWouldMisreadIsLeftOut)
{
	for (const auto* bad : {"A>B", "A<B", "A|B", "A%COMSPEC%", "A%1", "A\"B"}) {
		const auto conf = std::string("[drive]\nlabel = ") + bad +
		                  "\npath = " + bad + "\n";
		const auto drives = FolderLines(Kq4,
		                                {
		                                        "drives/c.conf",
		                                        "drives/c/GAME.EXE"
                },
		                                {{"drives/c.conf", conf}});
		EXPECT_THAT(drives.lines,
		            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"))
		        << bad;
		EXPECT_TRUE(AnyNoteHas(drives, "label")) << bad;
		EXPECT_TRUE(AnyNoteHas(drives, "path")) << bad;
	}
}

TEST_F(AutoexecArchiveDrivesTest, ALabelWithASpaceIsLeftOut)
{
	const auto drives =
	        FolderLines(Kq4,
	                    {
	                            "drives/c.conf", "drives/c/GAME.EXE"
        },
	                    {{"drives/c.conf", "[drive]\nlabel = KQ FOUR\n"}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"));
	EXPECT_TRUE(AnyNoteHas(drives, "label"));
}

TEST_F(AutoexecArchiveDrivesTest, AnArchivePathThatCannotBeQuotedGivesNoLines)
{
	const auto drives = FolderLines("/g/k\"q.zip", {"drives/c/GAME.EXE"});
	EXPECT_TRUE(drives.lines.empty());
	EXPECT_FALSE(drives.mounts_c);
	EXPECT_FALSE(drives.notes.empty());
}

// AUTOEXEC.BAT expands '%'.
TEST_F(AutoexecArchiveDrivesTest, APercentInTheArchivePathIsDoubled)
{
	const auto drives = FolderLines("/g/100%.zip",
	                                {"drives/c/GAME.EXE", "drives/a/d.img"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM A \"/g/100%%.zip/drives/a/d.img\" -t floppy >NUL",
	                        "@Z:\\MOUNT.COM C \"/g/100%%.zip\" -root drives/c >NUL"));
}

TEST_F(AutoexecArchiveDrivesTest, AnUnreadableOrBrokenConfGivesTheDefaults)
{
	const auto unread = FolderLines(Kq4, {"drives/c.conf", "drives/c/GAME.EXE"});
	EXPECT_THAT(unread.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"));
	const auto broken =
	        FolderLines(Kq4,
	                    {
	                            "drives/c.conf", "drives/c/GAME.EXE"
        },
	                    {{"drives/c.conf", "\x01\x02 not a conf [[[\n"}});
	EXPECT_THAT(broken.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"));
}

// One sidecar per archive: the folder drive on C:, where a game saves, keeps
// it, and every other folder drive of the archive mounts read-only.
TEST_F(AutoexecArchiveDrivesTest, AFurtherFolderDriveIsReadOnly)
{
	const auto drives = FolderLines(Kq4, {"drives/c/GAME.EXE", "drives/d/CD.TXT"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL",
	                        "@Z:\\MOUNT.COM D \"/g/kq4.zip\" -root drives/d -nosidecar >NUL"));
	EXPECT_THAT(drives.sidecar_notes,
	            ElementsAre("drives/d: mounted read-only, the archive's sidecar goes to drives/c"));
}

TEST_F(AutoexecArchiveDrivesTest, CKeepsTheSidecarOverAnEarlierLetter)
{
	const auto drives = FolderLines(Kq4, {"drives/a/README.TXT", "drives/c/GAME.EXE"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM A \"/g/kq4.zip\" -root drives/a -nosidecar >NUL",
	                        "@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"));
}

TEST_F(AutoexecArchiveDrivesTest, WithoutCTheFirstFolderDriveKeepsTheSidecar)
{
	const auto drives = FolderLines(Kq4, {"drives/e/B.TXT", "drives/d/A.TXT"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM D \"/g/kq4.zip\" -root drives/d >NUL",
	                        "@Z:\\MOUNT.COM E \"/g/kq4.zip\" -root drives/e -nosidecar >NUL"));
}

// The drive's letter decides, after override_drive.
TEST_F(AutoexecArchiveDrivesTest, AFolderMovedOntoCKeepsTheSidecar)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/d.conf", "drives/d/GAME.EXE", "drives/e/CD.TXT"},
	                                {{"drives/d.conf", "[drive]\noverride_drive = c\n"}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/d >NUL",
	                        "@Z:\\MOUNT.COM E \"/g/kq4.zip\" -root drives/e -nosidecar >NUL"));
}

// Floppy images keep their writes in the sidecar's .images and live beside
// the folder drive; they never take its place.
TEST_F(AutoexecArchiveDrivesTest, ImageDrivesLeaveTheSidecarToTheFolder)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/a/d.img", "drives/d/game.iso", "drives/e/X.TXT"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM A \"/g/kq4.zip/drives/a/d.img\" -t floppy >NUL",
	                        "@Z:\\MOUNT.COM D \"/g/kq4.zip/drives/d/game.iso\" -t iso -fs iso >NUL",
	                        "@Z:\\MOUNT.COM E \"/g/kq4.zip\" -root drives/e >NUL"));
}

namespace {

// What the batch reads as syntax: a quote, a redirection, a pipe, a variable.
constexpr std::string_view BatchSyntax = "\"<>|%";

// AUTOEXEC.BAT reaches DOS converted to the code page in force, and again at
// every code page change. Code page 0 is pure ASCII: every character falls
// back to ASCII.TXT.
std::string AsDos(const std::string& line, const uint16_t code_page)
{
	return utf8_to_dos(line,
	                   DosStringConvertMode::WithControlCodes,
	                   UnicodeFallback::Box,
	                   code_page);
}

// The conversion must not add a batch syntax byte or a control byte that the
// line did not already hold.
void ExpectNoSyntaxFromTheConversion(const DriveFolders& drives, const std::string& input)
{
	for (const auto& line : drives.lines) {
		for (const uint16_t code_page : {0, 437, 850, 866}) {
			const auto dos = AsDos(line, code_page);
			for (const auto c : BatchSyntax) {
				EXPECT_EQ(std::count(dos.begin(), dos.end(), c),
				          std::count(line.begin(), line.end(), c))
				        << "'" << c << "' in code page " << code_page
				        << " from " << input << ": " << dos;
			}
			EXPECT_TRUE(std::none_of(dos.begin(), dos.end(), [](const char c) {
				const auto byte = static_cast<uint8_t>(c);
				return byte < 0x20 || byte == 0x7f;
			})) << "code page " << code_page << " from " << input << ": " << dos;
		}
	}
}

// U+201D, U+201C quotes; U+2039, U+203A, U+00AB angle brackets (U+00AB only
// where the code page lacks it, as 866 does); U+00A6 and U+2502 a bar;
// U+202F a space, which closes its quotes before it.
const std::vector<std::string> FallingBackToSyntax = {
        "a\u201D\u202F-ro\u202F\u201Cb",
        "a\u2039b",
        "a\u203Ab",
        "a\u00ABb",
        "a\u00A6b",
        "a\u2502b",
};

} // namespace

TEST_F(AutoexecArchiveDrivesTest, ALabelOrPathThatFallsBackToBatchSyntaxIsLeftOut)
{
	for (const auto& bad : FallingBackToSyntax) {
		const auto conf = "[drive]\nlabel = " + bad + "\npath = " + bad + "\n";
		const auto drives = FolderLines(Kq4,
		                                {"drives/c.conf", "drives/c/GAME.EXE"},
		                                {{"drives/c.conf", conf}});
		ExpectNoSyntaxFromTheConversion(drives, bad);
		EXPECT_TRUE(AnyNoteHas(drives, "label")) << bad;
		EXPECT_TRUE(AnyNoteHas(drives, "path")) << bad;
	}
}

// U+202F falls back to a space, which would end the label's argument.
TEST_F(AutoexecArchiveDrivesTest, ALabelThatFallsBackToASpaceIsLeftOut)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/c.conf", "drives/c/GAME.EXE"},
	                                {{"drives/c.conf", "[drive]\nlabel = a\u202F-ro\n"}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"));
	EXPECT_TRUE(AnyNoteHas(drives, "label"));
}

// MOUNT would read "-ro" as its option and give the drive no label.
TEST_F(AutoexecArchiveDrivesTest, ALabelBeginningWithADashIsLeftOut)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/c.conf", "drives/c/GAME.EXE"},
	                                {{"drives/c.conf", "[drive]\nlabel = -ro\n"}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"));
	EXPECT_TRUE(AnyNoteHas(drives, "label"));
}

// An archive drive's label holds what FoldLabel keeps, and the conf's label
// holds no more.
TEST_F(AutoexecArchiveDrivesTest, ALabelTakesOnlyTheArchiveLabelCharacters)
{
	for (const std::string bad : {"KQ.FOUR", "KQ&FOUR", "KQ/FOUR", "KQ\u00E9", "KQ\tFOUR"}) {
		const auto drives =
		        FolderLines(Kq4,
		                    {"drives/c.conf", "drives/c/GAME.EXE"},
		                    {{"drives/c.conf", "[drive]\nlabel = " + bad + "\n"}});
		EXPECT_THAT(drives.lines,
		            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"))
		        << bad;
		EXPECT_TRUE(AnyNoteHas(drives, "label")) << bad;
	}
	const auto good = FolderLines(Kq4,
	                              {"drives/c.conf", "drives/c/GAME.EXE"},
	                              {{"drives/c.conf", "[drive]\nlabel = kq_4-a\n"}});
	EXPECT_THAT(good.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c -label kq_4-a >NUL"));
}

TEST_F(AutoexecArchiveDrivesTest, AMemberNameThatFallsBackToAQuoteIsLeftOut)
{
	const std::vector<std::string> names = {
	        "drives/a/d\u201D -sidecar x \u201C.img",
	        "drives/a/e\u201E.img",
	        "drives/a/f\u2033.img",
	        "drives/a/g\u00A8.img",
	        "drives/d/h\u201D -t floppy \u201C.iso",
	};
	for (const auto& name : names) {
		const auto drives = FolderLines(Kq4, {name, "drives/c/GAME.EXE"});
		ExpectNoSyntaxFromTheConversion(drives, name);
		EXPECT_TRUE(AnyNoteHas(drives, "cannot be quoted")) << name;
	}
}

TEST_F(AutoexecArchiveDrivesTest, AnArchivePathThatFallsBackToAQuoteGivesNoLines)
{
	const auto archive = std::string("/g/k\u201D -ro \u201Cq.zip");
	const auto drives  = FolderLines(archive, {"drives/c/GAME.EXE"});
	ExpectNoSyntaxFromTheConversion(drives, archive);
	EXPECT_TRUE(drives.lines.empty());
}

TEST_F(AutoexecArchiveDrivesTest, ArchiveLinesRefuseAPathThatFallsBackToAQuote)
{
	EXPECT_EQ(ArchiveLines("/g/k\u201D -ro \u201Cq.zip", ""), std::nullopt);
	EXPECT_EQ(AutoexecArchive::MountLines("/g/k\u201Dq.zip"), std::nullopt);
	EXPECT_EQ(AutoexecArchive::RunAfterLetterlessLines("/g/k\u201Dq.zip", "GAME.EXE"),
	          std::nullopt);
}

// BatchFile::ReadLine keeps CMD_MAXLINE - 1 bytes: a longer line would lose
// its tail, and a quote cut there leaves the rest of the line unquoted.
TEST_F(AutoexecArchiveDrivesTest, AFloppySetKeepsTheImagesThatFitOnOneLine)
{
	const auto archive = "/" + std::string(145, 'g') + "/kq.zip";
	ASSERT_EQ(archive.size(), 153u);
	std::vector<std::string> paths = {"drives/c/GAME.EXE"};
	for (auto i = 1; i <= 30; ++i) {
		paths.push_back("drives/a/disk" + std::string(i < 10 ? "0" : "") +
		                std::to_string(i) + ".img");
	}
	const auto drives = FolderLines(archive, paths);
	ASSERT_EQ(drives.lines.size(), 2u);
	const auto& floppy = drives.lines[0];
	EXPECT_LE(floppy.size(), 4095u);
	EXPECT_TRUE(floppy.ends_with("\" -t floppy >NUL")) << floppy;
	EXPECT_EQ(std::count(floppy.begin(), floppy.end(), '"') % 2, 0);
	EXPECT_NE(floppy.find("disk01.img"), std::string::npos);
	EXPECT_NE(floppy.find("disk23.img"), std::string::npos);
	EXPECT_EQ(floppy.find("disk24.img"), std::string::npos);
	EXPECT_TRUE(AnyNoteHas(drives, "7 images left out")) << ::testing::PrintToString(drives.notes);
}

TEST_F(AutoexecArchiveDrivesTest, AnArchivePathTooLongForABatchLineGivesNoLines)
{
	const auto archive = "/" + std::string(4100, 'g') + ".zip";
	const auto drives  = FolderLines(archive, {"drives/c/GAME.EXE"});
	EXPECT_TRUE(drives.lines.empty());
	EXPECT_FALSE(drives.mounts_c);
	EXPECT_FALSE(drives.notes.empty());
	EXPECT_EQ(ArchiveLines(archive, ""), std::nullopt);
	EXPECT_EQ(AutoexecArchive::MountLines(archive), std::nullopt);
}

TEST_F(AutoexecArchiveDrivesTest, APathTooLongForABatchLineIsLeftOut)
{
	const auto conf = "[drive]\npath = c:\\" + std::string(4100, 'p') + "\n";
	const auto drives = FolderLines(Kq4,
	                                {"drives/c.conf", "drives/c/GAME.EXE"},
	                                {{"drives/c.conf", conf}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"));
	EXPECT_TRUE(AnyNoteHas(drives, "path"));
}

// The archive has one sidecar. Beside a MOUNT of the whole archive, which
// keeps it, every folder drive mounts read-only; image drives do not use it.
TEST_F(AutoexecArchiveDrivesTest, BesideAWholeArchiveMountNoFolderDriveKeepsTheSidecar)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/a/d.img", "drives/c/GAME.EXE", "drives/d/X.TXT"});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM A \"/g/kq4.zip/drives/a/d.img\" -t floppy >NUL",
	                        "@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL",
	                        "@Z:\\MOUNT.COM D \"/g/kq4.zip\" -root drives/d -nosidecar >NUL"));
	EXPECT_THAT(drives.lines_beside_archive_mount,
	            ElementsAre("@Z:\\MOUNT.COM A \"/g/kq4.zip/drives/a/d.img\" -t floppy >NUL",
	                        "@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c -nosidecar >NUL",
	                        "@Z:\\MOUNT.COM D \"/g/kq4.zip\" -root drives/d -nosidecar >NUL"));
	EXPECT_TRUE(drives.mounts_c);
}

// A drive is left out of both forms alike, so either can stand for the other.
TEST_F(AutoexecArchiveDrivesTest, AFolderLineIsMeasuredWithTheSidecarSwitch)
{
	const auto archive = "/" + std::string(4045, 'g') + ".zip";
	const auto drives  = FolderLines(archive, {"drives/c/GAME.EXE"});
	EXPECT_TRUE(drives.lines.empty());
	EXPECT_TRUE(drives.lines_beside_archive_mount.empty());
	EXPECT_FALSE(drives.mounts_c);
	EXPECT_TRUE(AnyNoteHas(drives, "too long"));
}

// A drive conf's PATH goes behind the PATH so far and never replaces it;
// %PATH%, the only variable it may name, stands for that PATH.
TEST_F(AutoexecArchiveDrivesTest, ADriveConfPathGoesBehindThePathSoFar)
{
	const auto path_lines = [](const std::string& value) {
		const auto drives = FolderLines(Kq4,
		                                {"drives/c.conf", "drives/c/GAME.EXE"},
		                                {{"drives/c.conf", "[drive]\npath = " + value + "\n"}});
		std::vector<std::string> set = {};
		std::copy_if(drives.lines.begin(),
		             drives.lines.end(),
		             std::back_inserter(set),
		             [](const auto& line) { return line.starts_with("@SET"); });
		return set;
	};
	EXPECT_THAT(path_lines("%path%;c:\\game"), ElementsAre("@SET PATH=%PATH%;c:\\game"));
	EXPECT_THAT(path_lines("c:\\game;%PATH%"), ElementsAre("@SET PATH=%PATH%;c:\\game"));
	EXPECT_THAT(path_lines("c:\\a;%Path%;c:\\b"), ElementsAre("@SET PATH=%PATH%;c:\\a;c:\\b"));
	EXPECT_THAT(path_lines("%path%"), IsEmpty());
}

TEST_F(AutoexecArchiveDrivesTest, EachDrivePathIsAddedInDriveOrder)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/c.conf", "drives/c/GAME.EXE", "drives/d.conf", "drives/d/T.EXE"},
	                                {{"drives/c.conf", "[drive]\npath = %path%;c:\\game\n"},
	                                 {"drives/d.conf", "[drive]\npath = d:\\tools\n"}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL",
	                        "@SET PATH=%PATH%;c:\\game",
	                        "@Z:\\MOUNT.COM D \"/g/kq4.zip\" -root drives/d -nosidecar >NUL",
	                        "@SET PATH=%PATH%;d:\\tools"));
}

TEST_F(AutoexecArchiveDrivesTest, AnotherVariableInADrivePathIsLeftOut)
{
	const auto drives = FolderLines(Kq4,
	                                {"drives/c.conf", "drives/c/GAME.EXE"},
	                                {{"drives/c.conf", "[drive]\npath = %comspec%\n"}});
	EXPECT_THAT(drives.lines,
	            ElementsAre("@Z:\\MOUNT.COM C \"/g/kq4.zip\" -root drives/c >NUL"));
	EXPECT_TRUE(AnyNoteHas(drives, "path left out"));
}
