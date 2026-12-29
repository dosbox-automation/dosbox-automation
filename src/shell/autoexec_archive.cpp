// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "shell/autoexec_archive.h"

#include "dos/archive/archive_tree.h"
#include "dos/archive/head_sniff.h"
#include "dos/archive/member_path.h"
#include "dos/programs/archive_images.h"
#include "dos/programs/menu_session.h"
#include "dos/programs/mount_run.h"
#include "misc/unicode.h"
#include "shell/autoexec.h"
#include "shell/shell.h"
#include "utils/checks.h"
#include "utils/string_utils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <system_error>

CHECK_NARROWING();

namespace AutoexecArchive {

namespace {

// BatchFile::ReadLine keeps this much of a line after the % expansion; ours
// double every '%' but the one %PATH% of a SET PATH line.
constexpr size_t MaxLineBytes = CMD_MAXLINE - 1;

std::optional<std::string> IfItFits(std::string line)
{
	if (line.size() > MaxLineBytes) {
		return {};
	}
	return line;
}

// AUTOEXEC.BAT goes through the batch expansion, where a lone % ends the
// line and %1 or %VAR% are replaced.
std::string AsBatchText(const std::string_view text)
{
	std::string escaped = {};
	for (const char c : text) {
		escaped += c;
		if (c == '%') {
			escaped += '%';
		}
	}
	return escaped;
}

// A code page table maps only to bytes from 0x80 up, so every ASCII byte
// AUTOEXEC.BAT can hold for `text`, in whatever code page KEYB sets later,
// is one that code page 0 produces through ASCII.TXT.
std::string AsAutoexecAscii(const std::string_view text)
{
	return utf8_to_dos(std::string(text),
	                   DosStringConvertMode::WithControlCodes,
	                   UnicodeFallback::Box,
	                   0);
}

bool HasQuoteOrControl(const std::string_view bytes)
{
	return std::any_of(bytes.begin(), bytes.end(), [](const char c) {
		const auto byte = static_cast<uint8_t>(c);
		return c == '"' || byte < 0x20 || byte == 0x7f;
	});
}

bool IsQuotable(const std::string_view path)
{
	return !path.empty() && !HasQuoteOrControl(path) &&
	       !HasQuoteOrControl(AsAutoexecAscii(path));
}

} // namespace

std::optional<Argument> Classify(const std::filesystem::path& path)
{
	std::error_code ec = {};
	if (!std::filesystem::is_regular_file(path, ec)) {
		return {};
	}
	if (ArchiveMount::IsArchiveFile(path)) {
		return Argument::Archive;
	}
	if (!ArchiveMount::IsSingleImageContainer(path)) {
		return {};
	}
	switch (*ArchiveMount::ContainerKindByName(path)) {
	case ArchiveMount::HeadKind::Isz: return Argument::CdContainer;
	case ArchiveMount::HeadKind::Zip: return Argument::DiskContainer;
	default: break;
	}
	// A compressed image is the kind of the name inside its filter.
	const auto inner = ArchiveMount::PathToUtf8(path.stem());
	return ArchiveImages::KindOf(inner) == ArchiveImages::Kind::CdImage
	             ? Argument::CdContainer
	             : Argument::DiskContainer;
}

namespace {

// `drive` is "C " or "" for MOUNT to pick the letter.
std::optional<std::string> MountOf(const std::string& path,
                                   const std::string_view drive)
{
	if (!IsQuotable(path)) {
		return {};
	}
	return "@Z:\\MOUNT.COM " + std::string(drive) + "\"" +
	       AsBatchText(path) + "\"";
}

std::optional<std::string> MountOfC(const std::string& path)
{
	return MountOf(path, "C ");
}

} // namespace

std::optional<std::vector<std::string>> ArchiveLines(const std::string& path,
                                                     const std::string_view run)
{
	auto mount = MountOfC(path);
	if (!mount) {
		return {};
	}
	if (run.empty()) {
		*mount += " -run -exit";
	} else if (MountRun::IsProgramName(run)) {
		*mount += " -run " + AsBatchText(run) + " -exit";
	}
	mount = IfItFits(*mount);
	if (!mount) {
		return {};
	}
	// Reached only when MOUNT queued nothing: the prompt stands at C: as
	// for a directory argument.
	return std::vector<std::string>{"@Z:\\MOUNT.COM -u C >NUL", *mount, "@C:"};
}

std::optional<std::string> RunAfterLetterlessLines(const std::string& path,
                                                   const std::string_view run)
{
	const auto mount = MountOf(path, "");
	if (!mount || !MountRun::IsProgramName(run)) {
		return {};
	}
	return IfItFits(*mount + " -run " + AsBatchText(run) + " -exit");
}

std::optional<std::vector<std::string>> MountLines(const std::string& path)
{
	const auto mount = MountOfC(path);
	if (!mount || !IfItFits(*mount)) {
		return {};
	}
	return std::vector<std::string>{"@Z:\\MOUNT.COM -u C >NUL", *mount, "@C:"};
}

std::string MenuLine()
{
	return "@" + std::string(MenuSession::MenuProgram);
}

std::string RunOnMountedLine(const std::string_view run)
{
	return "@Z:\\MOUNT.COM C -run " + AsBatchText(run) + " -exit";
}

namespace {

constexpr auto FirstLetter = 'a';
constexpr auto LastLetter  = 'y';

std::string AsciiLower(const std::string_view text)
{
	std::string lower(text);
	std::transform(lower.begin(), lower.end(), lower.begin(), [](const unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return lower;
}

bool IsDriveLetter(const std::string_view name)
{
	if (name.size() != 1) {
		return false;
	}
	const auto letter = static_cast<char>(
	        std::tolower(static_cast<unsigned char>(name[0])));
	return letter >= FirstLetter && letter <= LastLetter;
}

// What the batch line would read as a quote, a variable, a redirection or a
// pipe, and what no line can hold.
bool HasBatchSyntax(const std::string_view bytes)
{
	return HasQuoteOrControl(bytes) ||
	       std::any_of(bytes.begin(), bytes.end(), [](const char c) {
		       return c == '%' || c == '<' || c == '>' || c == '|';
	       });
}

bool IsBatchSafe(const std::string_view value)
{
	return !HasBatchSyntax(value) && !HasBatchSyntax(AsAutoexecAscii(value));
}

// What ArchiveDrive::FoldLabel keeps; a leading '-' would be MOUNT's option.
bool IsLabelText(const std::string_view label)
{
	return !label.empty() && label.front() != '-' &&
	       std::all_of(label.begin(), label.end(), [](const char c) {
		       const auto byte = static_cast<uint8_t>(c);
		       return (byte >= 'A' && byte <= 'Z') ||
		              (byte >= 'a' && byte <= 'z') ||
		              (byte >= '0' && byte <= '9') || c == '_' || c == '-';
	       });
}

bool HasExtension(const std::string_view name,
                  const std::vector<std::string_view>& extensions)
{
	const auto lower = AsciiLower(name);
	return std::any_of(extensions.begin(),
	                   extensions.end(),
	                   [&](const std::string_view ext) {
		                   return lower.ends_with(ext);
	                   });
}

struct DriveFolder {
	// drives/<x> as the archive spells it.
	std::string spelling                          = {};
	std::vector<const ArchiveMount::Entry*> files = {};
	const ArchiveMount::Entry* conf               = nullptr;
};

// The folders under a top-level drives/, by letter, as AutoMountDetectedDrive
// finds them beside a working folder.
std::array<std::optional<DriveFolder>, LastLetter - FirstLetter + 1> FindDriveFolders(
        const std::vector<ArchiveMount::Entry>& entries)
{
	std::array<std::optional<DriveFolder>, LastLetter - FirstLetter + 1> folders = {};
	auto folder_of = [&](const char letter) -> DriveFolder& {
		auto& folder = folders[static_cast<size_t>(letter - FirstLetter)];
		if (!folder) {
			folder = DriveFolder{};
		}
		return *folder;
	};
	constexpr std::string_view DrivesSlash = "drives/";
	for (const auto& entry : entries) {
		const auto lower = AsciiLower(entry.utf8_path);
		// Staging's layout puts a drive's conf beside its folder:
		// drives/c.conf.
		if (!entry.is_dir && lower.size() == DrivesSlash.size() + 6 &&
		    lower.starts_with(DrivesSlash) && lower.ends_with(".conf") &&
		    IsDriveLetter(lower.substr(DrivesSlash.size(), 1))) {
			folder_of(lower[DrivesSlash.size()]).conf = &entry;
			continue;
		}
		const auto member = ArchiveMount::AsDriveFolderMember(entry.utf8_path,
		                                                      entry.is_dir);
		if (!member) {
			continue;
		}
		auto& folder = folder_of(member->letter);
		if (folder.spelling.empty()) {
			folder.spelling = std::string(member->folder);
		}
		if (!entry.is_dir && !member->below.empty() &&
		    member->below.find('/') == std::string_view::npos) {
			folder.files.push_back(&entry);
		}
	}
	return folders;
}

constexpr std::string_view SetPath = "@SET PATH=%PATH%;";
constexpr std::string_view ToNul   = " >NUL";

// A drive conf's PATH goes behind the PATH so far, never in its place; a
// %PATH% entry in it stands for that PATH and is dropped.
std::string PathAddition(const std::string_view value)
{
	std::string added = {};
	auto rest         = value;
	while (true) {
		const auto end   = rest.find(';');
		const auto entry = rest.substr(0, end);
		if (!entry.empty() && AsciiLower(entry) != "%path%") {
			if (!added.empty()) {
				added += ';';
			}
			added += entry;
		}
		if (end == std::string_view::npos) {
			return added;
		}
		rest.remove_prefix(end + 1);
	}
}

struct PlannedDrive {
	std::string line     = {};
	bool is_folder       = false;
	char drive           = 'C';
	bool verbose         = false;
	std::string spelling = {};
	std::string path     = {};
};

std::optional<std::string> QuotedMember(const std::string& archive,
                                        const ArchiveMount::Entry& member)
{
	const auto host = ArchiveMount::PathFromUtf8(archive);
	if (!host || !IsQuotable(member.utf8_path)) {
		return {};
	}
	return "\"" +
	       AsBatchText(ArchiveMount::PathToUtf8(
	               ArchiveMount::PathWithChain(*host, member.utf8_path))) +
	       "\"";
}

} // namespace

DriveFolders DriveFolderLines(
        const std::string& archive, const std::vector<ArchiveMount::Entry>& entries,
        const std::function<std::optional<std::string>(const ArchiveMount::Entry&)>& read_conf)
{
	DriveFolders result = {};
	const auto folders  = FindDriveFolders(entries);
	const auto any = std::any_of(folders.begin(), folders.end(), [](const auto& f) {
		return f && !f->spelling.empty();
	});
	if (!any) {
		return result;
	}
	if (!IsQuotable(archive)) {
		result.notes.push_back(
		        "drives/ left out: the archive path cannot be quoted");
		return result;
	}

	std::vector<PlannedDrive> planned = {};
	for (auto letter = FirstLetter; letter <= LastLetter; ++letter) {
		const auto& folder = folders[static_cast<size_t>(letter - FirstLetter)];
		if (!folder || folder->spelling.empty()) {
			continue;
		}
		auto settings = AutoMountSettings{};
		if (folder->conf) {
			if (const auto text = read_conf(*folder->conf)) {
				settings = AUTOEXEC_ParseDriveConfText(
				        letter,
				        archive + "/" + folder->conf->utf8_path,
				        *text);
			}
		}
		if (!settings.label.empty() && !IsLabelText(settings.label)) {
			result.notes.push_back(folder->spelling +
			                       ": label left out: " + settings.label);
			settings.label.clear();
		}
		const auto path_value = settings.path;
		settings.path         = PathAddition(path_value);
		if (!settings.path.empty() &&
		    (!IsBatchSafe(settings.path) ||
		     !IfItFits(std::string(SetPath) + settings.path))) {
			result.notes.push_back(folder->spelling +
			                       ": path left out: " + path_value);
			settings.path.clear();
		}

		const auto drive = static_cast<char>(
		        std::toupper(static_cast<unsigned char>(
		                settings.override_drive.empty()
		                        ? letter
		                        : settings.override_drive[0])));
		const auto is_floppy = (letter == 'a' || letter == 'b');
		const std::vector<std::string_view> image_extensions =
		        is_floppy
		                ? std::vector<std::string_view>{".img", ".ima"}
		                : std::vector<std::string_view>{".iso", ".cue", ".mds"};
		const auto type_takes_images = settings.type.empty() ||
		                               (is_floppy ? settings.type == "floppy"
		                                          : (settings.type == "cdrom" ||
		                                             settings.type == "iso"));

		std::vector<const ArchiveMount::Entry*> images = {};
		for (const auto* file : folder->files) {
			if (HasExtension(file->utf8_path, image_extensions)) {
				images.push_back(file);
			}
		}
		std::sort(images.begin(), images.end(), [](const auto* a, const auto* b) {
			return natural_compare(a->utf8_path, b->utf8_path);
		});

		auto line         = std::string("@Z:\\MOUNT.COM ") + drive;
		auto folder_drive = false;
		if (!images.empty() && type_takes_images) {
			auto tail = std::string(is_floppy ? " -t floppy"
			                                  : " -t iso -fs iso");
			if (is_floppy && settings.readonly) {
				tail += " -ro";
			}
			auto mounted     = 0;
			auto beyond_line = 0;
			for (const auto* image : images) {
				if (!is_floppy &&
				    HasExtension(image->utf8_path, {".mds"})) {
					result.notes.push_back(image->utf8_path +
					                       ": MOUNT reads no .mds "
					                       "inside an archive");
					continue;
				}
				const auto quoted = QuotedMember(archive, *image);
				if (!quoted) {
					result.notes.push_back(
					        image->utf8_path +
					        ": left out, the name cannot be quoted");
					continue;
				}
				// Disks stay in order: none after the first
				// that misses.
				if (beyond_line > 0 ||
				    line.size() + 1 + quoted->size() +
				                    tail.size() + ToNul.size() >
				            MaxLineBytes) {
					++beyond_line;
					continue;
				}
				line += " " + *quoted;
				++mounted;
			}
			if (beyond_line > 0) {
				result.notes.push_back(folder->spelling + ": " +
				                       std::to_string(beyond_line) +
				                       " images left out, the line for "
				                       "AUTOEXEC.BAT is full");
			}
			if (mounted == 0) {
				result.notes.push_back(
				        folder->spelling +
				        ": left out, no image MOUNT can read");
				continue;
			}
			line += tail;
		} else if (settings.type.empty() || settings.type == "dir") {
			line += " \"" + AsBatchText(archive) + "\" -root " +
			        folder->spelling;
			folder_drive = true;
			if (!settings.label.empty()) {
				line += " -label " + settings.label;
			}
			if (settings.readonly) {
				line += " -ro";
			}
		} else {
			result.notes.push_back(
			        folder->spelling +
			        ": left out, type = " + settings.type +
			        " cannot be given to a folder inside an archive");
			continue;
		}
		planned.push_back({std::move(line),
		                   folder_drive,
		                   drive,
		                   settings.verbose,
		                   folder->spelling,
		                   settings.path});
	}

	// One sidecar per archive: the folder drive on C:, where a game saves,
	// keeps it, else the first one.
	const auto is_folder = [](const PlannedDrive& p) { return p.is_folder; };
	auto owner = std::find_if(planned.begin(),
	                          planned.end(),
	                          [](const PlannedDrive& p) {
		                          return p.is_folder && p.drive == 'C';
	                          });
	if (owner == planned.end()) {
		owner = std::find_if(planned.begin(), planned.end(), is_folder);
	}
	constexpr std::string_view NoSidecar = " -nosidecar";
	for (auto it = planned.begin(); it != planned.end(); ++it) {
		const auto tail = it->verbose ? std::string_view() : ToNul;
		// Measured with the switch, so both forms leave out the same
		// drives.
		const auto reserve = it->is_folder ? NoSidecar.size() : 0;
		if (it->line.size() + reserve + tail.size() > MaxLineBytes) {
			result.notes.push_back(it->spelling +
			                       ": left out, the line is too long for "
			                       "AUTOEXEC.BAT");
			continue;
		}
		const auto read_only = it->line + std::string(NoSidecar) +
		                       std::string(tail);
		const auto kept = it->line + std::string(tail);
		if (it->is_folder && it != owner) {
			result.sidecar_notes.push_back(it->spelling +
			                               ": mounted read-only, the "
			                               "archive's sidecar goes to " +
			                               owner->spelling);
		}
		result.lines.push_back(it->is_folder && it != owner ? read_only
		                                                    : kept);
		result.lines_beside_archive_mount.push_back(
		        it->is_folder ? read_only : kept);
		if (!it->path.empty()) {
			const auto set_path = std::string(SetPath) + it->path;
			result.lines.push_back(set_path);
			result.lines_beside_archive_mount.push_back(set_path);
		}
		result.mounts_c |= (it->drive == 'C');
	}
	return result;
}

} // namespace AutoexecArchive
