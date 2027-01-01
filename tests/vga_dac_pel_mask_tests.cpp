// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#include "hardware/video/vga.h"

#include <cstdint>

#include <gtest/gtest.h>

#include "dosbox_test_fixture.h"
#include "hardware/port.h"
#include "ints/int10.h"

namespace {

// IMS G171 data sheet (the PS/2 VGA's DAC), "The Pixel Mask register": the
// mask ANDs the pixel address, which outside 256 colours is what the attribute
// controller sends, not the attribute itself (ada-2oiw).
class VgaDacPelMask : public DOSBoxTestFixture {
protected:
	void SetUp() override
	{
		DOSBoxTestFixture::SetUp();
		VGA_Init();
	}
	void TearDown() override
	{
		IO_WriteB(0x3c6, 0xff);
		VGA_Destroy();
		DOSBoxTestFixture::TearDown();
	}
	// The test colours are not the mode's defaults. After a program has set
	// its own palette, they must not ask the renderer to switch shaders.
	static void EnterTextMode()
	{
		INT10_SetVideoMode(0x03);
		ASSERT_EQ(vga.mode, M_TEXT);
		vga.ega_mode_with_vga_colors = true;
	}
	static void SetDacEntry(const uint8_t entry, const uint8_t red,
	                        const uint8_t green, const uint8_t blue)
	{
		IO_WriteB(0x3c8, entry);
		IO_WriteB(0x3c9, red);
		IO_WriteB(0x3c9, green);
		IO_WriteB(0x3c9, blue);
	}
	static void SetAttributePalette(const uint8_t reg, const uint8_t value)
	{
		IO_ReadB(0x3da);
		IO_WriteB(0x3c0, reg);
		IO_WriteB(0x3c0, value);
		IO_ReadB(0x3da);
		IO_WriteB(0x3c0, 0x20);
	}
	static bool ShowsRed(const uint8_t palette_idx)
	{
		const auto colour = vga.dac.palette_map[palette_idx];
		return colour.Red() == 0xff && colour.Green() == 0x55 &&
		       colour.Blue() == 0x55;
	}
};

// NSSI's RAMDAC probe writes the mask and puts FFh back; colour 8 must still
// come from DAC 38h, where palette register 8 points.
TEST_F(VgaDacPelMask, AMaskWrittenAndRestoredKeepsTheAttributeMapping)
{
	EnterTextMode();
	SetDacEntry(0x38, 0x3f, 0x15, 0x15);
	SetDacEntry(0x08, 0x15, 0x3f, 0x15);

	IO_WriteB(0x3c6, 0x0f);
	IO_WriteB(0x3c6, 0xff);

	EXPECT_TRUE(ShowsRed(8));
}

TEST_F(VgaDacPelMask, InTextModeTheMaskAppliesToTheAttributeMappedIndex)
{
	EnterTextMode();
	SetDacEntry(0x04, 0x3f, 0x15, 0x15);
	SetDacEntry(0x06, 0x15, 0x3f, 0x15);

	IO_WriteB(0x3c6, 0x0f);

	// Colour 6 is DAC 14h in text mode; 14h AND 0Fh is 04h.
	EXPECT_TRUE(ShowsRed(6));
}

TEST_F(VgaDacPelMask, APaletteRegisterWrittenUnderAMaskIsMasked)
{
	EnterTextMode();
	SetDacEntry(0x09, 0x3f, 0x15, 0x15);
	SetDacEntry(0x39, 0x15, 0x3f, 0x15);
	IO_WriteB(0x3c6, 0x0f);

	SetAttributePalette(9, 0x39);

	EXPECT_TRUE(ShowsRed(9));
}

TEST_F(VgaDacPelMask, ADacEntryWrittenUnderAMaskReachesTheColourMaskedOntoIt)
{
	EnterTextMode();
	IO_WriteB(0x3c6, 0x0f);

	SetDacEntry(0x08, 0x3f, 0x15, 0x15);

	EXPECT_TRUE(ShowsRed(8));
}

TEST_F(VgaDacPelMask, InTwoHundredFiftySixColoursThePixelIsMasked)
{
	INT10_SetVideoMode(0x13);
	ASSERT_EQ(vga.mode, M_VGA);
	SetDacEntry(0x08, 0x3f, 0x15, 0x15);
	SetDacEntry(0x38, 0x15, 0x3f, 0x15);

	IO_WriteB(0x3c6, 0x0f);
	EXPECT_TRUE(ShowsRed(0x38));

	IO_WriteB(0x3c6, 0xff);
	EXPECT_FALSE(ShowsRed(0x38));
}

// Outside 256 colours only the first sixteen entries are shown; the others
// must not pass the shader detection for a program's own palette.
TEST_F(VgaDacPelMask, InTextModeAMaskWriteRebuildsOnlyTheShownColours)
{
	EnterTextMode();
	constexpr uint8_t Unshown    = 200;
	const auto sentinel          = Bgrx8888(0x12, 0x34, 0x56);
	vga.dac.palette_map[Unshown] = sentinel;

	IO_WriteB(0x3c6, 0x0f);

	EXPECT_EQ(vga.dac.palette_map[Unshown].color, sentinel.color);
}

// A demo that goes from 256 colours back to 16 through the registers finds
// the attribute mapping again.
TEST_F(VgaDacPelMask, BackInSixteenColoursTheAttributeMappingIsShown)
{
	INT10_SetVideoMode(0x12);
	ASSERT_EQ(vga.mode, M_EGA);
	vga.ega_mode_with_vga_colors = true;
	SetDacEntry(0x38, 0x3f, 0x15, 0x15);
	SetDacEntry(0x08, 0x15, 0x3f, 0x15);

	VGA_SetMode(M_VGA);
	VGA_SetMode(M_EGA);

	EXPECT_TRUE(ShowsRed(8));
}

} // namespace
