// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "dos/archive/iso_names.h"

#include <algorithm>
#include <array>
#include <span>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "augra/log.h"
#include "dos/archive/cd_track.h"
#include "utils/checks.h"

CHECK_NARROWING();

namespace ArchiveMount {

namespace {

constexpr int64_t SectorSize        = 2048; // ECMA-119 6.1.2
constexpr int64_t FirstDescriptor   = 16;   // ECMA-119 6.2.1
constexpr int MaxDescriptors        = 64;
constexpr uint32_t MaxDirectorySize = 16 * 1024 * 1024;
constexpr size_t MaxDirectories     = 65536;
constexpr int MaxDepth              = 64;
constexpr int MaxContinuations      = 16;
// One walk reads at most this much: a CD's directories are a few MB.
constexpr int64_t MaxWalkBytes   = 64 * 1024 * 1024;
constexpr int64_t MaxWalkRecords = 1024 * 1024;
constexpr auto LogComponent      = "archive";
constexpr size_t MaxNameBytes    = 1024;

enum class Names { Primary, Joliet, RockRidge };

uint32_t Le32(std::span<const uint8_t> bytes, const size_t at)
{
	return static_cast<uint32_t>(bytes[at]) |
	       (static_cast<uint32_t>(bytes[at + 1]) << 8) |
	       (static_cast<uint32_t>(bytes[at + 2]) << 16) |
	       (static_cast<uint32_t>(bytes[at + 3]) << 24);
}

struct Budget {
	int64_t bytes   = MaxWalkBytes;
	int64_t records = MaxWalkRecords;

	bool TakeBytes(const int64_t count)
	{
		bytes -= count;
		return bytes >= 0;
	}
	bool TakeRecord()
	{
		return --records >= 0;
	}
};

bool StartsWith(std::span<const uint8_t> bytes, std::string_view text)
{
	return bytes.size() >= text.size() &&
	       std::equal(text.begin(), text.end(), bytes.begin(), [](char c, uint8_t b) {
		       return static_cast<uint8_t>(c) == b;
	       });
}

// ECMA-119 9.1: a directory record.
struct Record {
	uint8_t length                   = 0;
	uint32_t extent                  = 0;
	uint32_t size                    = 0;
	bool is_dir                      = false;
	std::span<const uint8_t> ident   = {};
	std::span<const uint8_t> sys_use = {};
};

std::optional<Record> ParseRecord(std::span<const uint8_t> bytes)
{
	constexpr size_t FixedPart = 33;
	if (bytes.size() < FixedPart + 1) {
		return {};
	}
	Record record      = {};
	record.length      = bytes[0];
	const auto id_size = bytes[32];
	if (record.length < FixedPart + 1 || record.length > bytes.size() ||
	    FixedPart + id_size > record.length) {
		return {};
	}
	record.extent = Le32(bytes, 2);
	record.size   = Le32(bytes, 10);
	record.is_dir = (bytes[25] & 0x02) != 0;
	record.ident  = bytes.subspan(FixedPart, id_size);
	// The System Use field follows a pad byte after an even-length name.
	const size_t sys_use = FixedPart + id_size + ((id_size & 1) ? 0 : 1);
	if (sys_use < record.length) {
		record.sys_use = bytes.subspan(sys_use, record.length - sys_use);
	}
	return record;
}

bool IsSelfOrParent(const Record& record)
{
	return record.ident.size() == 1 && record.ident[0] <= 1;
}

// libarchive strips a ";1" version and one trailing dot from a primary name.
std::string PrimaryName(std::span<const uint8_t> ident)
{
	auto length = ident.size();
	if (length > 2 && ident[length - 2] == ';' && ident[length - 1] == '1') {
		length -= 2;
	}
	if (length > 1 && ident[length - 1] == '.') {
		--length;
	}
	return {ident.begin(), ident.begin() + static_cast<ptrdiff_t>(length)};
}

void AppendUtf8(std::string& out, const uint32_t code)
{
	if (code < 0x80) {
		out += static_cast<char>(code);
	} else if (code < 0x800) {
		out += static_cast<char>(0xc0 | (code >> 6));
		out += static_cast<char>(0x80 | (code & 0x3f));
	} else if (code < 0x10000) {
		out += static_cast<char>(0xe0 | (code >> 12));
		out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
		out += static_cast<char>(0x80 | (code & 0x3f));
	} else {
		out += static_cast<char>(0xf0 | (code >> 18));
		out += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
		out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
		out += static_cast<char>(0x80 | (code & 0x3f));
	}
}

// Joliet names are UCS-2 big endian; libarchive 3.8.10 trims ";1" but keeps
// a trailing dot (parse_file_info, that trim is under #if 0).
std::optional<std::string> JolietName(std::span<const uint8_t> ident)
{
	auto length = ident.size() & ~size_t{1};
	if (length > 4 && ident[length - 4] == 0 && ident[length - 3] == ';' &&
	    ident[length - 2] == 0 && ident[length - 1] == '1') {
		length -= 4;
	}
	std::string out = {};
	for (size_t i = 0; i < length; i += 2) {
		uint32_t code = (static_cast<uint32_t>(ident[i]) << 8) |
		                ident[i + 1];
		if (code >= 0xd800 && code < 0xdc00 && i + 3 < length) {
			const uint32_t low = (static_cast<uint32_t>(ident[i + 2])
			                      << 8) |
			                     ident[i + 3];
			if (low < 0xdc00 || low >= 0xe000) {
				return {};
			}
			code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
			i += 2;
		} else if (code >= 0xd800 && code < 0xe000) {
			return {};
		}
		AppendUtf8(out, code);
	}
	return out;
}

// IEEE P1281 (SUSP) entries of one System Use area, CE continuations
// followed in order; `visit` sees each entry's signature, version and data.
template <typename Visit>
void WalkSusp(const CookedTrack& image, std::span<const uint8_t> area,
              Budget& budget, Visit&& visit)
{
	std::vector<uint8_t> continuation = {};
	for (int hops = 0; hops <= MaxContinuations; ++hops) {
		std::optional<std::array<uint32_t, 3>> next = {};
		while (area.size() >= 4 && area[0] >= 'A' && area[0] <= 'Z' &&
		       area[1] >= 'A' && area[1] <= 'Z' && area[2] >= 4 &&
		       area[2] <= area.size()) {
			const auto entry = area.subspan(0, area[2]);
			const auto data  = entry.subspan(4);
			if (StartsWith(entry, "ST")) {
				break;
			}
			if (StartsWith(entry, "CE") && entry[3] == 1 &&
			    data.size() == 24) {
				next = std::array<uint32_t, 3>{Le32(data, 0),
				                               Le32(data, 8),
				                               Le32(data, 16)};
			} else {
				visit(std::string_view(reinterpret_cast<const char*>(
				                               entry.data()),
				                       2),
				      entry[3],
				      data);
			}
			area = area.subspan(entry.size());
		}
		if (!next || (*next)[2] == 0 || (*next)[2] > SectorSize ||
		    !budget.TakeBytes((*next)[2])) {
			return;
		}
		continuation.assign((*next)[2], 0);
		const auto offset = static_cast<int64_t>((*next)[0]) * SectorSize +
		                    (*next)[1];
		if (!image.Read(offset, continuation)) {
			return;
		}
		area = continuation;
	}
}

// What a record's Rock Ridge entries say: RRIP 4.1.4 NM, 4.1.5.1 CL (a
// relocated folder's place), 4.1.5.3 RE (the relocated folder itself).
struct RockRidgeEntries {
	std::optional<std::string> name = {};
	std::optional<uint32_t> child   = {};
	bool relocated                  = false;
};

RockRidgeEntries ReadRockRidge(const CookedTrack& image, const Record& record,
                               const uint8_t susp_skip, Budget& budget)
{
	RockRidgeEntries entries = {};
	if (record.sys_use.size() < susp_skip) {
		return entries;
	}
	bool continues = false;
	WalkSusp(image,
	         record.sys_use.subspan(susp_skip),
	         budget,
	         [&](std::string_view signature, uint8_t version, std::span<const uint8_t> data) {
		         if (version != 1) {
			         return;
		         }
		         if (signature == "CL" && data.size() == 8) {
			         entries.child = Le32(data, 0);
			         return;
		         }
		         if (signature == "RE") {
			         entries.relocated = true;
			         return;
		         }
		         if (signature != "NM" || data.empty()) {
			         return;
		         }
		         auto& name = entries.name;
		         if (!continues || !name) {
			         name = std::string();
		         }
		         continues        = false;
		         const auto flags = data[0];
		         if ((flags == 0 || flags == 1) && data.size() >= 2) {
			         name->append(data.begin() + 1, data.end());
			         continues = flags == 1;
		         } else if (flags == 2) {
			         *name += ".";
		         } else if (flags == 4) {
			         *name += "..";
		         }
	         });
	return entries;
}

struct Tree {
	Names names       = Names::Primary;
	uint32_t extent   = 0;
	uint32_t size     = 0;
	uint8_t susp_skip = 0;
};

std::optional<Record> RootOf(std::span<const uint8_t> descriptor)
{
	// ECMA-119 8.4.18: the root directory record at byte 156.
	return ParseRecord(descriptor.subspan(156, 34));
}

// libarchive takes Rock Ridge when the "." record of the primary root
// carries SUSP's SP entry and any Rock Ridge entry (choose_volume).
std::optional<uint8_t> RockRidgeSkip(const CookedTrack& image, const Record& root)
{
	std::array<uint8_t, SectorSize> sector = {};
	if (!image.Read(static_cast<int64_t>(root.extent) * SectorSize, sector)) {
		return {};
	}
	const auto dot = ParseRecord(sector);
	if (!dot || !StartsWith(dot->sys_use, "SP\x07\x01\xbe\xef") ||
	    dot->sys_use.size() < 7) {
		return {};
	}
	const auto skip = dot->sys_use[6];
	if (dot->sys_use.size() < size_t{7} + skip) {
		return {};
	}
	bool rock_ridge = false;
	Budget budget   = {};
	WalkSusp(image,
	         dot->sys_use.subspan(size_t{7} + skip),
	         budget,
	         [&](std::string_view signature, uint8_t version, std::span<const uint8_t> data) {
		         if (version != 1) {
			         return;
		         }
		         if (signature == "NM" || signature == "PX" ||
		             signature == "RE" || signature == "SL" ||
		             signature == "TF" ||
		             (signature == "CL" && data.size() == 8) ||
		             (signature == "PN" && data.size() == 16)) {
			         rock_ridge = true;
		         }
	         });
	if (!rock_ridge) {
		return {};
	}
	return skip;
}

std::optional<Tree> ChooseTree(const CookedTrack& image)
{
	std::array<uint8_t, SectorSize> descriptor = {};
	std::optional<Record> primary              = {};
	std::optional<Record> joliet               = {};
	for (int i = 0; i < MaxDescriptors; ++i) {
		if (!image.Read((FirstDescriptor + i) * SectorSize, descriptor) ||
		    !StartsWith(std::span(descriptor).subspan(1), "CD001")) {
			return {};
		}
		const auto type = descriptor[0];
		if (type == 255) {
			break;
		}
		const auto escape = std::span<const uint8_t>(descriptor).subspan(88, 3);
		if (type == 1 && !primary) {
			primary = RootOf(descriptor);
		} else if (type == 2 && !joliet &&
		           (StartsWith(escape, "%/@") || StartsWith(escape, "%/C") ||
		            StartsWith(escape, "%/E"))) {
			joliet = RootOf(descriptor);
		}
	}
	if (!primary) {
		return {};
	}
	if (const auto skip = RockRidgeSkip(image, *primary)) {
		return Tree{Names::RockRidge, primary->extent, primary->size, *skip};
	}
	if (joliet) {
		return Tree{Names::Joliet, joliet->extent, joliet->size, 0};
	}
	return Tree{Names::Primary, primary->extent, primary->size, 0};
}

RockRidgeEntries EntriesOf(const CookedTrack& image, const Tree& tree,
                           const Record& record, Budget& budget)
{
	switch (tree.names) {
	case Names::Joliet: return {JolietName(record.ident), {}, false};
	case Names::RockRidge: {
		auto entries = ReadRockRidge(image, record, tree.susp_skip, budget);
		if (!entries.name) {
			entries.name = PrimaryName(record.ident);
		}
		return entries;
	}
	case Names::Primary: return {PrimaryName(record.ident), {}, false};
	}
	return {};
}

// The name becomes a component of a host path.
bool IsPlainComponent(const std::string& name)
{
	return !name.empty() && name != "." && name != ".." &&
	       name.find_first_of(std::string_view("/\\\0", 3)) == std::string::npos;
}

// A relocated folder's size, from the "." record at its start.
std::optional<uint32_t> FolderSize(const CookedTrack& image,
                                   const uint32_t extent, Budget& budget)
{
	std::array<uint8_t, SectorSize> sector = {};
	if (!budget.TakeBytes(SectorSize) ||
	    !image.Read(static_cast<int64_t>(extent) * SectorSize, sector)) {
		return {};
	}
	const auto dot = ParseRecord(sector);
	if (!dot || !IsSelfOrParent(*dot) || dot->extent != extent) {
		return {};
	}
	return dot->size;
}

// Each folder the walk reaches is kept once, with its parent; a path is built
// only for the file found.
struct Folder {
	uint32_t extent  = 0;
	uint32_t size    = 0;
	size_t parent    = 0;
	int depth        = 0;
	std::string name = {};
};

std::string PathOf(const std::vector<Folder>& folders, size_t index,
                   const std::string& leaf)
{
	std::vector<const std::string*> names = {};
	for (; index != 0; index = folders[index].parent) {
		names.push_back(&folders[index].name);
	}
	std::string path = {};
	for (auto it = names.rbegin(); it != names.rend(); ++it) {
		path += **it;
		path += '/';
	}
	return path + leaf;
}

} // namespace

std::optional<std::string> IsoPathOfExtent(const std::filesystem::path& image_path,
                                           const uint32_t extent, const uint32_t size)
{
	const auto track = ImageDataTrack(image_path);
	if (!track) {
		return {};
	}
	return IsoPathOfExtent(CookedTrack(*track), extent, size);
}

std::optional<std::string> IsoPathOfExtent(const CookedTrack& image,
                                           const uint32_t extent, const uint32_t size)
{
	const auto tree = ChooseTree(image);
	if (!tree) {
		return {};
	}
	std::vector<Folder> folders = {
	        {tree->extent, tree->size, 0, 0, {}}
        };
	std::vector<size_t> pending         = {0};
	std::unordered_set<uint32_t> queued = {tree->extent};
	std::vector<uint8_t> bytes          = {};
	Budget budget                       = {};

	while (!pending.empty()) {
		const auto index = pending.back();
		pending.pop_back();
		const auto dir = folders[index];
		if (dir.size > MaxDirectorySize || !budget.TakeBytes(dir.size)) {
			augra::log_warn(LogComponent,
			                "ISO 9660 directories past what one walk reads");
			return {};
		}
		bytes.assign(dir.size, 0);
		if (!image.Read(static_cast<int64_t>(dir.extent) * SectorSize, bytes)) {
			return {};
		}
		const std::span<const uint8_t> all = bytes;
		size_t at                          = 0;
		while (at < all.size()) {
			// ECMA-119 6.8.1.1: records never cross a sector; a
			// zero length byte ends the sector's records.
			if (all[at] == 0) {
				at = (at / SectorSize + 1) * SectorSize;
				continue;
			}
			const auto record = ParseRecord(all.subspan(at));
			if (!record) {
				break;
			}
			if (!budget.TakeRecord()) {
				augra::log_warn(LogComponent,
				                "ISO 9660 directories past what one walk reads");
				return {};
			}
			at += record->length;
			if (IsSelfOrParent(*record)) {
				continue;
			}
			const auto entries = EntriesOf(image, *tree, *record, budget);
			const auto& name = entries.name;
			// libarchive hides rr_moved at the root and its RE
			// folders; each is listed where its CL record stands.
			if (!name || name->size() > MaxNameBytes ||
			    !IsPlainComponent(*name) || entries.relocated ||
			    (dir.depth == 0 && record->is_dir &&
			     tree->names == Names::RockRidge &&
			     (*name == "rr_moved" || *name == ".rr_moved"))) {
				continue;
			}
			auto child = std::optional<std::pair<uint32_t, uint32_t>>();
			if (entries.child) {
				if (const auto child_size = FolderSize(image,
				                                       *entries.child,
				                                       budget)) {
					child = std::pair(*entries.child, *child_size);
				}
			} else if (record->is_dir) {
				child = std::pair(record->extent, record->size);
			}
			if (child) {
				if (dir.depth < MaxDepth &&
				    queued.insert(child->first).second) {
					if (queued.size() > MaxDirectories) {
						return {};
					}
					folders.push_back({child->first,
					                   child->second,
					                   index,
					                   dir.depth + 1,
					                   *name});
					pending.push_back(folders.size() - 1);
				}
			} else if (record->extent == extent && record->size == size) {
				return PathOf(folders, index, *name);
			}
		}
	}
	return {};
}

} // namespace ArchiveMount
