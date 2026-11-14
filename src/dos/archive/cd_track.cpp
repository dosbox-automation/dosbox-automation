// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "dos/archive/cd_track.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <exception>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#if defined(WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

#include "augra/log.h"
#include "dos/archive/descriptor.h"
#include "dos/archive/member_path.h"
#include "dos/cd_companion.h"
#include "optical/bin_reader.h"
#include "optical/cue_parser.h"
#include "utils/checks.h"

CHECK_NARROWING();

namespace ArchiveMount {

namespace {

constexpr int Cooked               = CookedSectorBytes;
constexpr int64_t DescriptorSector = 16; // ECMA-119 6.2.1
constexpr int64_t MaxCueBytes      = 64 * 1024;
constexpr size_t MaxCueLineBytes   = 512;
// Red Book: a disc holds at most 99 tracks.
constexpr size_t MaxCdTracks = 99;
// All a cue can address: 99:59:74 is sector 449999, of 2352 bytes each.
constexpr int64_t MaxBinBytes       = int64_t{450000} * 2352;
constexpr auto LogComponent         = "archive";
constexpr std::string_view PvdMagic = "\001CD001\001";

struct Layout {
	std::string_view mode = {};
	int sector_size       = 0;
	int data_offset       = 0;
};

// ECMA-130 14.3 and CD-ROM XA: sync and header take 16 bytes of a raw
// sector, the XA subheader 8 more; a 2336-byte sector starts at the subheader.
constexpr std::array<Layout, 4> DataLayouts = {
        {
         {"MODE1/2048", 2048, 0},
         {"MODE1/2352", 2352, 16},
         {"MODE2/2336", 2336, 8},
         {"MODE2/2352", 2352, 24},
         }
};

bool ReadAt(const int fd, const int64_t offset, std::span<uint8_t> out)
{
#if defined(WIN32)
	if (_lseeki64(fd, offset, SEEK_SET) != offset) {
		return false;
	}
#else
	if (lseek(fd, offset, SEEK_SET) != offset) {
		return false;
	}
#endif
	while (!out.empty()) {
#if defined(WIN32)
		const auto got = _read(fd,
		                       out.data(),
		                       static_cast<unsigned int>(out.size()));
#else
		const auto got = read(fd, out.data(), out.size());
#endif
		if (got <= 0) {
			return false;
		}
		out = out.subspan(static_cast<size_t>(got));
	}
	return true;
}

std::optional<int64_t> FileSize(const std::filesystem::path& path)
{
	const int fd = OpenRegularFileNoFollow(path);
	if (fd < 0) {
		return {};
	}
	StatPair stat = {};
	const bool ok = StatDescriptor(fd, stat);
	CloseDescriptor(fd);
	if (!ok) {
		return {};
	}
	return stat.size;
}

std::string AsciiUpper(std::string_view text)
{
	std::string out(text);
	std::transform(out.begin(), out.end(), out.begin(), [](const char c) {
		return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
	});
	return out;
}

// Reads the native name, since a narrow conversion throws on Windows outside
// the code page; any other character stands as one 0x80 byte.
std::string UpperFileName(const std::filesystem::path& path)
{
	const auto name = path.filename();
	std::string out = {};
	for (const auto c : name.native()) {
		const auto code = static_cast<uint32_t>(c);
		out.push_back(code >= 'a' && code <= 'z'
		                      ? static_cast<char>(code - 'a' + 'A')
		                      : (code < 0x80 ? static_cast<char>(code)
		                                     : '\x80'));
	}
	return out;
}

std::optional<std::string> Utf8FileName(const std::filesystem::path& path)
{
	try {
		return PathToUtf8(path.filename());
	} catch (const std::exception&) {
		return {};
	}
}

std::optional<std::string> ReadCue(const std::filesystem::path& cue)
{
	const int fd = OpenReadOnlyShared(cue);
	if (fd < 0) {
		return {};
	}
	StatPair stat                   = {};
	std::optional<std::string> text = {};
	const bool sized                = StatDescriptor(fd, stat);
	if (sized && (stat.size == 0 || stat.size > MaxCueBytes)) {
		const auto name = Utf8FileName(cue);
		augra::log_warn(LogComponent,
		                "%s: empty or over 64 KB, no cue sheet",
		                name ? name->c_str() : "a cue sheet");
	}
	if (sized && stat.size > 0 && stat.size <= MaxCueBytes) {
		std::string bytes(static_cast<size_t>(stat.size), '\0');
		if (ReadAt(fd,
		           0,
		           std::span<uint8_t>(reinterpret_cast<uint8_t*>(bytes.data()),
		                              bytes.size()))) {
			text = std::move(bytes);
		}
	}
	CloseDescriptor(fd);
	return text;
}

const Layout* LayoutOf(const std::string& mode)
{
	const auto upper = AsciiUpper(mode);
	for (const auto& layout : DataLayouts) {
		if (layout.mode == upper) {
			return &layout;
		}
	}
	return nullptr;
}

bool HasDescriptor(const int fd, const int64_t file_size, const int64_t first_byte,
                   const int sector_size, const int data_offset)
{
	const auto at = first_byte + DescriptorSector * sector_size + data_offset;
	if (first_byte < 0 || file_size < at + Cooked) {
		return false;
	}
	std::array<uint8_t, PvdMagic.size()> head = {};
	return ReadAt(fd, at, head) &&
	       std::equal(head.begin(),
	                  head.end(),
	                  PvdMagic.begin(),
	                  [](uint8_t b, char c) {
		                  return b == static_cast<uint8_t>(c);
	                  });
}

bool TrackHasVolume(const CdDataTrack& track)
{
	const int fd = OpenRegularFileNoFollow(track.file);
	if (fd < 0) {
		return false;
	}
	StatPair stat  = {};
	const bool has = StatDescriptor(fd, stat) &&
	                 HasDescriptor(fd,
	                               stat.size,
	                               track.first_byte,
	                               track.sector_size,
	                               track.data_offset);
	CloseDescriptor(fd);
	return has;
}

// The parser's regexes recurse once per character (libstdc++, GCC PR 86164).
bool LinesFitTheParser(const std::string_view text)
{
	if (text.find('\0') != std::string_view::npos) {
		return false;
	}
	size_t start = 0;
	while (start < text.size()) {
		auto end = text.find('\n', start);
		if (end == std::string_view::npos) {
			end = text.size();
		}
		if (end - start > MaxCueLineBytes) {
			return false;
		}
		start = end + 1;
	}
	return true;
}

// Red Book (IEC 60908) MSF addressing.
bool OnTheCdClock(const augra::Timestamp& at)
{
	return at.minutes >= 0 && at.minutes <= 99 && at.seconds >= 0 &&
	       at.seconds < 60 && at.frames >= 0 && at.frames < 75;
}

bool SheetOnTheCdClock(const augra::CueSheet& sheet)
{
	for (const auto& file : sheet.files) {
		for (const auto& track : file.tracks) {
			for (const auto& [number, at] : track.indices) {
				if (!OnTheCdClock(at)) {
					return false;
				}
			}
			if ((track.pregap && !OnTheCdClock(*track.pregap)) ||
			    (track.postgap && !OnTheCdClock(*track.postgap))) {
				return false;
			}
		}
	}
	return true;
}

std::optional<CdDataTrack> Refused(const std::filesystem::path& cue,
                                   const std::string& why)
{
	const auto name = Utf8FileName(cue);
	augra::log_warn(LogComponent,
	                "%s: %s",
	                name ? name->c_str() : "a cue sheet",
	                why.c_str());
	return {};
}

} // namespace

std::optional<CdDataTrack> CueDataTrack(const std::filesystem::path& cue)
{
	const auto text = ReadCue(cue);
	if (!text) {
		return {};
	}
	if (!LinesFitTheParser(*text)) {
		return Refused(cue, "a NUL byte or a line too long for a cue sheet");
	}
	// augra-disk's parser reports a malformed sheet by throwing.
	auto ranges = std::vector<augra::TrackRange>();
	auto bins   = std::map<std::string, std::filesystem::path>();
	try {
		const auto sheet = augra::parse_cue(*text);
		if (!SheetOnTheCdClock(sheet)) {
			return Refused(cue, "a time beyond 99:59:74");
		}
		auto tracks = size_t{0};
		for (const auto& file : sheet.files) {
			tracks += file.tracks.size();
		}
		if (sheet.files.size() > MaxCdTracks || tracks > MaxCdTracks) {
			return Refused(cue, "more files or tracks than a CD holds");
		}
		auto sizes = std::map<std::string, int64_t>();
		// The CD drive's own rule (ada-it53): beside the cue, a
		// ripper's path by its last part, no link, no dot or device name.
		for (const auto& file : sheet.files) {
			auto why = std::string();
			const auto bin = CdCompanion::Resolve(cue, file.filename, &why);
			const auto size = bin ? FileSize(bin->path) : std::nullopt;
			if (!size) {
				return Refused(cue,
				               why.empty() ? "a FILE that is not a plain file"
				                           : why);
			}
			if (*size > MaxBinBytes) {
				return Refused(cue, "a FILE larger than a CD");
			}
			bins[file.filename]  = bin->path;
			sizes[file.filename] = *size;
		}
		ranges = augra::compute_track_ranges(sheet, sizes);
	} catch (const std::exception&) {
		return Refused(cue, "not a cue sheet augra-disk can parse");
	}
	for (const auto& range : ranges) {
		const auto* layout = LayoutOf(range.mode);
		if (!layout || range.sector_size != layout->sector_size) {
			continue;
		}
		if (range.has_pregap && range.pregap_sectors < 0) {
			return Refused(cue, "INDEX 00 after INDEX 01");
		}
		// The pregap is in the bin only when INDEX 00 put it there.
		const int64_t gap = range.has_pregap ? range.pregap_sectors : 0;
		CdDataTrack track = {};
		track.file        = bins.at(range.bin_file);
		track.first_byte = range.start_byte + gap * layout->sector_size;
		track.sector_size = layout->sector_size;
		track.data_offset = layout->data_offset;
		track.sectors   = range.byte_length / layout->sector_size - gap;
		const auto size = FileSize(track.file);
		if (!size || track.first_byte < 0 ||
		    track.sectors <= DescriptorSector ||
		    track.first_byte + track.sectors * track.sector_size > *size) {
			return Refused(cue, "a data track outside its bin");
		}
		if (!TrackHasVolume(track)) {
			return Refused(cue, "no ISO 9660 volume on the data track");
		}
		return track;
	}
	return Refused(cue, "no MODE1 or MODE2 data track");
}

std::optional<CdDataTrack> ImageDataTrack(const std::filesystem::path& image)
{
	const int fd = OpenReadOnlyShared(image);
	if (fd < 0) {
		return {};
	}
	StatPair stat                    = {};
	std::optional<CdDataTrack> found = {};
	if (StatDescriptor(fd, stat)) {
		for (const auto& layout : DataLayouts) {
			if (HasDescriptor(fd,
			                  stat.size,
			                  0,
			                  layout.sector_size,
			                  layout.data_offset)) {
				found = CdDataTrack{image,
				                    0,
				                    layout.sector_size,
				                    layout.data_offset,
				                    stat.size / layout.sector_size};
				break;
			}
		}
	}
	CloseDescriptor(fd);
	return found;
}

std::optional<CdDataTrack> CdImageTrack(const std::filesystem::path& path)
{
	const auto name = UpperFileName(path);
	if (name.size() > 4 && name.ends_with(".CUE")) {
		return CueDataTrack(path);
	}
	if (name.size() > 4 && name.ends_with(".ISO")) {
		return ImageDataTrack(path);
	}
	return {};
}

std::optional<CdTrackSource> CdTrackWindow(const std::filesystem::path& path)
{
	const auto track = CdImageTrack(path);
	if (!track || (track->file == path && track->sector_size == Cooked)) {
		return {};
	}
	return CdTrackSource{
	        track->file,
	        ByteWindow{track->first_byte,
	                   track->sectors * Cooked,
	                   track->sector_size,
	                   track->data_offset}
        };
}

CookedTrack::CookedTrack(const CdDataTrack& data_track)
        : track(data_track),
          fd(OpenRegularFileNoFollow(data_track.file))
{}

CookedTrack::~CookedTrack()
{
	if (fd >= 0) {
		CloseDescriptor(fd);
	}
}

int64_t CookedTrack::Size() const
{
	return fd < 0 ? 0 : track.sectors * Cooked;
}

bool CookedTrack::Read(const int64_t offset, std::span<uint8_t> out) const
{
	if (fd < 0 || offset < 0 || offset > Size() ||
	    static_cast<int64_t>(out.size()) > Size() - offset) {
		return false;
	}
	auto logical = offset;
	while (!out.empty()) {
		const auto within   = logical % Cooked;
		const auto chunk    = std::min<int64_t>(Cooked - within,
                                                     static_cast<int64_t>(out.size()));
		const auto physical = CookedToFileOffset(track.first_byte,
		                                         track.sector_size,
		                                         track.data_offset,
		                                         logical);
		if (!ReadAt(fd, physical, out.subspan(0, static_cast<size_t>(chunk)))) {
			return false;
		}
		out = out.subspan(static_cast<size_t>(chunk));
		logical += chunk;
	}
	return true;
}

} // namespace ArchiveMount
