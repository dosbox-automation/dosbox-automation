// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
// INT 21h subfunctions a program may call with any value (ada-khl2). The
// answers follow MS-DOS 4.0's $GetExtCntry (GETSET.ASM): an unknown
// subfunction is error 1 with CF set, never the end of the engine.

#include "dos/dos.h"

#include "cpu/registers.h"
#include "dosbox_test_fixture.h"
#include "hardware/memory.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>

namespace {

constexpr uint16_t PspParas        = 0x0010;
constexpr uint16_t StackTop        = 0x0100;
constexpr uint16_t StackParas      = 0x0020;
constexpr uint16_t DataParas       = 0x1001; // one segment and the byte after
constexpr uint16_t InvalidFunction = 1;

class Int21SubfunctionTest : public DOSBoxTestFixture {
protected:
	void SetUp() override
	{
		DOSBoxTestFixture::SetUp();
		// Without a program, blocks of PSP 0 count as free and the
		// handler would store the caller's stack in segment 0.
		previous_psp = dos.psp();
		dos.psp(MCB_DOS);
		uint16_t paras = PspParas;
		ASSERT_TRUE(DOS_AllocateMemory(&psp_seg, &paras));
		DOS_MCB(psp_seg - 1).SetPSPSeg(psp_seg);
		DOS_PSP(psp_seg).MakeNew(PspParas);
		dos.psp(psp_seg);
		paras = StackParas;
		ASSERT_TRUE(DOS_AllocateMemory(&stack_seg, &paras));
		paras = DataParas;
		ASSERT_TRUE(DOS_AllocateMemory(&data_seg, &paras));
		ASSERT_NE(stack_seg, data_seg);
	}

	void TearDown() override
	{
		DOS_FreeMemory(data_seg);
		DOS_FreeMemory(stack_seg);
		dos.psp(previous_psp);
		DOS_FreeMemory(psp_seg);
		DOSBoxTestFixture::TearDown();
	}

	// As the callback runs it: the caller's flags sit in the IRET frame.
	bool CallInt21AndReadCarry()
	{
		SegSet16(ss, stack_seg);
		reg_sp = StackTop;
		real_writew(stack_seg, StackTop + 4, 0x0202);
		DOS_21Handler();
		return (real_readw(stack_seg, StackTop + 4) & FLAG_CF) != 0;
	}

	void Poke(const uint16_t offset, const std::string& bytes)
	{
		for (size_t i = 0; i < bytes.size(); ++i) {
			real_writeb(data_seg,
			            static_cast<uint16_t>(offset + i),
			            static_cast<uint8_t>(bytes[i]));
		}
	}

	std::string Peek(const uint16_t offset, const size_t count)
	{
		std::string bytes = {};
		for (size_t i = 0; i < count; ++i) {
			bytes.push_back(static_cast<char>(
			        real_readb(data_seg,
			                   static_cast<uint16_t>(offset + i))));
		}
		return bytes;
	}

	// The first byte past the data segment, one paragraph into the next.
	uint8_t ByteAfterSegment()
	{
		return real_readb(static_cast<uint16_t>(data_seg + 0x1000), 0);
	}

	uint16_t previous_psp = 0;
	uint16_t psp_seg      = 0;
	uint16_t stack_seg    = 0;
	uint16_t data_seg     = 0;
};

} // namespace

TEST_F(Int21SubfunctionTest, AnUnknownCountryInfoCallAnswersInvalidFunction)
{
	for (const uint8_t subfunction :
	     {0x00, 0x08, 0x1F, 0x24, 0x7F, 0xA0, 0xA1, 0xA2, 0xA3, 0xFF}) {
		reg_ax = static_cast<uint16_t>(0x6500 | subfunction);
		reg_cx = 0x29;
		SegSet16(es, data_seg);
		reg_di = 0;
		EXPECT_TRUE(CallInt21AndReadCarry()) << int{subfunction};
		EXPECT_EQ(reg_ax, InvalidFunction) << int{subfunction};
	}
}

TEST_F(Int21SubfunctionTest, ABufferBelowFiveBytesAnswersTheErrorInAx)
{
	reg_ax = 0x6501;
	reg_cx = 4;
	SegSet16(es, data_seg);
	reg_di = 0;
	EXPECT_TRUE(CallInt21AndReadCarry());
	EXPECT_EQ(reg_ax, InvalidFunction);
}

TEST_F(Int21SubfunctionTest, TheYesNoCheckAnswersFromTheBuiltInTable)
{
	const struct {
		char character;
		uint16_t answer;
	} cases[] = {
	        { 'Y', 1},
                { 'y', 1},
                { 'N', 0},
                { 'n', 0},
                { 'J', 2},
                {'\0', 2}
        };
	for (const auto& c : cases) {
		reg_ax = 0x6523;
		reg_dx = static_cast<uint8_t>(c.character);
		EXPECT_FALSE(CallInt21AndReadCarry()) << c.character;
		EXPECT_EQ(reg_ax, c.answer) << c.character;
	}
}

// LODSB in MS-DOS wraps SI inside DS; nothing past the segment is touched.
TEST_F(Int21SubfunctionTest, ACountedStringWrapsInsideItsSegment)
{
	Poke(0xFFFE, "ab");
	Poke(0x0000, "cd");
	real_writeb(static_cast<uint16_t>(data_seg + 0x1000), 0, 'e');
	reg_ax = 0x6521;
	SegSet16(ds, data_seg);
	reg_dx = 0xFFFE;
	reg_cx = 4;
	EXPECT_FALSE(CallInt21AndReadCarry());
	EXPECT_EQ(Peek(0xFFFE, 2), "AB");
	EXPECT_EQ(Peek(0x0000, 2), "CD");
	EXPECT_EQ(ByteAfterSegment(), 'e');
}

TEST_F(Int21SubfunctionTest, TheLongestCountedStringIsCapitalized)
{
	for (uint32_t offset = 0; offset <= 0xFFFF; ++offset) {
		real_writeb(data_seg, static_cast<uint16_t>(offset), 'a');
	}
	reg_ax = 0x6521;
	SegSet16(ds, data_seg);
	reg_dx = 0;
	reg_cx = 0xFFFF;
	EXPECT_FALSE(CallInt21AndReadCarry());
	EXPECT_EQ(Peek(0x0000, 1), "A");
	EXPECT_EQ(Peek(0xFFFE, 2), "Aa");
}

TEST_F(Int21SubfunctionTest, AnAsciizStringPast1024BytesIsCapitalized)
{
	Poke(0x0000, std::string(2000, 'a') + std::string(1, '\0'));
	reg_ax = 0x6522;
	SegSet16(ds, data_seg);
	reg_dx = 0;
	EXPECT_FALSE(CallInt21AndReadCarry());
	EXPECT_EQ(Peek(0x0000, 2000), std::string(2000, 'A'));
}

// Real DOS would loop forever; here that would stop the emulation thread.
TEST_F(Int21SubfunctionTest, AnAsciizStringWithoutANulStopsAfterOneSegment)
{
	for (uint32_t offset = 0; offset <= 0xFFFF; ++offset) {
		real_writeb(data_seg, static_cast<uint16_t>(offset), 'a');
	}
	real_writeb(static_cast<uint16_t>(data_seg + 0x1000), 0, 'e');
	reg_ax = 0x6522;
	SegSet16(ds, data_seg);
	reg_dx = 0x8000;
	EXPECT_FALSE(CallInt21AndReadCarry());
	EXPECT_EQ(Peek(0x0000, 1), "A");
	EXPECT_EQ(Peek(0xFFFF, 1), "A");
	EXPECT_EQ(ByteAfterSegment(), 'e');
}

TEST_F(Int21SubfunctionTest, AnUnknownSerialNumberCallAnswersInvalidFunction)
{
	reg_ax = 0x6902;
	reg_bx = 0;
	EXPECT_TRUE(CallInt21AndReadCarry());
	EXPECT_EQ(reg_ax, InvalidFunction);
}

// Function 05h writes DL through handle 4 as MS-DOS 4.0's
// $STD_PRINTER_OUTPUT (CPMIO2.ASM) does, so a redirected PRN receives it.
namespace {

class CapturePrinter final : public DOS_Device {
public:
	explicit CapturePrinter(std::string& sink) : sink(sink)
	{
		SetName("TESTPRN");
	}
	bool Read(uint8_t* /*data*/, uint16_t* size) override
	{
		*size = 0;
		return true;
	}
	bool Write(uint8_t* data, uint16_t* size) override
	{
		sink.append(reinterpret_cast<const char*>(data), *size);
		return true;
	}
	bool Seek(uint32_t* pos, uint32_t /*type*/) override
	{
		*pos = 0;
		return true;
	}
	void Close() override {}
	uint16_t GetInformation() override
	{
		return 0x80A0;
	}

private:
	std::string& sink;
};

} // namespace

TEST_F(Int21SubfunctionTest, APrintedCharacterGoesToTheStandardPrinterHandle)
{
	std::string printed = {};
	auto* const device  = new CapturePrinter(printed);
	DOS_AddDevice(device);
	uint16_t handle = 0;
	ASSERT_TRUE(DOS_OpenFile("TESTPRN", OPEN_READWRITE, &handle));
	ASSERT_TRUE(DOS_ForceDuplicateEntry(handle, STDPRN));
	DOS_CloseFile(handle);

	for (const char c : {'A', '\r', '\n'}) {
		reg_ah = 0x05;
		reg_dl = static_cast<uint8_t>(c);
		CallInt21AndReadCarry();
	}
	EXPECT_EQ(printed, "A\r\n");

	DOS_CloseFile(STDPRN);
	DOS_DelDevice(device);
}

TEST_F(Int21SubfunctionTest, PrintingWithoutAPrinterHandleReturns)
{
	ASSERT_EQ(DOS_PSP(psp_seg).GetFileHandle(STDPRN), 0xff);
	reg_ah = 0x05;
	reg_dl = 'A';
	CallInt21AndReadCarry();
	EXPECT_EQ(DOS_PSP(psp_seg).GetFileHandle(STDPRN), 0xff);
}

// Function 53h per the reported version: MS-DOS 4.0's $SETDPB (MISC.ASM),
// 2.0's (GETSET.ASM) for 2.x, 2.0's arithmetic on RBIL's DOS 3 fields for 3.x.
namespace {

constexpr uint16_t BpbOffset = 0x0100;
constexpr uint16_t DpbOffset = 0x0200;
constexpr uint8_t Untouched  = 0xAA;
constexpr uint16_t DpbSize   = 0x40;

struct Bpb {
	uint16_t bytes_per_sector   = 512;
	uint8_t sectors_per_cluster = 1;
	uint16_t reserved_sectors   = 1;
	uint8_t fat_count           = 2;
	uint16_t root_entries       = 224;
	uint16_t total_sectors      = 2880;
	uint8_t media               = 0xF0;
	uint16_t fat_sectors        = 9;
	uint32_t big_total_sectors  = 0;
};

} // namespace

class Int21SetDpbTest : public Int21SubfunctionTest {
protected:
	void SetUp() override
	{
		Int21SubfunctionTest::SetUp();
		saved_version = dos.version;
	}
	void TearDown() override
	{
		dos.version = saved_version;
		Int21SubfunctionTest::TearDown();
	}

	void BuildDpb(const Bpb& bpb, const uint8_t major, const uint8_t minor)
	{
		dos.version.major = major;
		dos.version.minor = minor;
		for (uint16_t i = 0; i < 0x20; ++i) {
			real_writeb(data_seg, static_cast<uint16_t>(BpbOffset + i), 0);
		}
		real_writew(data_seg, BpbOffset + 0x00, bpb.bytes_per_sector);
		real_writeb(data_seg, BpbOffset + 0x02, bpb.sectors_per_cluster);
		real_writew(data_seg, BpbOffset + 0x03, bpb.reserved_sectors);
		real_writeb(data_seg, BpbOffset + 0x05, bpb.fat_count);
		real_writew(data_seg, BpbOffset + 0x06, bpb.root_entries);
		real_writew(data_seg, BpbOffset + 0x08, bpb.total_sectors);
		real_writeb(data_seg, BpbOffset + 0x0A, bpb.media);
		real_writew(data_seg, BpbOffset + 0x0B, bpb.fat_sectors);
		real_writed(data_seg, BpbOffset + 0x15, bpb.big_total_sectors);
		for (uint16_t i = 0; i < DpbSize; ++i) {
			real_writeb(data_seg,
			            static_cast<uint16_t>(DpbOffset + i),
			            Untouched);
		}
		reg_ah = 0x53;
		SegSet16(ds, data_seg);
		reg_si = BpbOffset;
		SegSet16(es, data_seg);
		reg_bp = DpbOffset;
		CallInt21AndReadCarry();
	}

	uint8_t DpbByte(const uint16_t offset)
	{
		return real_readb(data_seg,
		                  static_cast<uint16_t>(DpbOffset + offset));
	}
	uint16_t DpbWord(const uint16_t offset)
	{
		return real_readw(data_seg,
		                  static_cast<uint16_t>(DpbOffset + offset));
	}
	void ExpectUntouched(const uint16_t first, const uint16_t last)
	{
		for (uint16_t offset = first; offset <= last; ++offset) {
			EXPECT_EQ(DpbByte(offset), Untouched) << "offset " << offset;
		}
	}

	DOS_Version saved_version = {};
};

// A 1.44 MB diskette: 14 root directory sectors, data from sector 33,
// 2847 clusters.
TEST_F(Int21SetDpbTest, ADos4DpbIsBuiltFromTheBpb)
{
	BuildDpb(Bpb{}, 5, 0);
	ExpectUntouched(0x00, 0x01);
	EXPECT_EQ(DpbWord(0x02), 512);
	EXPECT_EQ(DpbByte(0x04), 0);
	EXPECT_EQ(DpbByte(0x05), 0);
	EXPECT_EQ(DpbWord(0x06), 1);
	EXPECT_EQ(DpbByte(0x08), 2);
	EXPECT_EQ(DpbWord(0x09), 224);
	EXPECT_EQ(DpbWord(0x0B), 33);
	EXPECT_EQ(DpbWord(0x0D), 2848);
	EXPECT_EQ(DpbWord(0x0F), 9);
	EXPECT_EQ(DpbWord(0x11), 19);
	ExpectUntouched(0x13, 0x16);
	EXPECT_EQ(DpbByte(0x17), 0xF0);
	ExpectUntouched(0x18, 0x1C);
	EXPECT_EQ(DpbWord(0x1D), 0x0000);
	EXPECT_EQ(DpbWord(0x1F), 0xFFFF);
	ExpectUntouched(0x21, DpbSize - 1);
}

// 64 MB with four sectors a cluster: the sector count lives in the DWORD
// at 15h, and (131072 - 289) / 4 + 1 clusters.
TEST_F(Int21SetDpbTest, ADos4DiskAbove32MbCountsItsClustersFromTheBigTotal)
{
	Bpb bpb                 = {};
	bpb.sectors_per_cluster = 4;
	bpb.root_entries        = 512;
	bpb.total_sectors       = 0;
	bpb.media               = 0xF8;
	bpb.fat_sectors         = 128;
	bpb.big_total_sectors   = 131072;
	BuildDpb(bpb, 4, 0);
	EXPECT_EQ(DpbByte(0x04), 3);
	EXPECT_EQ(DpbByte(0x05), 2);
	EXPECT_EQ(DpbWord(0x0B), 289);
	EXPECT_EQ(DpbWord(0x0D), 32696);
	EXPECT_EQ(DpbWord(0x0F), 128);
	EXPECT_EQ(DpbWord(0x11), 257);
	EXPECT_EQ(DpbByte(0x17), 0xF8);
}

TEST_F(Int21SetDpbTest, ADos3DpbHasAByteForTheFatSize)
{
	BuildDpb(Bpb{}, 3, 30);
	ExpectUntouched(0x00, 0x01);
	EXPECT_EQ(DpbWord(0x02), 512);
	EXPECT_EQ(DpbWord(0x0B), 33);
	EXPECT_EQ(DpbWord(0x0D), 2848);
	EXPECT_EQ(DpbByte(0x0F), 9);
	EXPECT_EQ(DpbWord(0x10), 19);
	ExpectUntouched(0x12, 0x15);
	EXPECT_EQ(DpbByte(0x16), 0xF0);
	ExpectUntouched(0x17, 0x1B);
	EXPECT_EQ(DpbWord(0x1C), 0x0000);
	EXPECT_EQ(DpbWord(0x1E), 0xFFFF);
	ExpectUntouched(0x20, DpbSize - 1);
}

TEST_F(Int21SetDpbTest, ADos2DpbStartsInTheRootAndKeepsItsPath)
{
	BuildDpb(Bpb{}, 2, 10);
	EXPECT_EQ(DpbWord(0x0D), 2848);
	EXPECT_EQ(DpbByte(0x0F), 9);
	EXPECT_EQ(DpbWord(0x10), 19);
	EXPECT_EQ(DpbByte(0x16), 0xF0);
	EXPECT_EQ(DpbWord(0x1C), 0x0000);
	ExpectUntouched(0x1E, DpbSize - 1);
}

// MS-DOS 4.0 writes only the FAT count and the tail for a drive without
// FATs; the maximum cluster is the sector size plus one there.
TEST_F(Int21SetDpbTest, ADos4BpbWithoutFatsLeavesTheFatFieldsAlone)
{
	Bpb bpb       = {};
	bpb.fat_count = 0;
	BuildDpb(bpb, 5, 0);
	EXPECT_EQ(DpbWord(0x02), 512);
	ExpectUntouched(0x04, 0x07);
	EXPECT_EQ(DpbByte(0x08), 0);
	ExpectUntouched(0x09, 0x0C);
	EXPECT_EQ(DpbWord(0x0D), 513);
	ExpectUntouched(0x0F, 0x1C);
	EXPECT_EQ(DpbWord(0x1D), 0x0000);
	EXPECT_EQ(DpbWord(0x1F), 0xFFFF);
}

// MS-DOS hangs on zero sectors a cluster (RBIL); the engine returns.
TEST_F(Int21SetDpbTest, ZeroSectorsPerClusterReturns)
{
	Bpb bpb                 = {};
	bpb.sectors_per_cluster = 0;
	BuildDpb(bpb, 5, 0);
	EXPECT_EQ(DpbByte(0x04), 0xFF);
	EXPECT_EQ(DpbByte(0x05), 8);
}

// Below 32 bytes a sector holds no directory entry and MS-DOS divides by
// zero; the engine stops after the root entry count.
TEST_F(Int21SetDpbTest, ASectorTooSmallForADirectoryEntryStopsTheFill)
{
	Bpb bpb              = {};
	bpb.bytes_per_sector = 16;
	BuildDpb(bpb, 5, 0);
	EXPECT_EQ(DpbWord(0x02), 16);
	EXPECT_EQ(DpbWord(0x09), 224);
	ExpectUntouched(0x0B, DpbSize - 1);
}
