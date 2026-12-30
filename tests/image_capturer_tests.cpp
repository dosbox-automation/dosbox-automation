// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
// In host-rate presentation a present can come before the frame end that
// names the file, so a rendered capture waits for that frame end (ada-z9yp).

#include "capture/image/image_capturer.h"

#include "capture/capture.h"
#include "config/setup.h"
#include "dosbox_test_fixture.h"
#include "test_temp_dir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <system_error>

namespace {

TEST(ImageCapturer, ARenderedRequestWaitsForTheFrameThatNamesIt)
{
	ImageCapturer capturer = {};
	capturer.RequestRenderedCapture();
	EXPECT_TRUE(capturer.IsCaptureRequested());
	EXPECT_FALSE(capturer.IsRenderedCaptureRequested());
}

TEST(ImageCapturer, AGroupedRenderedRequestWaitsForTheFrameThatNamesIt)
{
	ImageCapturer capturer("rendered");
	capturer.RequestGroupedCapture();
	EXPECT_TRUE(capturer.IsCaptureRequested());
	EXPECT_FALSE(capturer.IsRenderedCaptureRequested());
}

// No capture folder was set up, so the frame end cannot name a file.
TEST(ImageCapturer, ARequestWhoseFileCannotBeNamedIsDropped)
{
	ImageCapturer capturer = {};
	capturer.RequestRenderedCapture();
	capturer.MaybeCaptureImage(RenderedImage{});
	EXPECT_FALSE(capturer.IsRenderedCaptureRequested());
	EXPECT_FALSE(capturer.IsCaptureRequested());
}

class ImageCapturerFolderTest : public DOSBoxTestFixture {
protected:
	std::filesystem::path dir = {};

	void SetUp() override
	{
		DOSBoxTestFixture::SetUp();
		dir = TestTempDir::MakeUnique("image_capturer_");
		ASSERT_FALSE(dir.empty());
		set_section_property_value("capture", "capture_dir", dir.string());
		CAPTURE_Init();
	}

	void TearDown() override
	{
		CAPTURE_Destroy();
		DOSBoxTestFixture::TearDown();
		std::error_code ec = {};
		std::filesystem::remove_all(dir, ec);
	}
};

TEST_F(ImageCapturerFolderTest, ARenderedRequestIsDueOnceTheFrameNamedIt)
{
	ImageCapturer capturer("upscaled");
	capturer.RequestRenderedCapture();
	capturer.MaybeCaptureImage(RenderedImage{});
	EXPECT_TRUE(capturer.IsRenderedCaptureRequested());
}

TEST_F(ImageCapturerFolderTest, AGroupedRenderedRequestIsDueOnceTheFrameNamedIt)
{
	ImageCapturer capturer("rendered");
	capturer.RequestGroupedCapture();
	capturer.MaybeCaptureImage(RenderedImage{});
	EXPECT_TRUE(capturer.IsRenderedCaptureRequested());
}

} // namespace
