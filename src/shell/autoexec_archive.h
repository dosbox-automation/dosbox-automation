// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#ifndef DOSBOX_AUTOEXEC_ARCHIVE_H
#define DOSBOX_AUTOEXEC_ARCHIVE_H

#include "dos/archive/archive_source.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Design D8 and plan 5 decision 1: what an archive or a single-image
// container on the command line becomes in AUTOEXEC.BAT.
namespace AutoexecArchive {

enum class Argument { Archive, DiskContainer, CdContainer };

// By name and head bytes, as MOUNT judges them; nothing for any other path.
std::optional<Argument> Classify(const std::filesystem::path& path);

// Mounts the archive as C: and leaves the program to MOUNT -run, which
// queues the EXIT only behind a program. A run name that is no program
// name is left out; nothing when the path cannot be quoted.
std::optional<std::vector<std::string>> ArchiveLines(const std::string& path,
                                                     std::string_view run);

// MOUNT -run on the C: a game package's own MOUNT lines set up (ada-0lv8).
std::string RunOnMountedLine(std::string_view run);

// The archive as C: without -run, for a package whose [autoexec] stops at
// the prompt; nothing when the path cannot be quoted.
std::optional<std::vector<std::string>> MountLines(const std::string& path);

// The archive or folder with -run NAME and no letter, after a
// package's MOUNT lines without one; nothing when the path cannot be quoted
// or NAME is no program name.
std::optional<std::string> RunAfterLetterlessLines(const std::string& path,
                                                   std::string_view run);

// UniMenu on the current drive, after a package that stops at the prompt.
std::string MenuLine();

// DOSBox Staging's automount of a working folder's drives/<x> (autoexec.cpp,
// AutoMountDetectedDrive), for a game package's archive (ada-4q30).
struct DriveFolders {
	std::vector<std::string> lines = {};
	// What was left out, and why, for the log.
	std::vector<std::string> notes = {};
	// The folder drives that mount read-only beside the one with the sidecar.
	std::vector<std::string> sidecar_notes = {};
	bool mounts_c                          = false;
	// The same drives beside a MOUNT of the whole archive, which keeps the
	// archive's one sidecar: every folder drive mounts read-only.
	std::vector<std::string> lines_beside_archive_mount = {};
};

// read_conf gives the text of a drives/<x>.conf member, or none.
DriveFolders DriveFolderLines(
        const std::string& archive, const std::vector<ArchiveMount::Entry>& entries,
        const std::function<std::optional<std::string>(const ArchiveMount::Entry&)>& read_conf);

} // namespace AutoexecArchive

#endif
