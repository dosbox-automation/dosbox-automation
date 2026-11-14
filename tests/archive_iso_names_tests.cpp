// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#include "dos/archive/iso_names.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "dos/archive/shadow_sanitizer.h"
#include "test_temp_dir.h"

#if defined(__linux__)
#include <cerrno>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

namespace fs = std::filesystem;

using ArchiveMount::IsoPathOfExtent;

// Built by make_isos.py; extents and sizes as `isoinfo -l` lists them.
const fs::path Discs = fs::path("tests/files/archives/iso-names");

constexpr uint32_t ShortSize   = 219;
constexpr uint32_t LongestSize = 225;
constexpr uint32_t LongSize    = 216;
constexpr uint32_t FolderSize  = 222;

constexpr int64_t SectorSize = 2048;
constexpr int64_t PvdOffset  = 16 * SectorSize;
// ECMA-119 8.4.18: the root directory record sits at byte 156 of the PVD.
constexpr int64_t RootRecord = PvdOffset + 156;

std::vector<char> ReadAll(const fs::path& path)
{
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}

void PutLe32(std::vector<char>& bytes, const int64_t offset, const uint32_t value)
{
	for (int i = 0; i < 4; ++i) {
		bytes.at(static_cast<size_t>(offset + i)) = static_cast<char>(
		        (value >> (8 * i)) & 0xff);
	}
}

uint32_t GetLe32(const std::vector<char>& bytes, const int64_t offset)
{
	uint32_t value = 0;
	for (int i = 0; i < 4; ++i) {
		value |= static_cast<uint32_t>(static_cast<uint8_t>(
		                 bytes.at(static_cast<size_t>(offset + i))))
		      << (8 * i);
	}
	return value;
}

class IsoNamesTest : public ::testing::Test {
protected:
	fs::path tmp = TestTempDir::MakeUnique("iso_names_");

	void TearDown() override
	{
		std::error_code ec = {};
		fs::remove_all(tmp, ec);
	}

	fs::path Write(const std::string& name, const std::vector<char>& bytes) const
	{
		const auto path = tmp / name;
		std::ofstream(path, std::ios::binary)
		        .write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
		return path;
	}
};

TEST_F(IsoNamesTest, APrimaryOnlyDiscGivesThePrimaryNamesWithoutTheVersion)
{
	const auto disc = Discs / "primary.iso";
	EXPECT_EQ(IsoPathOfExtent(disc, 26, ShortSize), "SHORT.ZIP");
	EXPECT_EQ(IsoPathOfExtent(disc, 28, LongestSize), "ADVENT/A_VERY_L.ZIP");
	EXPECT_EQ(IsoPathOfExtent(disc, 29, LongSize), "ADVENT/LONG_GAM.ZIP");
	EXPECT_EQ(IsoPathOfExtent(disc, 27, FolderSize), "LONG_FOL/GAME.ZIP");
}

TEST_F(IsoNamesTest, AJolietDiscGivesTheJolietNames)
{
	const auto disc = Discs / "joliet.iso";
	EXPECT_EQ(IsoPathOfExtent(disc, 34, ShortSize), "SHORT.ZIP");
	EXPECT_EQ(IsoPathOfExtent(disc, 37, LongSize), "ADVENT/Long Game Name.zip");
	EXPECT_EQ(IsoPathOfExtent(disc, 35, FolderSize), "Long Folder/Game.zip");
	// Joliet's 64 characters cut the extension off, as libarchive reads it.
	EXPECT_EQ(IsoPathOfExtent(disc, 36, LongestSize),
	          "ADVENT/A Very Long Game Name That Runs Well Past The Joliet Limit Of 64");
}

TEST_F(IsoNamesTest, RockRidgeNamesWinOverJoliet)
{
	const auto disc = Discs / "rockridge.iso";
	EXPECT_EQ(IsoPathOfExtent(disc, 35, ShortSize), "SHORT.ZIP");
	EXPECT_EQ(IsoPathOfExtent(disc, 38, LongSize), "ADVENT/Long Game Name.zip");
	EXPECT_EQ(IsoPathOfExtent(disc, 36, FolderSize), "Long Folder/Game.zip");
	EXPECT_EQ(IsoPathOfExtent(disc, 37, LongestSize),
	          "ADVENT/A Very Long Game Name That Runs Well Past The Joliet "
	          "Limit Of 64.zip");
}

TEST_F(IsoNamesTest, TheSizeMustMatchTheExtent)
{
	EXPECT_EQ(IsoPathOfExtent(Discs / "joliet.iso", 34, ShortSize + 1), std::nullopt);
}

TEST_F(IsoNamesTest, AnExtentNoFileStartsAtFindsNothing)
{
	EXPECT_EQ(IsoPathOfExtent(Discs / "joliet.iso", 100, ShortSize), std::nullopt);
}

TEST_F(IsoNamesTest, ADirectoryIsNeverTheAnswer)
{
	auto bytes        = ReadAll(Discs / "primary.iso");
	const auto extent = GetLe32(bytes, RootRecord + 2);
	const auto size   = GetLe32(bytes, RootRecord + 10);
	EXPECT_EQ(IsoPathOfExtent(Discs / "primary.iso", extent, size), std::nullopt);
}

TEST_F(IsoNamesTest, AMissingImageFindsNothing)
{
	EXPECT_EQ(IsoPathOfExtent(tmp / "none.iso", 26, ShortSize), std::nullopt);
}

TEST_F(IsoNamesTest, ATruncatedImageFindsNothing)
{
	auto bytes = ReadAll(Discs / "joliet.iso");
	bytes.resize(static_cast<size_t>(PvdOffset + SectorSize));
	EXPECT_EQ(IsoPathOfExtent(Write("short.iso", bytes), 34, ShortSize),
	          std::nullopt);
}

TEST_F(IsoNamesTest, AnImageWithoutAPrimaryDescriptorFindsNothing)
{
	auto bytes = ReadAll(Discs / "primary.iso");
	std::fill_n(bytes.begin() + PvdOffset, 6, '\0');
	EXPECT_EQ(IsoPathOfExtent(Write("nopvd.iso", bytes), 26, ShortSize),
	          std::nullopt);
}

TEST_F(IsoNamesTest, ARootDirectoryPastTheEndFindsNothing)
{
	auto bytes = ReadAll(Discs / "primary.iso");
	PutLe32(bytes, RootRecord + 2, 0x7fffffff);
	EXPECT_EQ(IsoPathOfExtent(Write("far.iso", bytes), 26, ShortSize), std::nullopt);
}

TEST_F(IsoNamesTest, AnOversizedRootDirectoryFindsNothing)
{
	auto bytes = ReadAll(Discs / "primary.iso");
	PutLe32(bytes, RootRecord + 10, 0xfffff800);
	EXPECT_EQ(IsoPathOfExtent(Write("huge.iso", bytes), 26, ShortSize), std::nullopt);
}

// A folder whose record points back at the root must not walk forever.
TEST_F(IsoNamesTest, AFolderLoopEndsTheWalk)
{
	auto bytes        = ReadAll(Discs / "primary.iso");
	const auto root   = GetLe32(bytes, RootRecord + 2);
	const auto dir    = bytes.begin() + root * SectorSize;
	const std::string name = "ADVENT";
	const auto at = std::search(dir, dir + SectorSize, name.begin(), name.end());
	ASSERT_NE(at, dir + SectorSize);
	// ECMA-119 9.1: the identifier starts at byte 33 of its record.
	const auto record = (at - bytes.begin()) - 33;
	PutLe32(bytes, record + 2, root);
	EXPECT_EQ(IsoPathOfExtent(Write("loop.iso", bytes), 9999, ShortSize), std::nullopt);
	EXPECT_EQ(IsoPathOfExtent(Write("loop2.iso", bytes), 26, ShortSize), "SHORT.ZIP");
}

// A zero record length mid-sector would stall a walk that trusts it.
TEST_F(IsoNamesTest, AZeroLengthRecordSkipsToTheNextSector)
{
	auto bytes      = ReadAll(Discs / "primary.iso");
	const auto root = GetLe32(bytes, RootRecord + 2);
	const auto dir  = static_cast<size_t>(root * SectorSize);
	const auto dot_length = static_cast<uint8_t>(bytes.at(dir));
	const auto dotdot_length = static_cast<uint8_t>(bytes.at(dir + dot_length));
	bytes.at(dir + dot_length + dotdot_length) = '\0';
	EXPECT_EQ(IsoPathOfExtent(Write("zero.iso", bytes), 26, ShortSize), std::nullopt);
}

void Patch(std::vector<char>& bytes, const std::string& from, const std::string& to)
{
	ASSERT_EQ(from.size(), to.size());
	const auto at = std::search(bytes.begin(), bytes.end(), from.begin(), from.end());
	ASSERT_NE(at, bytes.end()) << from;
	ASSERT_EQ(std::search(at + 1, bytes.end(), from.begin(), from.end()),
	          bytes.end());
	std::copy(to.begin(), to.end(), at);
}

std::string Utf16Be(const std::string& ascii)
{
	std::string out = {};
	for (const auto c : ascii) {
		out += '\0';
		out += c;
	}
	return out;
}

// libarchive 3.8.10 keeps a trailing dot of a Joliet name (parse_file_info,
// the trim is under #if 0).
TEST_F(IsoNamesTest, AJolietNameEndingInADotKeepsTheDot)
{
	auto bytes = ReadAll(Discs / "joliet.iso");
	Patch(bytes, Utf16Be("SHORT.ZIP"), Utf16Be("SHORTZIP."));
	EXPECT_EQ(IsoPathOfExtent(Write("dot.iso", bytes), 34, ShortSize),
	          "SHORTZIP.");
}

// A name off the disc becomes a host path component.
TEST_F(IsoNamesTest, ANameWithASlashGivesNoPath)
{
	auto bytes = ReadAll(Discs / "joliet.iso");
	Patch(bytes, Utf16Be("SHORT.ZIP"), Utf16Be("SHO/T.ZIP"));
	EXPECT_EQ(IsoPathOfExtent(Write("slash.iso", bytes), 34, ShortSize),
	          std::nullopt);
}

TEST_F(IsoNamesTest, ARockRidgeParentNameGivesNoPath)
{
	auto bytes = ReadAll(Discs / "rockridge.iso");
	// RRIP 4.1.4: NM flag 4 is the parent directory.
	Patch(bytes,
	      std::string("NM\x0e\x01\x00SHORT.ZIP", 14),
	      std::string("NM\x0e\x01\x04SHORT.ZIP", 14));
	EXPECT_EQ(IsoPathOfExtent(Write("parent.iso", bytes), 35, ShortSize),
	          std::nullopt);
}

// RRIP 4.1.5: the ninth level sits in rr_moved; a CL record stands in its
// place, and libarchive lists the folder there.
TEST_F(IsoNamesTest, ARelocatedRockRidgeFolderIsNamedWhereItStood)
{
	EXPECT_EQ(IsoPathOfExtent(Discs / "deep.iso", 34, 216),
	          "one/two/three/four/five/six/seven/eight/Deep Game.zip");
}

// Every directory of this disc is the same 8 MB of records pointing at each
// other, shifted by a sector: the walk must stop on its budget, not the disc.
TEST_F(IsoNamesTest, AFanOutOfOverlappingDirectoriesEndsWithinTheBudget)
{
	auto bytes        = ReadAll(Discs / "joliet.iso");
	const auto region = static_cast<uint32_t>(bytes.size() / SectorSize);
	constexpr uint32_t Sectors = 4096;
	constexpr int Record       = 36;
	// Room behind the region, so every shifted directory can be read whole.
	bytes.resize(static_cast<size_t>(region + 2 * Sectors) * SectorSize, '\0');
	uint32_t next = 0;
	for (uint32_t sector = 0; sector < Sectors; ++sector) {
		const auto base = static_cast<int64_t>(region + sector) * SectorSize;
		for (int at = 0; at + Record <= SectorSize; at += Record) {
			const auto record = base + at;
			bytes.at(static_cast<size_t>(record)) = static_cast<char>(
			        Record);
			PutLe32(bytes, record + 2, region + (next++ % Sectors));
			PutLe32(bytes, record + 10, Sectors * SectorSize);
			bytes.at(static_cast<size_t>(record + 25)) = '\x02';
			bytes.at(static_cast<size_t>(record + 32)) = '\x02';
			bytes.at(static_cast<size_t>(record + 34)) = 'A';
		}
	}
	// The Joliet root moves into the region: the supplementary descriptor
	// is the first type 2 after the primary one.
	auto svd = PvdOffset + SectorSize;
	while (bytes.at(static_cast<size_t>(svd)) != '\x02') {
		svd += SectorSize;
	}
	PutLe32(bytes, svd + 156 + 2, region);
	PutLe32(bytes, svd + 156 + 10, Sectors * SectorSize);
	EXPECT_EQ(IsoPathOfExtent(Write("fan.iso", bytes), 1, 1), std::nullopt);
}

#if defined(__linux__)
// The walk in a child whose address space may grow by `extra` bytes; false
// when it cannot finish there (std::bad_alloc ends the child).
bool WalksWithinMemory(const fs::path& disc, const uint64_t extra)
{
	const pid_t child = fork();
	if (child == 0) {
		uint64_t pages = 0;
		std::ifstream("/proc/self/statm") >> pages;
		const auto size = pages * static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
		const rlimit cap = {size + extra, size + extra};
		setrlimit(RLIMIT_AS, &cap);
		// Ends here: the parent judges the exit code, gtest in the child
		// must not run on.
		try {
			_exit(IsoPathOfExtent(disc, 1, 1) ? 2 : 0);
		} catch (...) {
			_exit(3);
		}
	}
	int status = 0;
	pid_t done = -1;
	do {
		done = waitpid(child, &status, 0);
	} while (done < 0 && errno == EINTR);
	return child > 0 && done == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
#endif

// 63 nested folders under 110-character names, the last holding 60000
// folders: a walk that copied the whole path into each would hold about
// 1.25 GB; one that keeps each folder once holds about 25 MB.
TEST_F(IsoNamesTest, ADeepWideDiscIsWalkedWithoutCopyingItsPaths)
{
#if !defined(__linux__)
	GTEST_SKIP() << "the address space cap is set with setrlimit on Linux";
#endif
	if (ArchiveHelper::ShadowSanitizer) {
		GTEST_SKIP() << "a sanitizer build reserves more than the cap allows";
	}
	auto bytes      = ReadAll(Discs / "joliet.iso");
	const auto base = static_cast<uint32_t>(bytes.size() / SectorSize);
	constexpr uint32_t Depth   = 63;
	constexpr uint32_t Wide    = 60000;
	constexpr int Record       = 254;
	constexpr int PerSector    = SectorSize / Record;
	constexpr uint32_t Sectors = (Wide + PerSector - 1) / PerSector;
	bytes.resize(static_cast<size_t>(base + Depth + Sectors) * SectorSize, '\0');
	const auto put = [&](const int64_t at, const uint32_t to, const uint32_t to_size) {
		bytes.at(static_cast<size_t>(at)) = static_cast<char>(Record);
		PutLe32(bytes, at + 2, to);
		PutLe32(bytes, at + 10, to_size);
		bytes.at(static_cast<size_t>(at + 25)) = '\x02';
		bytes.at(static_cast<size_t>(at + 32)) = static_cast<char>(220);
		for (int i = 0; i < 110; ++i) {
			bytes.at(static_cast<size_t>(at + 33 + 2 * i)) = '\x4e';
			bytes.at(static_cast<size_t>(at + 33 + 2 * i + 1)) = '\0';
		}
	};
	for (uint32_t level = 0; level + 1 < Depth; ++level) {
		put(static_cast<int64_t>(base + level) * SectorSize,
		    base + level + 1,
		    SectorSize);
	}
	put(static_cast<int64_t>(base + Depth - 1) * SectorSize,
	    base + Depth,
	    Sectors * SectorSize);
	for (uint32_t k = 0; k < Wide; ++k) {
		const auto at = static_cast<int64_t>(base + Depth + k / PerSector) *
		                        SectorSize +
		                (k % PerSector) * Record;
		put(at, 0x10000000 + k, SectorSize);
	}
	auto svd = PvdOffset + SectorSize;
	while (bytes.at(static_cast<size_t>(svd)) != '\x02') {
		svd += SectorSize;
	}
	PutLe32(bytes, svd + 156 + 2, base);
	PutLe32(bytes, svd + 156 + 10, SectorSize);
#if defined(__linux__)
	EXPECT_TRUE(WalksWithinMemory(Write("deepwide.iso", bytes), uint64_t{512} << 20));
#endif
}

} // namespace
