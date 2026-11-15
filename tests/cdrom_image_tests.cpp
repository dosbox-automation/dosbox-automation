// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "dos/cdrom.h"

#include "cd_image_fixtures.h"
#include "dosbox_test_fixture.h"
#include "test_temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace Cd     = CdImageFixtures;
namespace std_fs = std::filesystem;

constexpr std::pair<Cd::Layout, const char*> CueLayouts[] = {
        {Cd::Layout::Mode1Cooked, "MODE1/2048"},
        {   Cd::Layout::Mode1Raw, "MODE1/2352"},
        {   Cd::Layout::Mode2Raw, "MODE2/2352"},
        {    Cd::Layout::Mode2Xa, "MODE2/2336"},
};

class CdromImageTest : public DOSBoxTestFixture {
protected:
	void SetUp() override
	{
		DOSBoxTestFixture::SetUp();
		tmp = TestTempDir::MakeUnique("cdrom_image_");
		ASSERT_FALSE(tmp.empty());
		iso = Cd::ReadAll(Cd::IsoNames / "joliet.iso");
		ASSERT_EQ(iso.size() % Cd::Cooked, 0u);
		ASSERT_GT(iso.size() / Cd::Cooked, 16u);
	}

	void TearDown() override
	{
		std::error_code ec = {};
		std_fs::remove_all(tmp, ec);
		DOSBoxTestFixture::TearDown();
	}

	void ExpectReadsAsTheIso(const std_fs::path& image)
	{
		CDROM_Interface_Image cd = {};
		ASSERT_TRUE(cd.SetDevice(image.string().c_str()));
		std::vector<uint8_t> sector(Cd::Cooked);
		const auto sectors = iso.size() / Cd::Cooked;
		for (size_t lba = 0; lba < sectors; ++lba) {
			ASSERT_TRUE(cd.ReadSectorsHost(sector.data(), false, lba, 1))
			        << "sector " << lba;
			const auto first = iso.begin() +
			                   static_cast<ptrdiff_t>(lba * Cd::Cooked);
			ASSERT_TRUE(std::equal(sector.begin(), sector.end(), first))
			        << "sector " << lba;
		}
	}

	std_fs::path tmp         = {};
	std::vector<uint8_t> iso = {};
};

TEST_F(CdromImageTest, EveryDataTrackLayoutOfACueReadsAsTheIso)
{
	for (const auto& [layout, mode] : CueLayouts) {
		SCOPED_TRACE(mode);
		const auto cue = Cd::WriteCueDisc(tmp, "disc", iso, layout, mode);
		ExpectReadsAsTheIso(cue);
	}
}

// Without a cue the layout is found by probing for the volume descriptor.
TEST_F(CdromImageTest, EveryDataTrackLayoutOfABareImageReadsAsTheIso)
{
	for (const auto& [layout, mode] : CueLayouts) {
		SCOPED_TRACE(mode);
		const auto image = tmp / "bare.iso";
		Cd::WriteBytes(image, Cd::Wrap(iso, layout));
		ExpectReadsAsTheIso(image);
	}
}

TEST_F(CdromImageTest, ARawReadOfAMode2XaTrackIsRefused)
{
	const auto cue = Cd::WriteCueDisc(tmp, "disc", iso, Cd::Layout::Mode2Xa, "MODE2/2336");
	CDROM_Interface_Image cd = {};
	ASSERT_TRUE(cd.SetDevice(cue.string().c_str()));
	std::vector<uint8_t> sector(Cd::Raw);
	EXPECT_FALSE(cd.ReadSectorsHost(sector.data(), true, 16, 1));
}

} // namespace
