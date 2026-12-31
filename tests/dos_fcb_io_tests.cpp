// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#include "dos/dos.h"
#include "dos/dos_system.h"
#include "dos/drives.h"
#include "dosbox_test_fixture.h"
#include "hardware/memory.h"
#include "misc/cross.h"
#include "test_temp_dir.h"

namespace {

// INT 21h AH=14h/21h/27h and 15h/22h/28h return codes in AL.
constexpr uint8_t FcbSuccess   = 0;
constexpr uint8_t FcbNoData    = 1;
constexpr uint8_t FcbWriteFail = 1;

constexpr uint8_t DriveC       = 2;
constexpr uint8_t FcbDriveC    = 3;
constexpr uint16_t FcbA        = 0x00;
constexpr uint16_t FcbB        = 0x40;
constexpr uint16_t FcbTemplate = 0x80;
constexpr uint16_t DtaOffset   = 0x100;
constexpr uint16_t DtaSize     = 0x100;
constexpr uint8_t DtaFill      = 0xaa;
constexpr int FcbBytes         = 37;

class DosFcbIoTest : public DOSBoxTestFixture {
protected:
	void SetUp() override
	{
		DOSBoxTestFixture::SetUp();
		tmp = TestTempDir::MakeUnique("fcbio_");
		ASSERT_FALSE(tmp.empty());
		auto local = std::make_shared<localDrive>(
		        (tmp.string() + CROSS_FILESPLIT).c_str(),
		        512,
		        32,
		        32765,
		        16000,
		        0xf8,
		        false,
		        true);
		previous_c        = Drives.at(DriveC);
		previous_drive    = DOS_GetDefaultDrive();
		Drives.at(DriveC) = std::move(local);
		seg               = DOS_GetMemory(0x20);
		old_dta           = dos.dta();
		dos.dta(RealMake(seg, DtaOffset));
		FillDta();
	}
	void TearDown() override
	{
		for (const auto handle : opened) {
			if (handle < DOS_FILES && Files[handle]) {
				DOS_CloseFile(handle, true);
			}
		}
		dos.dta(old_dta);
		DOS_SetDefaultDrive(previous_drive);
		Drives.at(DriveC)  = previous_c;
		std::error_code ec = {};
		std::filesystem::remove_all(tmp, ec);
		DOSBoxTestFixture::TearDown();
	}

	void WriteHost(const std::string& name, const std::string& bytes) const
	{
		std::ofstream out(tmp / name, std::ios::binary);
		out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
		ASSERT_TRUE(out.good()) << name;
	}
	std::string ReadHost(const std::string& name) const
	{
		std::ifstream in(tmp / name, std::ios::binary);
		return {std::istreambuf_iterator<char>(in), {}};
	}
	// The shell's CON and a game's own data file are opened through a
	// handle, not an FCB.
	uint8_t OpenByHandle(const char* dos_name, const uint8_t mode)
	{
		uint16_t entry = 0;
		EXPECT_TRUE(DOS_OpenFile(dos_name, mode, &entry, true)) << dos_name;
		opened.push_back(static_cast<uint8_t>(entry));
		return static_cast<uint8_t>(entry);
	}
	void MakeFcb(const uint16_t at, const char* name8, const char* ext3) const
	{
		DOS_FCB fcb(seg, at);
		fcb.Create(false);
		fcb.SetName(FcbDriveC, name8, ext3);
	}
	void MakeExtendedFcb(const uint16_t at, const char* name8, const char* ext3) const
	{
		DOS_FCB fcb(seg, at);
		fcb.Create(true);
		fcb.SetName(FcbDriveC, name8, ext3);
	}
	bool OpenFcb(const uint16_t at)
	{
		if (!DOS_FCBOpen(seg, at)) {
			return false;
		}
		opened.push_back(HandleByte(at));
		return true;
	}
	uint8_t HandleByte(const uint16_t at) const
	{
		DOS_FCB fcb(seg, at);
		uint8_t handle    = 0;
		uint16_t rec_size = 0;
		fcb.GetSeqData(handle, rec_size);
		return handle;
	}
	// A game that reads after its open failed leaves this state.
	void SetHandleByte(const uint16_t at, const uint8_t handle) const
	{
		DOS_FCB fcb(seg, at);
		uint8_t old_handle = 0;
		uint16_t rec_size  = 0;
		fcb.GetSeqData(old_handle, rec_size);
		fcb.SetSeqData(handle, rec_size);
	}
	void SetRecordSize(const uint16_t at, const uint16_t rec_size) const
	{
		DOS_FCB fcb(seg, at);
		uint8_t handle   = 0;
		uint16_t ignored = 0;
		fcb.GetSeqData(handle, ignored);
		fcb.SetSeqData(handle, rec_size);
	}
	// AH=17h: the new name sits 16 bytes into the FCB.
	void MakeRenameFcb(const uint16_t at, const char* old8, const char* old3,
	                   const char* new8, const char* new3) const
	{
		MakeFcb(at, old8, old3);
		DOS_FCB new_name(seg, static_cast<uint16_t>(at + 16), false);
		new_name.SetName(FcbDriveC, new8, new3);
	}
	static int SlotsInUse()
	{
		int used = 0;
		for (const auto& file : Files) {
			used += file ? 1 : 0;
		}
		return used;
	}
	void CopyFcb(const uint16_t from, const uint16_t to) const
	{
		std::array<uint8_t, FcbBytes> bytes = {};
		MEM_BlockRead(PhysicalMake(seg, from), bytes.data(), bytes.size());
		MEM_BlockWrite(PhysicalMake(seg, to), bytes.data(), bytes.size());
	}
	void Rename(const uint16_t at, const char* name8, const char* ext3) const
	{
		MEM_BlockWrite(PhysicalMake(seg, at + 1), name8, 8);
		MEM_BlockWrite(PhysicalMake(seg, at + 9), ext3, 3);
	}
	uint8_t BlockRead(const uint16_t at, const uint32_t record, uint16_t& count) const
	{
		DOS_FCB fcb(seg, at);
		fcb.SetRandom(record);
		return DOS_FCBRandomRead(seg, at, &count, false);
	}
	uint8_t BlockWrite(const uint16_t at, const uint32_t record,
	                   uint16_t& count) const
	{
		DOS_FCB fcb(seg, at);
		fcb.SetRandom(record);
		return DOS_FCBRandomWrite(seg, at, &count, false);
	}
	void FillDta(const uint8_t value = DtaFill) const
	{
		std::vector<uint8_t> fill(DtaSize, value);
		MEM_BlockWrite(PhysicalMake(seg, DtaOffset), fill.data(), fill.size());
	}
	std::string Dta(const int length) const
	{
		std::string bytes(static_cast<size_t>(length), '\0');
		MEM_BlockRead(PhysicalMake(seg, DtaOffset), bytes.data(), bytes.size());
		return bytes;
	}
	bool DtaUntouched() const
	{
		return Dta(DtaSize) ==
		       std::string(DtaSize, static_cast<char>(DtaFill));
	}

	std::filesystem::path tmp             = {};
	std::shared_ptr<DOS_Drive> previous_c = {};
	std::vector<uint8_t> opened           = {};
	uint16_t seg                          = 0;
	RealPt old_dta                        = 0;
	uint8_t previous_drive                = 0;
};

// Master Miner (GitHub #22): the open fails, the FCB keeps its zero handle
// byte, and the block read took the data of whatever file sat in slot 0.
TEST_F(DosFcbIoTest, AReadAfterAFailedOpenGivesNoDataAndLeavesOtherFilesAlone)
{
	WriteHost("DECOY.DAT", std::string(128, 'W'));
	const auto decoy = OpenByHandle("C:\\DECOY.DAT", OPEN_READ);
	MakeFcb(FcbA, "MISSING ", "DAT");
	ASSERT_FALSE(DOS_FCBOpen(seg, FcbA));
	SetHandleByte(FcbA, decoy);

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbNoData);
	EXPECT_EQ(count, 0);
	EXPECT_TRUE(DtaUntouched());
}

TEST_F(DosFcbIoTest, ASequentialReadAfterAFailedOpenGivesNoData)
{
	WriteHost("DECOY.DAT", std::string(128, 'W'));
	const auto decoy = OpenByHandle("C:\\DECOY.DAT", OPEN_READ);
	MakeFcb(FcbA, "MISSING ", "DAT");
	ASSERT_FALSE(DOS_FCBOpen(seg, FcbA));
	SetHandleByte(FcbA, decoy);

	EXPECT_EQ(DOS_FCBRead(seg, FcbA, 0), FcbNoData);
	EXPECT_TRUE(DtaUntouched());
}

TEST_F(DosFcbIoTest, AWriteAfterAFailedOpenWritesNothingIntoAnotherFile)
{
	WriteHost("DECOY.DAT", "keep");
	const auto decoy = OpenByHandle("C:\\DECOY.DAT", OPEN_READWRITE);
	MakeFcb(FcbA, "MISSING ", "DAT");
	ASSERT_FALSE(DOS_FCBOpen(seg, FcbA));
	SetHandleByte(FcbA, decoy);
	FillDta('X');

	uint16_t count = 1;
	EXPECT_EQ(BlockWrite(FcbA, 0, count), FcbWriteFail);
	EXPECT_EQ(count, 0);
	DOS_CloseFile(decoy, true);
	EXPECT_EQ(ReadHost("DECOY.DAT"), "keep");
}

// AH=28h with CX=0 sets the file size to the random record's position.
TEST_F(DosFcbIoTest, ASizeChangeAfterAFailedOpenLeavesAnotherFileWhole)
{
	WriteHost("DECOY.DAT", "keep");
	const auto decoy = OpenByHandle("C:\\DECOY.DAT", OPEN_READWRITE);
	MakeFcb(FcbA, "MISSING ", "DAT");
	ASSERT_FALSE(DOS_FCBOpen(seg, FcbA));
	SetHandleByte(FcbA, decoy);

	uint16_t count = 0;
	EXPECT_EQ(BlockWrite(FcbA, 0, count), FcbWriteFail);
	DOS_CloseFile(decoy, true);
	EXPECT_EQ(ReadHost("DECOY.DAT"), "keep");
}

TEST_F(DosFcbIoTest, ACloseAfterAFailedOpenLeavesAnotherFileOpen)
{
	WriteHost("DECOY.DAT", "keep");
	const auto decoy = OpenByHandle("C:\\DECOY.DAT", OPEN_READ);
	MakeFcb(FcbA, "MISSING ", "DAT");
	ASSERT_FALSE(DOS_FCBOpen(seg, FcbA));
	SetHandleByte(FcbA, decoy);

	DOS_FCBClose(seg, FcbA);
	EXPECT_TRUE(Files[decoy]);
}

// FCBRegen has nothing to rebuild from when DOS never opened the FCB; the
// read stops at the FCB's own file size of 0.
TEST_F(DosFcbIoTest, AnFcbNeverOpenedReadsNothingEvenWhenItsFileExists)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	MakeFcb(FcbA, "A       ", "DAT");
	SetHandleByte(FcbA, 0xff);
	SetRecordSize(FcbA, 128);

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbNoData);
	EXPECT_EQ(count, 0);
	EXPECT_TRUE(DtaUntouched());
	opened.push_back(HandleByte(FcbA));
}

TEST_F(DosFcbIoTest, AnFcbIgnoresTheHandleOfAnotherFcbsFile)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	WriteHost("B.DAT", std::string(128, 'B'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	MakeFcb(FcbB, "B       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbB));
	SetHandleByte(FcbB, HandleByte(FcbA));

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbB, 0, count), FcbSuccess);
	EXPECT_EQ(count, 1);
	EXPECT_EQ(Dta(128), std::string(128, 'B'));
	opened.push_back(HandleByte(FcbB));
}

// FCBRegen rebuilds the file from the cluster in the reserved bytes and only
// copies the new name, so the opened file stays.
TEST_F(DosFcbIoTest, NewNameBytesAfterTheOpenKeepTheOpenedFile)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	WriteHost("B.DAT", std::string(128, 'B'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	Rename(FcbA, "B       ", "DAT");

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'A'));
}

TEST_F(DosFcbIoTest, ARenamedCopyOfAClosedFcbReadsTheOpenedFile)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	CopyFcb(FcbA, FcbB);
	Rename(FcbB, "MISSING ", "DAT");

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbB, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'A'));
	opened.push_back(HandleByte(FcbB));
}

// CheckFCB compares fcb_l_drive, the drive of the open, not the drive byte.
TEST_F(DosFcbIoTest, AnotherDefaultDriveLeavesAClosedFcbOnItsDrive)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	mem_writeb(PhysicalMake(seg, FcbA), 0);
	DOS_SetDefaultDrive(25);

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'A'));
	opened.push_back(HandleByte(FcbA));
}

// FCBRegen rebuilds the file from the FCB's reserved bytes and leaves the
// record size and position the program set.
TEST_F(DosFcbIoTest, AReadAfterCloseKeepsTheRecordSizeAndPosition)
{
	std::string bytes(256, '\0');
	for (int i = 0; i < 256; ++i) {
		bytes[static_cast<size_t>(i)] = static_cast<char>(i);
	}
	WriteHost("A.DAT", bytes);
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	SetRecordSize(FcbA, 64);
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 2, count), FcbSuccess);
	EXPECT_EQ(count, 1);
	EXPECT_EQ(Dta(64), bytes.substr(128, 64));
	opened.push_back(HandleByte(FcbA));
}

// A copy kept from before a close still names the freed slot; a handle open
// took that slot since.
TEST_F(DosFcbIoTest, AStaleHandleDoesNotReachTheFileThatTookItsSlot)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	WriteHost("DECOY.DAT", std::string(128, 'W'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	const auto slot = HandleByte(FcbA);
	CopyFcb(FcbA, FcbB);
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	const auto decoy = OpenByHandle("C:\\DECOY.DAT", OPEN_READ);
	ASSERT_EQ(decoy, slot);

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbB, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'A'));
	opened.push_back(HandleByte(FcbB));
}

TEST_F(DosFcbIoTest, AChangedDirectoryLeavesAClosedFcbOnItsFile)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	ASSERT_TRUE(DOS_MakeDir("C:\\SUB"));
	ASSERT_TRUE(DOS_ChangeDir("C:\\SUB"));

	uint16_t count    = 1;
	const auto result = BlockRead(FcbA, 0, count);
	DOS_ChangeDir("C:\\");
	EXPECT_EQ(result, FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'A'));
	opened.push_back(HandleByte(FcbA));
}

TEST_F(DosFcbIoTest, AnotherProcessReadsTheFileThroughTheSameSlot)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	const auto first_psp = dos.psp();
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	const auto slot = HandleByte(FcbA);

	for (int i = 0; i < 300; ++i) {
		dos.psp(static_cast<uint16_t>(first_psp + 0x100 * (i % 2)));
		uint16_t count = 1;
		ASSERT_EQ(BlockRead(FcbA, 0, count), FcbSuccess) << i;
		ASSERT_EQ(HandleByte(FcbA), slot) << i;
	}
	dos.psp(first_psp);
	EXPECT_EQ(Dta(128), std::string(128, 'A'));
}

TEST_F(DosFcbIoTest, AnotherProcessClosesTheFile)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	const auto first_psp = dos.psp();
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	const auto slot = HandleByte(FcbA);

	dos.psp(static_cast<uint16_t>(first_psp + 0x100));
	EXPECT_TRUE(DOS_FCBClose(seg, FcbA));
	dos.psp(first_psp);
	EXPECT_FALSE(Files[slot]);
}

// FCBIO2.ASM GetRecSize takes 128 for a record size of 0.
TEST_F(DosFcbIoTest, ASizeChangeAfterCloseTakesTheDefaultRecordSize)
{
	WriteHost("A.DAT", std::string(256, 'A'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	SetRecordSize(FcbA, 0);

	uint16_t count = 0;
	EXPECT_EQ(BlockWrite(FcbA, 1, count), FcbSuccess);
	DOS_CloseFile(HandleByte(FcbA), true);
	EXPECT_EQ(ReadHost("A.DAT"), std::string(128, 'A'));
}

TEST_F(DosFcbIoTest, AnExtendedFcbReadsAfterClose)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	MakeExtendedFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(DOS_FCBOpen(seg, FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'A'));
	opened.push_back(HandleByte(FcbA));
}

TEST_F(DosFcbIoTest, ALowercaseNameKeepsItsSlotFromReadToRead)
{
	WriteHost("A.DAT", std::string(256, 'A'));
	MakeFcb(FcbA, "a       ", "dat");
	ASSERT_TRUE(OpenFcb(FcbA));
	const auto slot = HandleByte(FcbA);

	EXPECT_EQ(DOS_FCBRead(seg, FcbA, 0), FcbSuccess);
	EXPECT_EQ(DOS_FCBRead(seg, FcbA, 0), FcbSuccess);
	EXPECT_EQ(HandleByte(FcbA), slot);
}

TEST_F(DosFcbIoTest, AnFcbOnNulWritesAndReadsNothing)
{
	MakeFcb(FcbA, "NUL     ", "   ");
	ASSERT_TRUE(OpenFcb(FcbA));
	const auto slot = HandleByte(FcbA);

	EXPECT_EQ(DOS_FCBWrite(seg, FcbA, 0), FcbSuccess);
	EXPECT_EQ(DOS_FCBRead(seg, FcbA, 0), FcbNoData);
	EXPECT_EQ(HandleByte(FcbA), slot);
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	EXPECT_EQ(DOS_FCBWrite(seg, FcbA, 0), FcbSuccess);
	opened.push_back(HandleByte(FcbA));
}

// A name DOS made in code page 437 ("\x8E" is A with diaeresis) comes back
// by the same bytes when the file is reopened after a close.
TEST_F(DosFcbIoTest, ACodePageNameIsFoundAgainAfterClose)
{
	MakeFcb(FcbA, "\x8E       ", "DAT");
	ASSERT_TRUE(DOS_FCBCreate(seg, FcbA));
	opened.push_back(HandleByte(FcbA));
	FillDta('Z');
	ASSERT_EQ(DOS_FCBWrite(seg, FcbA, 0), FcbSuccess);
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	FillDta();

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'Z'));
	opened.push_back(HandleByte(FcbA));
}

// $FCB_Rename leaves the SFT alone, so the FCB keeps writing the renamed file.
TEST_F(DosFcbIoTest, ARenameWhileOpenKeepsTheFcbOnTheRenamedFile)
{
	MakeFcb(FcbA, "X       ", "TMP");
	ASSERT_TRUE(DOS_FCBCreate(seg, FcbA));
	opened.push_back(HandleByte(FcbA));
	FillDta('X');
	ASSERT_EQ(DOS_FCBWrite(seg, FcbA, 0), FcbSuccess);
	MakeRenameFcb(FcbB, "X       ", "TMP", "X       ", "BAK");
	ASSERT_TRUE(DOS_FCBRenameFile(seg, FcbB));
	WriteHost("X.TMP", "new");

	FillDta('W');
	EXPECT_EQ(DOS_FCBWrite(seg, FcbA, 0), FcbSuccess);
	opened.push_back(HandleByte(FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	EXPECT_EQ(ReadHost("X.TMP"), "new");
	EXPECT_EQ(ReadHost("X.BAK"), std::string(128, 'X') + std::string(128, 'W'));
}

TEST_F(DosFcbIoTest, AFileRenamedWhileItsFcbIsClosedIsReadUnderItsNewName)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	ASSERT_TRUE(DOS_Rename("C:\\A.DAT", "C:\\B.DAT"));

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'A'));
	opened.push_back(HandleByte(FcbA));
}

// The engine allows a deeper current directory than DOS; a full name of 79
// characters is what DOS_MakeName still produces.
TEST_F(DosFcbIoTest, AnFcbInADeepDirectoryIsFoundAgainAfterClose)
{
	std::string dir = "C:";
	for (const char* part : {"DIRAAAAA",
	                         "DIRBBBBB",
	                         "DIRCCCCC",
	                         "DIRDDDDD",
	                         "DIREEEEE",
	                         "DIRFFFFF",
	                         "DIRGGGGG",
	                         "ABC"}) {
		dir += std::string("\\") + part;
		ASSERT_TRUE(DOS_MakeDir(dir.c_str())) << dir;
	}
	ASSERT_EQ(dir.size(), 3 + 66u);
	ASSERT_TRUE(DOS_ChangeDir(dir.c_str()));
	MakeFcb(FcbA, "LONGNAME", "DAT");
	const bool created = DOS_FCBCreate(seg, FcbA);
	FillDta('L');
	const auto written = DOS_FCBWrite(seg, FcbA, 0);
	const bool closed  = DOS_FCBClose(seg, FcbA);
	FillDta();
	uint16_t count    = 1;
	const auto result = BlockRead(FcbA, 0, count);
	DOS_ChangeDir("C:\\");
	EXPECT_TRUE(created);
	EXPECT_EQ(written, FcbSuccess);
	EXPECT_TRUE(closed);
	EXPECT_EQ(result, FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'L'));
	opened.push_back(HandleByte(FcbA));
}

// $FCB_Open shares an SFT that holds the same file; a saved FCB must not
// take a new slot every time it is copied back.
TEST_F(DosFcbIoTest, ACopiedBackFcbReusesTheSlotOfItsFile)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	WriteHost("DECOY.DAT", std::string(128, 'W'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	CopyFcb(FcbA, FcbTemplate);
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	OpenByHandle("C:\\DECOY.DAT", OPEN_READ);
	const auto slots_before = SlotsInUse();

	for (int i = 0; i < 300; ++i) {
		CopyFcb(FcbTemplate, FcbB);
		uint16_t count = 1;
		ASSERT_EQ(BlockRead(FcbB, 0, count), FcbSuccess) << i;
		ASSERT_EQ(Dta(128), std::string(128, 'A')) << i;
	}
	EXPECT_EQ(SlotsInUse(), slots_before + 1);
	opened.push_back(HandleByte(FcbB));
}

// FCBIO2.ASM FCBIO checks the FCB before it looks at the count.
TEST_F(DosFcbIoTest, ABlockReadOfNoRecordsAfterAFailedOpenGivesNoData)
{
	MakeFcb(FcbA, "MISSING ", "DAT");
	ASSERT_FALSE(DOS_FCBOpen(seg, FcbA));

	uint16_t count = 0;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbNoData);
}

// Each open has its own SFT in DOS: an older open of the same name, left
// open, is not the file a later FCB opened.
TEST_F(DosFcbIoTest, ALaterOpenOfTheSameNameKeepsItsOwnFile)
{
	WriteHost("A.DAT", std::string(128, 'O'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	ASSERT_TRUE(DOS_UnlinkFile("C:\\A.DAT"));
	MakeFcb(FcbB, "A       ", "DAT");
	ASSERT_TRUE(DOS_FCBCreate(seg, FcbB));
	opened.push_back(HandleByte(FcbB));
	FillDta('N');
	ASSERT_EQ(DOS_FCBWrite(seg, FcbB, 0), FcbSuccess);
	ASSERT_TRUE(DOS_FCBClose(seg, FcbB));
	FillDta();

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbB, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'N'));
	opened.push_back(HandleByte(FcbB));
}

TEST_F(DosFcbIoTest, AnFcbOpenedOnANewDiskReadsTheNewDisk)
{
	WriteHost("A.DAT", std::string(128, '1'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	const auto second = tmp / "second";
	std::filesystem::create_directory(second);
	WriteHost("second/A.DAT", std::string(128, '2'));
	Drives.at(DriveC) = std::make_shared<localDrive>(
	        (second.string() + CROSS_FILESPLIT).c_str(),
	        512,
	        32,
	        32765,
	        16000,
	        0xf8,
	        false,
	        true);
	MakeFcb(FcbB, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbB));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbB));

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbB, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, '2'));
	opened.push_back(HandleByte(FcbB));
}

TEST_F(DosFcbIoTest, AnOpenVolumeLabelIsNotTheFileOfTheSameName)
{
	MakeExtendedFcb(FcbA, "DATA    ", "   ");
	DOS_FCB label(seg, FcbA);
	label.SetAttr(FatAttributeFlags::Volume);
	ASSERT_TRUE(DOS_FCBCreate(seg, FcbA));
	opened.push_back(HandleByte(FcbA));
	WriteHost("DATA", std::string(128, 'D'));
	MakeFcb(FcbB, "DATA    ", "   ");
	ASSERT_TRUE(OpenFcb(FcbB));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbB));

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbB, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'D'));
	opened.push_back(HandleByte(FcbB));
}

// The label's entry has no data; FCBRegen rebuilds that entry, not a file.
TEST_F(DosFcbIoTest, AClosedVolumeLabelFcbReadsNoFileOfItsName)
{
	MakeExtendedFcb(FcbA, "DATA    ", "   ");
	DOS_FCB label(seg, FcbA);
	label.SetAttr(FatAttributeFlags::Volume);
	ASSERT_TRUE(DOS_FCBCreate(seg, FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	WriteHost("DATA", std::string(128, 'D'));

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbNoData);
	EXPECT_TRUE(DtaUntouched());
}

// The file keeps its cluster when its directory is renamed.
TEST_F(DosFcbIoTest, ARenamedDirectoryTakesItsFilesAlong)
{
	ASSERT_TRUE(DOS_MakeDir("C:\\D1"));
	WriteHost("D1/A.DAT", std::string(128, 'A'));
	ASSERT_TRUE(DOS_ChangeDir("C:\\D1"));
	MakeFcb(FcbA, "A       ", "DAT");
	const bool opened_in_d1 = OpenFcb(FcbA);
	const bool closed       = DOS_FCBClose(seg, FcbA);
	DOS_ChangeDir("C:\\");
	ASSERT_TRUE(opened_in_d1);
	ASSERT_TRUE(closed);
	ASSERT_TRUE(DOS_Rename("C:\\D1", "C:\\D2"));
	ASSERT_TRUE(DOS_MakeDir("C:\\D1"));
	WriteHost("D1/A.DAT", std::string(128, 'n'));

	FillDta('W');
	uint16_t count = 1;
	EXPECT_EQ(BlockWrite(FcbA, 0, count), FcbSuccess);
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	EXPECT_EQ(ReadHost("D1/A.DAT"), std::string(128, 'n'));
	EXPECT_EQ(ReadHost("D2/A.DAT"), std::string(128, 'W'));
}

TEST_F(DosFcbIoTest, AnFcbInUseKeepsItsRecordAmongThousandsOfOthers)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));

	for (int i = 0; i < 5000; ++i) {
		const auto name = "F" + std::to_string(1000000 + i);
		MakeFcb(FcbB, name.c_str(), "TMP");
		ASSERT_TRUE(DOS_FCBCreate(seg, FcbB)) << name;
		ASSERT_TRUE(DOS_FCBClose(seg, FcbB)) << name;
		uint16_t count = 1;
		ASSERT_EQ(BlockRead(FcbA, 0, count), FcbSuccess) << i;
	}
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'A'));
	opened.push_back(HandleByte(FcbA));
}

TEST_F(DosFcbIoTest, ANameThatBecameADirectoryIsNotOpened)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	ASSERT_TRUE(DOS_UnlinkFile("C:\\A.DAT"));
	ASSERT_TRUE(DOS_MakeDir("C:\\A.DAT"));
	const auto slots_before = SlotsInUse();

	uint16_t count = 0;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbNoData);
	EXPECT_EQ(SlotsInUse(), slots_before);
}

TEST_F(DosFcbIoTest, ANameWithoutExtensionFollowsARenameByPath)
{
	WriteHost("NOTES", std::string(128, 'N'));
	MakeFcb(FcbA, "NOTES   ", "   ");
	ASSERT_TRUE(OpenFcb(FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));
	ASSERT_TRUE(DOS_Rename("C:\\NOTES", "C:\\OLD"));

	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'N'));
	opened.push_back(HandleByte(FcbA));
}

TEST_F(DosFcbIoTest, AClosedFcbKeepsItsRecordThroughThousandsOfOtherOpens)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));

	for (int i = 0; i < 5000; ++i) {
		const auto name = "F" + std::to_string(1000000 + i);
		MakeFcb(FcbB, name.c_str(), "TMP");
		ASSERT_TRUE(DOS_FCBCreate(seg, FcbB)) << name;
		ASSERT_TRUE(DOS_FCBClose(seg, FcbB)) << name;
	}
	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbSuccess);
	EXPECT_EQ(Dta(128), std::string(128, 'A'));
	opened.push_back(HandleByte(FcbA));
}

// The table is bounded: past 65536 opens the least recently used records go,
// and an FCB untouched through all of them finds no file.
TEST_F(DosFcbIoTest, ARecordUnusedPastTheCapIsDropped)
{
	WriteHost("A.DAT", std::string(128, 'A'));
	WriteHost("B.DAT", std::string(128, 'B'));
	MakeFcb(FcbA, "A       ", "DAT");
	ASSERT_TRUE(OpenFcb(FcbA));
	ASSERT_TRUE(DOS_FCBClose(seg, FcbA));

	for (int i = 0; i < 70000; ++i) {
		MakeFcb(FcbB, "B       ", "DAT");
		ASSERT_TRUE(DOS_FCBOpen(seg, FcbB)) << i;
		ASSERT_TRUE(DOS_FCBClose(seg, FcbB)) << i;
	}
	uint16_t count = 1;
	EXPECT_EQ(BlockRead(FcbA, 0, count), FcbNoData);
	EXPECT_EQ(BlockRead(FcbB, 0, count), FcbSuccess);
	opened.push_back(HandleByte(FcbB));
}

} // namespace
