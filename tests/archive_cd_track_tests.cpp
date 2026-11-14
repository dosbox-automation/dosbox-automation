// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#include "dos/archive/cd_track.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "cd_image_fixtures.h"
#include "dos/archive/iso_names.h"
#include "test_temp_dir.h"

namespace {

namespace fs = std::filesystem;

using ArchiveMount::CdDataTrack;
using ArchiveMount::CookedTrack;
using ArchiveMount::CueDataTrack;
using ArchiveMount::ImageDataTrack;
using ArchiveMount::IsoPathOfExtent;

using namespace CdImageFixtures;

const fs::path Discs = IsoNames;

class CdTrackTest : public ::testing::Test {
protected:
	fs::path tmp                = TestTempDir::MakeUnique("cd_track_");
	std::vector<uint8_t> joliet = ReadAll(Discs / "joliet.iso");
	int64_t joliet_sectors      = static_cast<int64_t>(joliet.size()) / Cooked;

	void TearDown() override
	{
		std::error_code ec = {};
		fs::remove_all(tmp, ec);
	}

	fs::path Write(const std::string& name, const std::vector<uint8_t>& bytes) const
	{
		const auto path = tmp / name;
		std::ofstream(path, std::ios::binary)
		        .write(reinterpret_cast<const char*>(bytes.data()),
		               static_cast<std::streamsize>(bytes.size()));
		return path;
	}

	fs::path Cue(const std::string& name, const std::string& text) const
	{
		const auto path = tmp / name;
		std::ofstream(path, std::ios::binary) << text;
		return path;
	}

	fs::path OneTrackCue(const Layout layout, const std::string& mode) const
	{
		Write("disc.bin", Wrap(joliet, layout));
		return Cue("disc.cue",
		           "FILE \"disc.bin\" BINARY\n  TRACK 01 " + mode +
		                   "\n    INDEX 01 00:00:00\n");
	}

	std::vector<uint8_t> CookedBytes(const CdDataTrack& track) const
	{
		const CookedTrack cooked(track);
		std::vector<uint8_t> all(static_cast<size_t>(cooked.Size()));
		// Odd chunks cross every sector boundary at a different place.
		constexpr size_t Chunk = 1000;
		for (size_t at = 0; at < all.size(); at += Chunk) {
			const auto length = std::min(Chunk, all.size() - at);
			if (!cooked.Read(static_cast<int64_t>(at),
			                 std::span<uint8_t>(all.data() + at, length))) {
				return {};
			}
		}
		return all;
	}
};

TEST_F(CdTrackTest, AMode1RawCueNamesItsBinAndLayout)
{
	const auto track = CueDataTrack(OneTrackCue(Layout::Mode1Raw, "MODE1/2352"));
	ASSERT_TRUE(track);
	EXPECT_EQ(track->file, tmp / "disc.bin");
	EXPECT_EQ(track->first_byte, 0);
	EXPECT_EQ(track->sector_size, Raw);
	EXPECT_EQ(track->data_offset, 16);
	EXPECT_EQ(track->sectors, joliet_sectors);
}

TEST_F(CdTrackTest, AMode2RawCueReadsItsDataAfterTheSubheader)
{
	const auto track = CueDataTrack(OneTrackCue(Layout::Mode2Raw, "MODE2/2352"));
	ASSERT_TRUE(track);
	EXPECT_EQ(track->sector_size, Raw);
	EXPECT_EQ(track->data_offset, 24);
}

TEST_F(CdTrackTest, AMode2XaCueReadsItsDataAtByteEight)
{
	const auto track = CueDataTrack(OneTrackCue(Layout::Mode2Xa, "MODE2/2336"));
	ASSERT_TRUE(track);
	EXPECT_EQ(track->sector_size, Xa);
	EXPECT_EQ(track->data_offset, 8);
}

TEST_F(CdTrackTest, ACookedMode1CueReadsItsSectorsWhole)
{
	const auto track = CueDataTrack(OneTrackCue(Layout::Mode1Cooked, "MODE1/2048"));
	ASSERT_TRUE(track);
	EXPECT_EQ(track->sector_size, Cooked);
	EXPECT_EQ(track->data_offset, 0);
}

TEST_F(CdTrackTest, EveryLayoutCooksBackToTheIsoItWasWrappedFrom)
{
	for (const auto& [layout, mode] :
	     {std::pair{Layout::Mode1Raw, "MODE1/2352"},
	      std::pair{Layout::Mode2Raw, "MODE2/2352"},
	      std::pair{Layout::Mode2Xa, "MODE2/2336"},
	      std::pair{Layout::Mode1Cooked, "MODE1/2048"}}) {
		const auto track = CueDataTrack(OneTrackCue(layout, mode));
		ASSERT_TRUE(track) << mode;
		EXPECT_EQ(CookedBytes(*track), joliet) << mode;
	}
}

TEST_F(CdTrackTest, AMixedModeDiscEndsTheDataTrackBeforeTheAudio)
{
	auto bin = Wrap(joliet, Layout::Mode1Raw);
	const auto tone = Tone(150);
	bin.insert(bin.end(), tone.begin(), tone.end());
	Write("mixed.bin", bin);
	const auto data_end = joliet_sectors;
	const auto cue = Cue("mixed.cue",
	                     "FILE \"mixed.bin\" BINARY\n"
	                     "  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n"
	                     "  TRACK 02 AUDIO\n    INDEX 00 00:02:38\n    INDEX 01 00:03:38\n");
	ASSERT_EQ(data_end, 188) << "the INDEX lines above assume 188 data sectors";
	const auto track = CueDataTrack(cue);
	ASSERT_TRUE(track);
	EXPECT_EQ(track->sectors, data_end);
	EXPECT_EQ(CookedBytes(*track), joliet);
}

// A PREGAP directive names a gap the bin does not hold; INDEX 00 one it does.
TEST_F(CdTrackTest, APregapDirectiveIsNotInTheBin)
{
	Write("gap.bin", Wrap(joliet, Layout::Mode1Raw));
	const auto track = CueDataTrack(Cue("gap.cue",
	                                    "FILE \"gap.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	                                    "    PREGAP 00:02:00\n    INDEX 01 00:00:00\n"));
	ASSERT_TRUE(track);
	EXPECT_EQ(track->first_byte, 0);
	EXPECT_EQ(CookedBytes(*track), joliet);
}

TEST_F(CdTrackTest, AnIndexZeroGapIsInTheBin)
{
	auto bin = std::vector<uint8_t>(size_t{150} * Raw, 0);
	const auto data = Wrap(joliet, Layout::Mode1Raw);
	bin.insert(bin.end(), data.begin(), data.end());
	Write("gap0.bin", bin);
	const auto track = CueDataTrack(Cue("gap0.cue",
	                                    "FILE \"gap0.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	                                    "    INDEX 00 00:00:00\n    INDEX 01 00:02:00\n"));
	ASSERT_TRUE(track);
	EXPECT_EQ(track->first_byte, int64_t{150} * Raw);
	EXPECT_EQ(CookedBytes(*track), joliet);
}

TEST_F(CdTrackTest, ARedumpCueNamesTheDataTracksOwnBin)
{
	Write("Disc (Track 01).bin", Wrap(joliet, Layout::Mode1Raw));
	Write("Disc (Track 02).bin", Tone(150));
	const auto cue = Cue("Disc.cue",
	                     "FILE \"Disc (Track 01).bin\" BINARY\n"
	                     "  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n"
	                     "FILE \"Disc (Track 02).bin\" BINARY\n"
	                     "  TRACK 02 AUDIO\n    INDEX 00 00:00:00\n    INDEX 01 00:01:00\n");
	const auto track = CueDataTrack(cue);
	ASSERT_TRUE(track);
	EXPECT_EQ(track->file, tmp / "Disc (Track 01).bin");
	EXPECT_EQ(CookedBytes(*track), joliet);
}

TEST_F(CdTrackTest, TheFirstDataTrackIsTakenAfterLeadingAudio)
{
	auto bin = Tone(75);
	const auto data = Wrap(joliet, Layout::Mode1Raw);
	bin.insert(bin.end(), data.begin(), data.end());
	Write("audio-first.bin", bin);
	const auto cue = Cue("audio-first.cue",
	                     "FILE \"audio-first.bin\" BINARY\n"
	                     "  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n"
	                     "  TRACK 02 MODE1/2352\n    INDEX 01 00:01:00\n");
	const auto track = CueDataTrack(cue);
	ASSERT_TRUE(track);
	EXPECT_EQ(track->first_byte, int64_t{75} * Raw);
	EXPECT_EQ(CookedBytes(*track), joliet);
}

TEST_F(CdTrackTest, AFileOutsideTheCuesFolderIsRefused)
{
	Write("disc.bin", Wrap(joliet, Layout::Mode1Raw));
	fs::create_directories(tmp / "sub");
	for (const std::string& name :
	     {std::string("../disc.bin"), std::string("sub/../disc.bin"),
	      (tmp / "disc.bin").string(), std::string("sub\\disc.bin"),
	      std::string("C:\\disc.bin")}) {
		const auto cue = Cue("sub/odd.cue",
		                     "FILE \"" + name +
		                             "\" BINARY\n  TRACK 01 MODE1/2352\n"
		                             "    INDEX 01 00:00:00\n");
		EXPECT_FALSE(CueDataTrack(cue)) << name;
	}
}

// The CD layer's rule (CdCompanion, ada-it53): a path from the ripper's
// machine counts by its last part, looked up beside the cue.
TEST_F(CdTrackTest, ARippersPathInAFileLineIsTakenByItsLastPart)
{
	Write("disc.bin", Wrap(joliet, Layout::Mode1Raw));
	for (const std::string& name : {std::string("C:\\RIPS\\DISC.BIN"),
	                                std::string("D:/rips/disc.bin")}) {
		const auto track = CueDataTrack(Cue("rip.cue",
		                                    "FILE \"" + name +
		                                            "\" BINARY\n  TRACK 01 MODE1/2352\n"
		                                            "    INDEX 01 00:00:00\n"));
		ASSERT_TRUE(track) << name;
		EXPECT_EQ(fs::canonical(track->file), fs::canonical(tmp / "disc.bin")) << name;
	}
}

TEST_F(CdTrackTest, ADotNamedBinIsRefused)
{
	Write(".disc.bin", Wrap(joliet, Layout::Mode1Raw));
	EXPECT_FALSE(CueDataTrack(Cue("dot.cue",
	                              "FILE \".disc.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	                              "    INDEX 01 00:00:00\n")));
}

// Cue sheets written on Windows often name the bin in another case.
TEST_F(CdTrackTest, ABinNamedInAnotherCaseIsFoundWhenOnlyOneMatches)
{
	Write("game.bin", Wrap(joliet, Layout::Mode1Raw));
	const auto cue = Cue("GAME.CUE",
	                     "FILE \"GAME.BIN\" BINARY\n  TRACK 01 MODE1/2352\n"
	                     "    INDEX 01 00:00:00\n");
	const auto track = CueDataTrack(cue);
	ASSERT_TRUE(track);
	// A case-insensitive file system holds one file under both names.
	if (fs::exists(tmp / "GAME.BIN")) {
		return;
	}
	EXPECT_EQ(track->file, tmp / "game.bin");
	Write("Game.Bin", Wrap(joliet, Layout::Mode1Raw));
	EXPECT_FALSE(CueDataTrack(cue)) << "two files match without regard to case";
}

// The policy judges the cue's folder; a link would lead out of it.
TEST_F(CdTrackTest, ABinThatIsALinkIsRefused)
{
	fs::create_directories(tmp / "elsewhere");
	fs::create_directories(tmp / "disc");
	Write("elsewhere/real.bin", Wrap(joliet, Layout::Mode1Raw));
	std::error_code ec = {};
	fs::create_symlink(tmp / "elsewhere" / "real.bin", tmp / "disc" / "game.bin", ec);
	if (ec) {
		GTEST_SKIP() << "this host cannot create a link: " << ec.message();
	}
	const auto cue = Cue("disc/game.cue",
	                     "FILE \"game.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	                     "    INDEX 01 00:00:00\n");
	EXPECT_FALSE(CueDataTrack(cue));
	EXPECT_FALSE(CueDataTrack(Cue("disc/GAME2.CUE",
	                              "FILE \"GAME.BIN\" BINARY\n  TRACK 01 MODE1/2352\n"
	                              "    INDEX 01 00:00:00\n")))
	        << "nor through the lookup without regard to case";
}

TEST_F(CdTrackTest, AMissingBinIsRefused)
{
	EXPECT_FALSE(CueDataTrack(Cue("lost.cue",
	                              "FILE \"lost.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	                              "    INDEX 01 00:00:00\n")));
}

TEST_F(CdTrackTest, AnAudioOnlyCueHasNoDataTrack)
{
	Write("music.bin", Tone(150));
	EXPECT_FALSE(CueDataTrack(Cue("music.cue",
	                              "FILE \"music.bin\" BINARY\n  TRACK 01 AUDIO\n"
	                              "    INDEX 01 00:00:00\n")));
}

TEST_F(CdTrackTest, AnUnknownModeOrGarbageIsRefused)
{
	Write("disc.bin", Wrap(joliet, Layout::Mode1Raw));
	EXPECT_FALSE(CueDataTrack(Cue("odd.cue",
	                              "FILE \"disc.bin\" BINARY\n  TRACK 01 MODE9/1234\n"
	                              "    INDEX 01 00:00:00\n")));
	EXPECT_FALSE(CueDataTrack(Cue("junk.cue", "\x01\x02 not a cue at all\n")));
	EXPECT_FALSE(CueDataTrack(Cue("empty.cue", "")));
	EXPECT_FALSE(CueDataTrack(tmp / "none.cue"));
}

TEST_F(CdTrackTest, ADataTrackRunningPastItsBinIsRefused)
{
	Write("short.bin", Wrap(joliet, Layout::Mode1Raw));
	EXPECT_FALSE(CueDataTrack(Cue("long.cue",
	                              "FILE \"short.bin\" BINARY\n"
	                              "  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n"
	                              "  TRACK 02 AUDIO\n    INDEX 01 70:00:00\n")));
}

TEST_F(CdTrackTest, AnOversizedCueIsNotRead)
{
	Write("disc.bin", Wrap(joliet, Layout::Mode1Raw));
	std::string text = "FILE \"disc.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	                   "    INDEX 01 00:00:00\n";
	// Short lines, so only the size cap can refuse it.
	while (text.size() <= 70 * 1024) {
		text += "REM padding\n";
	}
	EXPECT_FALSE(CueDataTrack(Cue("huge.cue", text)));
}

// The cue parser's regex recurses per character; a long line must never
// reach it.
TEST_F(CdTrackTest, ALongCueLineIsRefusedBeforeTheParser)
{
	Write("disc.bin", Wrap(joliet, Layout::Mode1Raw));
	EXPECT_FALSE(CueDataTrack(Cue("file.cue",
	                              "FILE \"" + std::string(60000, 'a') +
	                                      "\" BINARY\n  TRACK 01 MODE1/2352\n"
	                                      "    INDEX 01 00:00:00\n")));
	EXPECT_FALSE(CueDataTrack(Cue("index.cue",
	                              "FILE \"disc.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	                              "    INDEX 01 " +
	                                      std::string(60000, '0') + ":00:00\n")));
}

TEST_F(CdTrackTest, ANulByteInACueIsRefused)
{
	Write("disc.bin", Wrap(joliet, Layout::Mode1Raw));
	std::string text =
	        "FILE \"disc.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	        "    INDEX 01 00:00:00\n";
	text += std::string(1, '\0') + "\n";
	EXPECT_FALSE(CueDataTrack(Cue("nul.cue", text)));
}

// Red Book MSF: seconds below 60, frames below 75.
TEST_F(CdTrackTest, AnIndexOutsideTheCdClockIsRefused)
{
	Write("disc.bin", Wrap(joliet, Layout::Mode1Raw));
	const std::string head =
	        "FILE \"disc.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	        "    INDEX 01 00:00:00\n  TRACK 02 AUDIO\n    INDEX 01 ";
	EXPECT_FALSE(CueDataTrack(Cue("frames.cue", head + "00:00:99\n")));
	EXPECT_FALSE(CueDataTrack(Cue("seconds.cue", head + "00:61:00\n")));
	EXPECT_FALSE(CueDataTrack(Cue("minutes.cue", head + "999999:00:00\n")));
	EXPECT_TRUE(CueDataTrack(Cue("fine.cue", head + "00:01:74\n")));
}

// Lines at the limit reach the parser and come back refused, not crashed.
TEST_F(CdTrackTest, LinesAtTheLimitReachTheParser)
{
	Write("disc.bin", Wrap(joliet, Layout::Mode1Raw));
	const std::string file = "FILE \"" + std::string(512 - 14, 'a') + "\" BINARY";
	ASSERT_EQ(file.size(), 512u);
	EXPECT_FALSE(CueDataTrack(
	        Cue("file.cue",
	            file + "\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n")));
	const std::string index = "INDEX 01 " + std::string(512 - 15, '9') + ":00:00";
	ASSERT_EQ(index.size(), 512u);
	EXPECT_FALSE(CueDataTrack(Cue("index.cue",
	                              "FILE \"disc.bin\" BINARY\n  TRACK 01 MODE1/2352\n" +
	                                      index + "\n")));
	const std::string remark = "REM " + std::string(512 - 4, 'x');
	ASSERT_EQ(remark.size(), 512u);
	EXPECT_TRUE(CueDataTrack(Cue("remark.cue",
	                             remark + "\nFILE \"disc.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	                                      "    INDEX 01 00:00:00\n")));
}

// Red Book: a disc holds at most 99 tracks; a cue past that is refused
// before any of its files is looked up.
TEST_F(CdTrackTest, AFileOrTrackCountPastACdIsRefused)
{
	Write("disc.bin", Wrap(joliet, Layout::Mode1Raw));
	const std::string track = "  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n";
	std::string files       = {};
	for (int i = 0; i < 100; ++i) {
		files += "FILE \"disc.bin\" BINARY\n" + track;
	}
	EXPECT_FALSE(CueDataTrack(Cue("files.cue", files)));
	std::string tracks = "FILE \"disc.bin\" BINARY\n" + track;
	for (int i = 2; i <= 100; ++i) {
		tracks += "  TRACK " + std::to_string(i) + " AUDIO\n    INDEX 01 00:02:" +
		          std::to_string(10 + i % 60) + "\n";
	}
	EXPECT_FALSE(CueDataTrack(Cue("tracks.cue", tracks)));

	// Exactly 99 is a disc: the data track and 98 audio tracks behind it.
	auto bin = Wrap(joliet, Layout::Mode1Raw);
	bin.resize(size_t{400} * Raw, 0);
	Write("full.bin", bin);
	std::string full = "FILE \"full.bin\" BINARY\n" + track;
	for (int i = 2; i <= 99; ++i) {
		const int sector = 200 + i;
		char msf[16]     = {};
		std::snprintf(msf, sizeof(msf), "%02d:%02d:%02d", sector / 4500, sector / 75 % 60, sector % 75);
		full += "  TRACK " + std::to_string(i) + " AUDIO\n    INDEX 01 " + msf + "\n";
	}
	EXPECT_TRUE(CueDataTrack(Cue("full.cue", full)));
}

// 99:59:74 of 2352-byte sectors is all a cue can address; a larger bin is
// refused before the track arithmetic, which counts sectors in int.
TEST_F(CdTrackTest, ABinLargerThanACdIsRefused)
{
	Write("huge.bin", Wrap(joliet, Layout::Mode1Raw));
	fs::resize_file(tmp / "huge.bin", uint64_t{450001} * Raw);
	EXPECT_FALSE(CueDataTrack(Cue("huge.cue",
	                              "FILE \"huge.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	                              "    INDEX 01 00:00:00\n")));
}

// A bin long enough that 00:60:00 lies inside it: only the clock refuses.
TEST_F(CdTrackTest, ASecondsFieldPastTheClockIsRefused)
{
	auto bin = Wrap(joliet, Layout::Mode1Raw);
	bin.resize(size_t{4700} * Raw, 0);
	Write("long.bin", bin);
	EXPECT_FALSE(CueDataTrack(
	        Cue("seconds.cue",
	            "FILE \"long.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	            "    INDEX 01 00:00:00\n  TRACK 02 AUDIO\n    INDEX 01 00:60:00\n")));
}

// Behind an audio track the start stays positive: only the pregap check
// refuses this.
TEST_F(CdTrackTest, AnIndexZeroAfterIndexOneBehindAudioIsRefused)
{
	auto bin        = std::vector<uint8_t>(size_t{300} * Raw, 0);
	const auto data = Wrap(joliet, Layout::Mode1Raw);
	bin.insert(bin.end(), data.begin(), data.end());
	Write("mixed.bin", bin);
	EXPECT_FALSE(CueDataTrack(
	        Cue("back.cue",
	            "FILE \"mixed.bin\" BINARY\n  TRACK 01 AUDIO\n"
	            "    INDEX 01 00:00:00\n  TRACK 02 MODE1/2352\n"
	            "    INDEX 01 00:04:00\n    INDEX 00 00:04:10\n")));
}

TEST_F(CdTrackTest, AnIndexZeroAfterIndexOneIsRefused)
{
	// A volume descriptor also in sector 6, where the shifted read lands:
	// with the start checks gone, the volume check alone would take this cue.
	auto iso = joliet;
	std::copy_n(iso.begin() + 16 * Cooked, Cooked, iso.begin() + 6 * Cooked);
	Write("disc.bin", Wrap(iso, Layout::Mode1Raw));
	EXPECT_FALSE(CueDataTrack(
	        Cue("back.cue",
	            "FILE \"disc.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	            "    INDEX 00 00:00:10\n    INDEX 01 00:00:00\n")));
}

TEST_F(CdTrackTest, ACueWhoseDataTrackHoldsNoIsoVolumeIsRefused)
{
	Write("blank.bin",
	      Wrap(std::vector<uint8_t>(40 * Cooked, 0), Layout::Mode1Raw));
	EXPECT_FALSE(CueDataTrack(Cue("blank.cue",
	                              "FILE \"blank.bin\" BINARY\n  TRACK 01 MODE1/2352\n"
	                              "    INDEX 01 00:00:00\n")));
}

TEST_F(CdTrackTest, AnImageIsProbedForEachLayout)
{
	const auto plain = ImageDataTrack(Discs / "joliet.iso");
	ASSERT_TRUE(plain);
	EXPECT_EQ(plain->sector_size, Cooked);
	EXPECT_EQ(plain->data_offset, 0);

	for (const auto& [layout, size, offset] :
	     {std::tuple{Layout::Mode1Raw, Raw, 16},
	      std::tuple{Layout::Mode2Raw, Raw, 24},
	      std::tuple{Layout::Mode2Xa, Xa, 8}}) {
		const auto raw = ImageDataTrack(Write("raw.iso", Wrap(joliet, layout)));
		ASSERT_TRUE(raw) << offset;
		EXPECT_EQ(raw->sector_size, size);
		EXPECT_EQ(raw->data_offset, offset);
		EXPECT_EQ(CookedBytes(*raw), joliet) << offset;
	}
}

TEST_F(CdTrackTest, AFileWithoutAVolumeDescriptorIsNoImage)
{
	EXPECT_FALSE(ImageDataTrack(Write("noise.iso", std::vector<uint8_t>(64 * 1024, 0x5a))));
	EXPECT_FALSE(ImageDataTrack(Write("tiny.iso", std::vector<uint8_t>(100, 0))));
	EXPECT_FALSE(ImageDataTrack(tmp / "none.iso"));
}

TEST_F(CdTrackTest, TheCookedViewRefusesReadsOutsideTheTrack)
{
	const auto track = ImageDataTrack(Discs / "joliet.iso");
	ASSERT_TRUE(track);
	const CookedTrack cooked(*track);
	std::vector<uint8_t> buffer(16);
	EXPECT_FALSE(cooked.Read(-1, buffer));
	EXPECT_FALSE(cooked.Read(cooked.Size() - 8, buffer));
	EXPECT_TRUE(cooked.Read(cooked.Size() - 16, buffer));
}

TEST_F(CdTrackTest, NamesComeThroughTheCookedViewOfAnyLayout)
{
	const auto track = CueDataTrack(OneTrackCue(Layout::Mode2Xa, "MODE2/2336"));
	ASSERT_TRUE(track);
	EXPECT_EQ(IsoPathOfExtent(CookedTrack(*track), 37, 216), "ADVENT/Long Game Name.zip");
	EXPECT_EQ(IsoPathOfExtent(CookedTrack(*track), 34, 219), "SHORT.ZIP");
}

} // namespace
