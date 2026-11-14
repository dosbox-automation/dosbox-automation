// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#ifndef DOSBOX_ARCHIVE_CD_TRACK_H
#define DOSBOX_ARCHIVE_CD_TRACK_H

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>

#include "dos/archive/archive_source.h"

namespace ArchiveMount {

// A data track's 2048-byte user data (ECMA-130 14; CD-ROM XA form 1 for mode 2).
struct CdDataTrack {
	std::filesystem::path file = {};
	int64_t first_byte         = 0;
	int sector_size            = 2048;
	int data_offset            = 0;
	int64_t sectors            = 0;
};

constexpr int64_t CookedSectorBytes = 2048;

constexpr int64_t CookedToFileOffset(const int64_t first_byte,
                                     const int64_t sector_size,
                                     const int64_t data_offset, const int64_t logical)
{
	return first_byte + (logical / CookedSectorBytes) * sector_size +
	       data_offset + logical % CookedSectorBytes;
}

// The first data track of a cue sheet, its bin found by the CD drive's own
// rule (CdCompanion).
std::optional<CdDataTrack> CueDataTrack(const std::filesystem::path& cue);

// An image under one name: a plain ISO, or a raw MODE1/2352, MODE2/2336 (data
// at byte 8) or MODE2/2352 track, found by its ISO 9660 volume descriptor.
std::optional<CdDataTrack> ImageDataTrack(const std::filesystem::path& image);

// A CD image as a chain level host: a cue sheet's data track, or the data
// track of an image under an .iso name; nothing for any other name.
std::optional<CdDataTrack> CdImageTrack(const std::filesystem::path& path);

// The file and track view a CD image level is read through; nothing for a
// plain ISO, which is read as it is, and for anything that is no CD image.
struct CdTrackSource {
	std::filesystem::path file = {};
	ByteWindow window          = {};
};
std::optional<CdTrackSource> CdTrackWindow(const std::filesystem::path& path);

// The track's user data as one stream of 2048-byte sectors.
class CookedTrack {
public:
	explicit CookedTrack(const CdDataTrack& track);
	~CookedTrack();
	CookedTrack(const CookedTrack&)            = delete;
	CookedTrack& operator=(const CookedTrack&) = delete;

	int64_t Size() const;
	bool Read(int64_t offset, std::span<uint8_t> out) const;

private:
	CdDataTrack track = {};
	int fd            = -1;
};

} // namespace ArchiveMount

#endif // DOSBOX_ARCHIVE_CD_TRACK_H
