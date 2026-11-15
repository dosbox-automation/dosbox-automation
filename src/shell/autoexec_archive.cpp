// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "shell/autoexec_archive.h"

#include "dos/archive/head_sniff.h"
#include "dos/archive/member_path.h"
#include "dos/programs/archive_images.h"
#include "dos/programs/menu_session.h"
#include "dos/programs/mount_run.h"
#include "utils/checks.h"

#include <algorithm>
#include <cstdint>
#include <system_error>

CHECK_NARROWING();

namespace AutoexecArchive {

namespace {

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
	const auto unquotable = [](const char c) {
		const auto byte = static_cast<uint8_t>(c);
		return c == '"' || byte < 0x20 || byte == 0x7f;
	};
	if (path.empty() || std::any_of(path.begin(), path.end(), unquotable)) {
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
	return *mount + " -run " + AsBatchText(run) + " -exit";
}

std::optional<std::vector<std::string>> MountLines(const std::string& path)
{
	const auto mount = MountOfC(path);
	if (!mount) {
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

} // namespace AutoexecArchive
