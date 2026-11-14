// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#ifndef DOSBOX_ARCHIVE_ISO_NAMES_H
#define DOSBOX_ARCHIVE_ISO_NAMES_H

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace ArchiveMount {

class CookedTrack;

// The '/'-separated UTF-8 path libarchive's iso9660 reader gives the file at
// `extent` of `size` bytes: Rock Ridge, else Joliet, else primary names.
std::optional<std::string> IsoPathOfExtent(const std::filesystem::path& image,
                                           uint32_t extent, uint32_t size);

// The same through the cooked view of any CD image's data track.
std::optional<std::string> IsoPathOfExtent(const CookedTrack& track,
                                           uint32_t extent, uint32_t size);

} // namespace ArchiveMount

#endif // DOSBOX_ARCHIVE_ISO_NAMES_H
