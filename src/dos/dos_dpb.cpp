// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
// The arithmetic is MS-DOS's $SETDPB: 4.0 in MISC.ASM, 2.0 in GETSET.ASM.
// No 3.x source is published; 3.x takes the 2.0 arithmetic with the DOS 3
// fields of RBIL's DPB table (INTERRUP.F, table 01395).

#include "dos/dos_dpb.h"

#include "augra/log.h"
#include "hardware/memory.h"
#include "utils/checks.h"

#include <bit>

CHECK_NARROWING();

namespace {

constexpr auto LogComponent = "dos";

enum class DpbLayout { Dos2, Dos3, Dos4 };

// BPB fields (RBIL table 01663).
constexpr uint16_t BpbBytesPerSector    = 0x00;
constexpr uint16_t BpbSectorsPerCluster = 0x02;
constexpr uint16_t BpbReservedSectors   = 0x03;
constexpr uint16_t BpbFatCount          = 0x05;
constexpr uint16_t BpbRootEntries       = 0x06;
constexpr uint16_t BpbTotalSectors      = 0x08;
constexpr uint16_t BpbMedia             = 0x0A;
constexpr uint16_t BpbFatSectors        = 0x0B;
constexpr uint16_t BpbBigTotalSectors   = 0x15;

// DPB fields that every layout shares (RBIL table 01395).
constexpr uint16_t DpbBytesPerSector = 0x02;
constexpr uint16_t DpbClusterMask    = 0x04;
constexpr uint16_t DpbClusterShift   = 0x05;
constexpr uint16_t DpbFirstFat       = 0x06;
constexpr uint16_t DpbFatCount       = 0x08;
constexpr uint16_t DpbRootEntries    = 0x09;
constexpr uint16_t DpbFirstSector    = 0x0B;
constexpr uint16_t DpbMaxCluster     = 0x0D;
constexpr uint16_t DpbFatSize        = 0x0F;

constexpr uint16_t BytesPerDirectoryEntryShift = 5;

class Bytes {
public:
	Bytes(const uint16_t seg, const uint16_t base) : seg(seg), base(base) {}

	uint8_t Byte(const uint16_t at) const
	{
		return real_readb(seg, Offset(at));
	}
	uint16_t Word(const uint16_t at) const
	{
		return static_cast<uint16_t>(
		        Byte(at) | (Byte(static_cast<uint16_t>(at + 1)) << 8));
	}
	uint32_t Dword(const uint16_t at) const
	{
		return Word(at) |
		       (static_cast<uint32_t>(Word(static_cast<uint16_t>(at + 2)))
		        << 16);
	}
	void SetByte(const uint16_t at, const uint8_t value) const
	{
		real_writeb(seg, Offset(at), value);
	}
	void SetWord(const uint16_t at, const uint16_t value) const
	{
		SetByte(at, static_cast<uint8_t>(value & 0xff));
		SetByte(static_cast<uint16_t>(at + 1),
		        static_cast<uint8_t>(value >> 8));
	}

private:
	uint16_t Offset(const uint16_t at) const
	{
		return static_cast<uint16_t>(base + at);
	}

	uint16_t seg  = 0;
	uint16_t base = 0;
};

DpbLayout LayoutOf(const DOS_Version& version)
{
	if (version.major >= 4) {
		return DpbLayout::Dos4;
	}
	return version.major == 3 ? DpbLayout::Dos3 : DpbLayout::Dos2;
}

uint16_t DirectorySectorField(const DpbLayout layout)
{
	return layout == DpbLayout::Dos4 ? 0x11 : 0x10;
}

uint16_t MediaField(const DpbLayout layout)
{
	return layout == DpbLayout::Dos4 ? 0x17 : 0x16;
}

void SetMaxClusterAndTail(const Bytes& dpb, const DpbLayout layout,
                          const uint16_t clusters)
{
	dpb.SetWord(DpbMaxCluster, static_cast<uint16_t>(clusters + 1));
	switch (layout) {
	case DpbLayout::Dos2:
		// The current directory starts at the root.
		dpb.SetWord(0x1C, 0x0000);
		break;
	case DpbLayout::Dos3:
		dpb.SetWord(0x1C, 0x0000);
		dpb.SetWord(0x1E, 0xFFFF);
		break;
	case DpbLayout::Dos4:
		dpb.SetWord(0x1D, 0x0000);
		dpb.SetWord(0x1F, 0xFFFF);
		break;
	}
}

} // namespace

void DOS_SetDpbFromBpb(const uint16_t bpb_seg, const uint16_t bpb_off,
                       const uint16_t dpb_seg, const uint16_t dpb_off,
                       const DOS_Version& version)
{
	const Bytes bpb(bpb_seg, bpb_off);
	const Bytes dpb(dpb_seg, dpb_off);
	const auto layout = LayoutOf(version);

	const auto bytes_per_sector = bpb.Word(BpbBytesPerSector);
	dpb.SetWord(DpbBytesPerSector, bytes_per_sector);

	const auto fat_count = bpb.Byte(BpbFatCount);
	if (layout == DpbLayout::Dos4 && fat_count == 0) {
		dpb.SetByte(DpbFatCount, 0);
		SetMaxClusterAndTail(dpb, layout, bytes_per_sector);
		return;
	}

	const auto sectors_per_cluster = bpb.Byte(BpbSectorsPerCluster);
	dpb.SetByte(DpbClusterMask, static_cast<uint8_t>(sectors_per_cluster - 1));
	// Zero gives 8, where MS-DOS's shift loop never ends (RBIL).
	const auto shift = static_cast<uint8_t>(std::countr_zero(sectors_per_cluster));
	dpb.SetByte(DpbClusterShift, shift);

	const auto reserved = bpb.Word(BpbReservedSectors);
	dpb.SetWord(DpbFirstFat, reserved);
	dpb.SetByte(DpbFatCount, fat_count);
	const auto root_entries = bpb.Word(BpbRootEntries);
	dpb.SetWord(DpbRootEntries, root_entries);

	const auto entries_per_sector = static_cast<uint16_t>(
	        bytes_per_sector >> BytesPerDirectoryEntryShift);
	if (entries_per_sector == 0) {
		// MS-DOS divides by zero here.
		augra::log_warn(LogComponent,
		                "INT 21h 53h: a %u-byte sector holds no directory entry, DPB left partly filled",
		                bytes_per_sector);
		return;
	}
	const auto rounded_up        = static_cast<uint16_t>(root_entries - 1 +
                                                      entries_per_sector);
	const auto directory_sectors = static_cast<uint16_t>(rounded_up /
	                                                     entries_per_sector);

	dpb.SetByte(MediaField(layout), bpb.Byte(BpbMedia));

	const auto fat_sectors = bpb.Word(BpbFatSectors);
	uint16_t all_fats      = 0;
	if (layout == DpbLayout::Dos4) {
		dpb.SetWord(DpbFatSize, fat_sectors);
		all_fats = static_cast<uint16_t>(fat_sectors * fat_count);
	} else {
		const auto fat_byte = static_cast<uint8_t>(fat_sectors & 0xff);
		dpb.SetByte(DpbFatSize, fat_byte);
		all_fats = static_cast<uint16_t>(fat_byte * fat_count);
	}

	const auto directory_sector = static_cast<uint16_t>(all_fats + reserved);
	dpb.SetWord(DirectorySectorField(layout), directory_sector);
	const auto first_sector = static_cast<uint16_t>(directory_sector +
	                                                directory_sectors);
	dpb.SetWord(DpbFirstSector, first_sector);

	const auto total_sectors = bpb.Word(BpbTotalSectors);
	uint16_t clusters        = 0;
	if (layout == DpbLayout::Dos4 && total_sectors == 0) {
		const auto big_total = bpb.Dword(BpbBigTotalSectors);
		clusters = static_cast<uint16_t>((big_total - first_sector) >> shift);
	} else {
		clusters = static_cast<uint16_t>(
		        static_cast<uint16_t>(total_sectors - first_sector) >> shift);
	}
	SetMaxClusterAndTail(dpb, layout, clusters);
}
