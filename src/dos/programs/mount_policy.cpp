// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
// Mount security policy - what paths MOUNT and drive-swap can reach.
//
// Two modes, selected by whether the webserver is running:
//
//   OwnerTrusted       (webserver off)
//     Human at the keyboard. Any path is allowed except system
//     directories (/etc, /proc, C:\Windows, etc). No whitelist.
//
//   WhitelistEnforced  (webserver on)
//     The REST API is an attack surface. Paths must be under one of:
//       1. The conf anchor - parent directory of the last -conf file,
//          or of a local dosbox.conf; never the primary conf's, and none
//          at, inside or above an engine folder (ada-fl3c).
//       2. mount_allowed_bases - extra directory roots listed in the
//          [webserver] section of the primary config file.
//       3. mount_allowed_image_roots - same, but for image files
//          (floppies, CDs). Read from the primary config too. The conf
//          anchor counts here as well, so a recipe can swap the disks
//          sitting next to its own conf without the user editing the
//          primary config.
//     Anything outside these roots is blocked, even from autoexec, and
//     the engine's config, data and cache folders even inside them.
//     System directories are always blocked in both modes.
//
// The primary config is at $HOME/.config/dosbox-automation/ (Linux),
// ~/Library/Preferences/dosbox-automation/ (macOS), or
// %LOCALAPPDATA%\dosbox-automation\ (Windows).
// It is NOT the -conf file; it is the persistent user config.
//
// Common "why is MOUNT blocked?" situations:
//   - Temp directory. \Temp, \TMP, \TmpDir and \Windows\Temp on every
//     Windows drive, %TEMP% and %TMP% are system paths, never mountable;
//     /tmp on Linux and macOS opens through mount_allowed_bases.
//   - Webserver enabled and no -conf file, or one in the home folder.
//     Conf anchor is empty, so only mount_allowed_bases paths work.
//   - Symlinks in the path. The policy rejects any path that has a
//     symlink component, even if the target is under an allowed root.
//
// IMGMOUNT is deprecated. Use MOUNT for all media types.
//

#include "mount_policy.h"
#include "dos/archive/archive_helper_client.h"
#include "dos/archive/cd_track.h"
#include "dos/archive/descriptor.h"
#include "dos/archive/member_path.h"

#include "mount_policy_system_paths.h"

#include "augra/log.h"
#include "config/config.h"
#include "dos/dos_names.h"
#include "dosbox.h"
#include "misc/cross.h"
#include "misc/support.h"
#include "misc/unicode.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <system_error>

#include "shell/host_path_words.h"
#include "utils/checks.h"
#include "utils/env_utils.h"

CHECK_NARROWING();

namespace MountPolicy {

// One-way latch, set from the emulator thread via the Bridge.
// std::atomic because the webserver handler reads it from another thread.
static std::atomic<bool> mount_locked{false};

void Lock()
{
	mount_locked.store(true, std::memory_order_release);
}

bool IsLocked()
{
	return mount_locked.load(std::memory_order_acquire);
}

// Named for the property, not today's only source of it: any future way
// to drive the guest registers here instead of adding a fourth door.
static std::atomic<bool> injection_possible{false};

void SetInjectionPossible(bool possible)
{
	injection_possible.store(possible, std::memory_order_release);
}

bool IsInjectionPossible()
{
	return injection_possible.load(std::memory_order_acquire);
}

#if defined(WIN32)
bool IsDeviceNamespacePath(const std::string& path)
{
	if (path.size() < 4) {
		return false;
	}
	return (path[0] == '\\' && path[1] == '\\' &&
	        (path[2] == '.' || path[2] == '?') && path[3] == '\\');
}
#endif

std::optional<std::filesystem::path> CanonicalizeExisting(const std::filesystem::path& host_path)
{
	auto ec     = std::error_code();
	auto result = std::filesystem::canonical(host_path, ec);
	if (ec) {
		return std::nullopt;
	}
	return result;
}

bool HasSymlinkComponent(const std::filesystem::path& canonical_path)
{
	auto ec          = std::error_code();
	auto accumulated = std::filesystem::path();

	for (const auto& component : canonical_path) {
		accumulated /= component;

		// Root components ("/" or "C:\") are never symlinks
		if (accumulated == canonical_path.root_path()) {
			continue;
		}

		if (std::filesystem::is_symlink(accumulated, ec)) {
			return true;
		}
		if (ec) {
			// Cannot stat a component - treat as hostile
			return true;
		}
	}
	return false;
}

bool IsUnderSystemPath(const std::filesystem::path& canonical_path)
{
	return IsUnderSystemPathIn(canonical_path,
	                           SystemPaths(),
	                           CarveOuts(),
	                           AncestorsFor(CurrentHostOs()));
}

bool IsUnderAnyRoot(const std::filesystem::path& canonical_path,
                    const std::vector<std::filesystem::path>& roots)
{
	const auto canonical_str = canonical_path.string();

	// Roots are expected to be canonical already (from ParsePathList
	// or from CanonicalizeExisting at the call site).
	for (const auto& root : roots) {
		if (PathIsAtOrBelow(canonical_str, root.string())) {
			return true;
		}
	}
	return false;
}

bool IsWindowsReservedDeviceName(const std::string& path_component)
{
	return DosNames::IsWindowsReservedDeviceName(path_component);
}

bool HasWindowsReservedComponent(const std::filesystem::path& raw_path)
{
	// Split on both separators by hand: on POSIX builds (where the
	// tests run) fs::path does not treat backslash as a separator.
	const auto s = raw_path.string();
	size_t start = 0;
	while (start <= s.size()) {
		auto sep = s.find_first_of("/\\", start);
		if (sep == std::string::npos) {
			sep = s.size();
		}
		if (sep > start &&
		    IsWindowsReservedDeviceName(s.substr(start, sep - start))) {
			return true;
		}
		if (sep == s.size()) {
			break;
		}
		start = sep + 1;
	}
	return false;
}

std::vector<std::filesystem::path> BuildWindowsSystemPaths(
        const std::function<std::string(const char*)>& get_env)
{
	auto result = std::vector<std::filesystem::path>{};

	auto add = [&](const std::string& p) {
		if (p.empty()) {
			return;
		}
		for (const auto& existing : result) {
			if (PathEquals(existing.string(), p)) {
				return;
			}
		}
		result.emplace_back(p);
	};

	// Literal baseline UNION environment, never environment alone: a
	// lying variable (SYSTEMROOT=C:\Temp) must not unblock the real
	// install paths, and an unset one must not empty its family.
	// Entries are compared as strings and never stat'ed, so literals
	// that do not exist on a given machine are inert.
	add("C:\\Windows");
	add("C:\\Windows\\System32");
	add("C:\\Windows\\SysWOW64");
	add("C:\\Program Files");
	add("C:\\Program Files (x86)");
	add("C:\\ProgramData");
	add("C:\\Recovery");

	auto add_env = [&](const char* var) {
		const auto val = get_env(var);
		if (val.empty()) {
			augra::log_warn("mount-policy",
			                "%s unset - literal denylist covers it",
			                var);
			return std::string();
		}
		add(val);
		return val;
	};

	const auto sysroot = add_env("SYSTEMROOT");
	if (!sysroot.empty()) {
		add(sysroot + "\\System32");
		add(sysroot + "\\SysWOW64");
	}
	add_env("ProgramFiles");
	add_env("ProgramFiles(x86)");
	add_env("ProgramData");
	const auto sysdrive = get_env("SYSTEMDRIVE");
	if (!sysdrive.empty()) {
		add(sysdrive + "\\Recovery");
	}

	// Temp is un-whitelistable on every drive letter
	for (char drive = 'A'; drive <= 'Z'; ++drive) {
		const auto d = std::string(1, drive) + ":";
		add(d + "\\Temp");
		add(d + "\\TMP");
		add(d + "\\TmpDir");
		add(d + "\\Windows\\Temp");
	}
	add(get_env("TEMP"));
	add(get_env("TMP"));

	return result;
}

// ISO 9660 primary volume descriptor at sector 16 (offset 0x8001)
static constexpr std::array<uint8_t, 5> iso9660_magic = {'C', 'D', '0', '0', '1'};

// FAT boot sector signature at offset 510
static constexpr uint16_t fat_boot_signature = 0xAA55;

// Known floppy image sizes in bytes
static bool IsKnownFloppySize(std::uintmax_t size)
{
	// Every size in the BIOS disk geometry table (bios_disk.cpp).
	// The pre-DOS-2.0 formats (160K SS8, 180K SS9, 320K DS8) and the
	// 10-sector booters (200K, 400K) matter: early-80s self-booting
	// game disks come in exactly these sizes and usually carry no FAT
	// boot signature, so the size gate is the only check that can
	// pass them. Keep in sync with disk_geometry_list - the detection
	// chain accepts what this table refuses otherwise.
	constexpr std::array<std::uintmax_t, 14> sizes = {163840,
	                                                  184320,
	                                                  204800,
	                                                  327680,
	                                                  368640,
	                                                  409600,
	                                                  737280,
	                                                  1228800,
	                                                  1474560,
	                                                  1556480,
	                                                  1720320,
	                                                  1761280,
	                                                  1884160,
	                                                  2949120};

	for (const auto& s : sizes) {
		if (size == s) {
			return true;
		}
	}
	return false;
}

static bool CheckIso9660(std::ifstream& file)
{
	std::array<uint8_t, 5> buf = {};
	file.seekg(0x8001);
	file.read(reinterpret_cast<char*>(buf.data()), buf.size());
	return file.good() && buf == iso9660_magic;
}

static bool CheckFatBootSector(std::ifstream& file)
{
	std::array<uint8_t, 2> buf = {};
	file.seekg(510);
	file.read(reinterpret_cast<char*>(buf.data()), buf.size());
	if (!file.good()) {
		return false;
	}
	// x86 little-endian: 0x55 at 510, 0xAA at 511
	const auto sig = static_cast<uint16_t>(buf[0] | (buf[1] << 8));
	return sig == fat_boot_signature;
}

static bool CheckCueSheet(const std::filesystem::path& host_path)
{
	std::ifstream file(host_path);
	if (!file.is_open()) {
		return false;
	}

	// A CUE sheet must have a FILE directive at the start of a line
	std::string line;
	while (std::getline(file, line)) {
		auto pos = line.find_first_not_of(" \t");
		if (pos != std::string::npos && line.compare(pos, 4, "FILE") == 0) {
			return true;
		}
	}
	return false;
}

bool ValidateDiskImageStructure(const std::filesystem::path& host_path)
{
	auto ec         = std::error_code();
	const auto size = std::filesystem::file_size(host_path, ec);
	if (ec || size == 0) {
		return false;
	}

	// From the native name: a narrow conversion throws on Windows outside
	// the code page. The extension is kept in a local, as the loop reads it.
	const auto extension = host_path.extension();
	auto ext             = std::string();
	for (const auto c : extension.native()) {
		const auto code = static_cast<uint32_t>(c);
		ext.push_back(code < 0x80 ? static_cast<char>(std::tolower(
		                                    static_cast<int>(code)))
		                          : '\x80');
	}
	// CUE sheets are text, check them separately
	if (ext == ".cue") {
		return CheckCueSheet(host_path);
	}

	// Known floppy sizes pass without magic byte check
	if (IsKnownFloppySize(size)) {
		return true;
	}

	std::ifstream file(host_path, std::ios::binary);
	if (!file.is_open()) {
		return false;
	}

	// Try each known format. Clear stream state between attempts
	// because a failed seek/read on a small file leaves failbit set.
	if (CheckIso9660(file)) {
		return true;
	}
	file.clear();
	if (CheckFatBootSector(file)) {
		return true;
	}

	// A raw MODE1 or MODE2 track under any name.
	return ArchiveMount::ImageDataTrack(host_path).has_value();
}

// -- Policy entry points --

VerdictHookFn verdict_hook                      = nullptr;
DriveConstructionHookFn drive_construction_hook = nullptr;

// A per-user install puts the drives folder InitPolicyConfig grants inside
// the data folder, so the engine-folder refusal lets it through.
static std::filesystem::path engine_drives_root   = {};
static std::filesystem::path drives_root_override = {};

static std::vector<std::filesystem::path> archive_folders = {};
// lib beside the executable, every plugin folder and the served resources.
static std::vector<std::filesystem::path> CodeFolders();
static std::filesystem::path start_package                = {};

static MountVerdict ValidateDirectoryMountImpl(
        const std::filesystem::path& raw_path,
        const std::filesystem::path& conf_anchor,
        const std::vector<std::filesystem::path>& allowed_bases, DirMountPolicy policy)
{
	auto verdict = MountVerdict{};

#if defined(WIN32)
	// Reserved names come first: canonicalize stats the path, and
	// stat'ing COM1 can block on a real serial port.
	if (HasWindowsReservedComponent(raw_path)) {
		verdict.reason = DenyReason::ReservedDeviceName;
		return verdict;
	}
	if (IsDeviceNamespacePath(raw_path.string())) {
		verdict.reason = DenyReason::SystemPath;
		return verdict;
	}
#endif

	const auto canonical = CanonicalizeExisting(raw_path);
	if (!canonical) {
		verdict.reason = DenyReason::DoesNotResolve;
		return verdict;
	}
	verdict.resolved = *canonical;

	// Check the original path, not the canonical result: canonical
	// already resolved through any symlinks, so it would miss them.
	if (HasSymlinkComponent(raw_path)) {
		verdict.reason = DenyReason::SymlinkComponent;
		return verdict;
	}

	if (IsUnderSystemPath(*canonical)) {
		verdict.reason = DenyReason::SystemPath;
		return verdict;
	}

	// Type check belongs to the policy, not the caller (aug-slxw);
	// runs in both modes because it is a type error, not a trust call.
	auto ec = std::error_code();
	if (!std::filesystem::is_directory(*canonical, ec) || ec) {
		verdict.reason = DenyReason::NotADirectory;
		return verdict;
	}

	// OwnerTrusted skips the whitelist: human at the keyboard,
	// no webserver, no injector can exist
	if (policy == DirMountPolicy::OwnerTrusted) {
		verdict.allowed = true;
		verdict.reason  = DenyReason::None;
		return verdict;
	}

	// Before the roots: an allowed base above an engine folder must not
	// open it.
	if (IsUnderAnyRoot(*canonical, EngineClosedFolders()) &&
	    (engine_drives_root.empty() ||
	     !IsUnderAnyRoot(*canonical, {engine_drives_root}))) {
		verdict.reason = DenyReason::EngineFolder;
		return verdict;
	}
	auto all_roots = std::vector<std::filesystem::path>{};
	if (!conf_anchor.empty()) {
		all_roots.push_back(conf_anchor);
	}
	all_roots.insert(all_roots.end(), allowed_bases.begin(), allowed_bases.end());

	if (IsUnderAnyRoot(*canonical, all_roots)) {
		verdict.allowed = true;
		verdict.reason  = DenyReason::None;
	} else {
		verdict.reason = DenyReason::OutsideWhitelist;
	}
	return verdict;
}

// Steps one to six of every host-file mount: reserved names, resolve,
// regular file, symlink component, system path, the whitelist for the
// API origin or when injection is possible (the conf anchor as a root).
static MountVerdict ValidateHostFilePath(
        const std::filesystem::path& raw_path, MountOrigin origin,
        const std::vector<std::filesystem::path>& allowed_image_roots,
        const std::filesystem::path& conf_anchor)
{
	auto verdict = MountVerdict{};

#if defined(WIN32)
	// Reserved names come first: canonicalize stats the path, and
	// stat'ing COM1 can block on a real serial port.
	if (HasWindowsReservedComponent(raw_path)) {
		verdict.reason = DenyReason::ReservedDeviceName;
		return verdict;
	}
	if (IsDeviceNamespacePath(raw_path.string())) {
		verdict.reason = DenyReason::SystemPath;
		return verdict;
	}
#endif

	const auto canonical = CanonicalizeExisting(raw_path);
	if (!canonical) {
		verdict.reason = DenyReason::DoesNotResolve;
		return verdict;
	}
	verdict.resolved = *canonical;

	// Must be a regular file
	auto ec = std::error_code();
	if (!std::filesystem::is_regular_file(*canonical, ec) || ec) {
		verdict.reason = DenyReason::NotRegularFile;
		return verdict;
	}

	// Check the original path, not the canonical result
	if (HasSymlinkComponent(raw_path)) {
		verdict.reason = DenyReason::SymlinkComponent;
		return verdict;
	}

	if (IsUnderSystemPath(*canonical)) {
		verdict.reason = DenyReason::SystemPath;
		return verdict;
	}

	// The whitelist applies to the API always, and to guest commands
	// whenever something can type on the user's behalf. The conf anchor
	// counts as a root: a conf that can autoexec a MOUNT of any image
	// cannot be given less authority than its own autoexec.
	if (origin == MountOrigin::Api || IsInjectionPossible()) {
		if (IsUnderAnyRoot(*canonical, EngineClosedFolders()) &&
		    (engine_drives_root.empty() ||
		     !IsUnderAnyRoot(*canonical, {engine_drives_root}))) {
			verdict.reason = DenyReason::EngineFolder;
			return verdict;
		}
		auto all_roots = std::vector<std::filesystem::path>{};
		if (!conf_anchor.empty()) {
			all_roots.push_back(conf_anchor);
		}
		all_roots.insert(all_roots.end(),
		                 allowed_image_roots.begin(),
		                 allowed_image_roots.end());

		if (all_roots.empty() || !IsUnderAnyRoot(*canonical, all_roots)) {
			verdict.reason = DenyReason::OutsideImageRoots;
			return verdict;
		}
	}

	verdict.allowed = true;
	verdict.reason  = DenyReason::None;
	return verdict;
}

MountVerdict ValidateNewFilePath(const std::filesystem::path& raw_path,
                                 const MountOrigin origin,
                                 const std::vector<std::filesystem::path>& allowed_image_roots,
                                 const std::filesystem::path& conf_anchor)
{
	auto verdict = MountVerdict{};

#if defined(WIN32)
	if (HasWindowsReservedComponent(raw_path)) {
		verdict.reason = DenyReason::ReservedDeviceName;
		return verdict;
	}
	if (IsDeviceNamespacePath(raw_path.string())) {
		verdict.reason = DenyReason::SystemPath;
		return verdict;
	}
#endif

	const auto name = raw_path.filename();
	auto ec         = std::error_code();
	const auto raw  = std::filesystem::absolute(raw_path, ec);
	if (ec || name.empty() || name == "." || name == "..") {
		verdict.reason = DenyReason::DoesNotResolve;
		return verdict;
	}
	const auto folder = CanonicalizeExisting(raw.parent_path());
	if (!folder) {
		verdict.reason = DenyReason::DoesNotResolve;
		return verdict;
	}
	const auto target = *folder / name;
	verdict.resolved  = target;

	if (HasSymlinkComponent(raw.parent_path())) {
		verdict.reason = DenyReason::SymlinkComponent;
		return verdict;
	}
	// A missing target sets ec too; only file_type::none is an error.
	const auto status = std::filesystem::symlink_status(target, ec);
	if (status.type() == std::filesystem::file_type::none) {
		verdict.reason = DenyReason::DoesNotResolve;
		return verdict;
	}
	if (std::filesystem::is_symlink(status)) {
		verdict.reason = DenyReason::SymlinkComponent;
		return verdict;
	}
	if (std::filesystem::exists(status) &&
	    !std::filesystem::is_regular_file(status)) {
		verdict.reason = DenyReason::NotRegularFile;
		return verdict;
	}

	if (IsUnderSystemPath(target)) {
		verdict.reason = DenyReason::SystemPath;
		return verdict;
	}
	if (IsUnderAnyRoot(target, EngineClosedFolders()) ||
	    DriveHiddenPaths(*folder).Hides(target)) {
		verdict.reason = DenyReason::EngineFolder;
		return verdict;
	}
	if (std::filesystem::is_regular_file(status)) {
		if (!start_package.empty() && target == start_package) {
			verdict.reason = DenyReason::StartPackage;
			return verdict;
		}
		if (!ValidateDiskImageStructure(target)) {
			verdict.reason = DenyReason::NotADiskImage;
			return verdict;
		}
	}

	if (origin == MountOrigin::Api || IsInjectionPossible()) {
		auto all_roots = std::vector<std::filesystem::path>{};
		if (!conf_anchor.empty()) {
			all_roots.push_back(conf_anchor);
		}
		all_roots.insert(all_roots.end(),
		                 allowed_image_roots.begin(),
		                 allowed_image_roots.end());
		if (!IsUnderAnyRoot(target, all_roots)) {
			verdict.reason = DenyReason::OutsideImageRoots;
			return verdict;
		}
	}

	verdict.allowed = true;
	verdict.reason  = DenyReason::None;
	return verdict;
}

static MountVerdict ValidateImagePathImpl(
        const std::filesystem::path& raw_path, MountOrigin origin,
        const std::vector<std::filesystem::path>& allowed_image_roots,
        const std::filesystem::path& conf_anchor)
{
	auto verdict = ValidateHostFilePath(raw_path,
	                                    origin,
	                                    allowed_image_roots,
	                                    conf_anchor);
	if (!verdict.allowed) {
		return verdict;
	}
	if (!ValidateDiskImageStructure(verdict.resolved)) {
		verdict.allowed = false;
		verdict.reason  = DenyReason::NotADiskImage;
		return verdict;
	}
	return verdict;
}

MountVerdict ValidateDirectoryMount(const std::filesystem::path& raw_path,
                                    const std::filesystem::path& conf_anchor,
                                    const std::vector<std::filesystem::path>& allowed_bases,
                                    DirMountPolicy policy)
{
	const auto verdict = ValidateDirectoryMountImpl(raw_path,
	                                                conf_anchor,
	                                                allowed_bases,
	                                                policy);
	if (verdict_hook) {
		verdict_hook(raw_path, verdict);
	}
	return verdict;
}

MountVerdict ValidateImagePath(const std::filesystem::path& raw_path,
                               MountOrigin origin,
                               const std::vector<std::filesystem::path>& allowed_image_roots,
                               const std::filesystem::path& conf_anchor)
{
	const auto verdict = ValidateImagePathImpl(raw_path,
	                                           origin,
	                                           allowed_image_roots,
	                                           conf_anchor);
	if (verdict_hook) {
		verdict_hook(raw_path, verdict);
	}
	return verdict;
}

// -- Config plumbing: primary-config-only reader --

static PolicyPaths policy_paths = {};
static bool policy_initialized  = false;

// Only these env vars are expanded in policy paths
static std::string ExpandPolicyEnvVars(const std::string& input)
{
	auto result = input;
	struct EnvMapping {
		const char* token;
		const char* var;
	};
	// Longest token first so $XDG_DATA_HOME matches before $HOME
	constexpr EnvMapping mappings[] = {
	        {"$XDG_DATA_HOME", "XDG_DATA_HOME"},
	        { "%USERPROFILE%",   "USERPROFILE"},
	        {         "$HOME",          "HOME"},
	};
	for (const auto& m : mappings) {
		auto pos = result.find(m.token);
		if (pos != std::string::npos) {
			const auto val = get_env_var(m.var);
			if (val.empty()) {
				return {};
			}
			result.replace(pos, std::strlen(m.token), val);
		}
	}
	return result;
}

static std::string TrimWhitespace(const std::string& s)
{
	auto start = s.find_first_not_of(" \t");
	if (start == std::string::npos) {
		return {};
	}
	auto end = s.find_last_not_of(" \t");
	return s.substr(start, end - start + 1);
}

static void ParsePathList(const std::string& val,
                          std::vector<std::filesystem::path>& out, int max_entries)
{
	auto stream = std::istringstream(val);
	auto entry  = std::string();
	while (std::getline(stream, entry, ';')) {
		entry = TrimWhitespace(entry);
		if (entry.empty()) {
			continue;
		}

		auto expanded = ExpandPolicyEnvVars(entry);
		if (expanded.empty()) {
			augra::log_warn("mount-policy",
			                "dropped '%s' - env var unset",
			                entry.c_str());
			continue;
		}

		auto ec        = std::error_code();
		auto canonical = std::filesystem::canonical(expanded, ec);
		if (ec) {
			augra::log_warn("mount-policy",
			                "dropped '%s' - does not resolve",
			                expanded.c_str());
			continue;
		}

		if (static_cast<int>(out.size()) >= max_entries) {
			augra::log_warn("mount-policy",
			                "ignoring '%s' - max %d entries",
			                expanded.c_str(),
			                max_entries);
			continue;
		}
		out.push_back(canonical);
	}
}

PolicyPaths ParsePolicyConfig(const std::filesystem::path& config_path)
{
	constexpr int max_entries = 5;
	auto result               = PolicyPaths{};

	auto file = std::ifstream(config_path);
	if (!file.is_open()) {
		return result;
	}

	auto in_webserver_section = false;
	auto line                 = std::string();

	while (std::getline(file, line)) {
		line = TrimWhitespace(line);
		if (line.empty() || line[0] == '#') {
			continue;
		}

		if (line[0] == '[') {
			in_webserver_section = (line.find("[webserver]") == 0);
			continue;
		}

		if (!in_webserver_section) {
			continue;
		}

		auto eq = line.find('=');
		if (eq == std::string::npos) {
			continue;
		}

		auto key = TrimWhitespace(line.substr(0, eq));
		auto val = TrimWhitespace(line.substr(eq + 1));
		if (val.empty()) {
			continue;
		}

		if (key == "mount_allowed_bases") {
			ParsePathList(val, result.allowed_bases, max_entries);
		} else if (key == "mount_allowed_image_roots") {
			ParsePathList(val, result.allowed_image_roots, max_entries);
		}
	}
	return result;
}

void InitPolicyConfig(const std::filesystem::path& primary_config_path,
                      const std::filesystem::path& command_line_package)
{
	policy_paths       = ParsePolicyConfig(primary_config_path);
	policy_initialized = true;
	start_package.clear();

	// An archive is a root of its own file only; a game folder also holds
	// the images it mounts.
	if (!command_line_package.empty()) {
		std::error_code ec   = {};
		const auto canonical = std::filesystem::canonical(command_line_package, ec);
		if (!ec) {
			policy_paths.allowed_image_roots.push_back(canonical);
			if (std::filesystem::is_directory(canonical, ec)) {
				policy_paths.allowed_bases.push_back(canonical);
			} else {
				start_package = canonical;
			}
		}
	}

	// Bundled drives/[c] auto-mount at startup (autoexec.cpp) through the
	// same MOUNT path as guest/API mounts. First-party shipped content,
	// same trust level as the conf anchor.
	engine_drives_root.clear();
	const auto drives_root = drives_root_override.empty()
	                               ? get_resource_path("drives")
	                               : drives_root_override;
	if (!drives_root.empty()) {
		std::error_code ec;
		const auto canonical = std::filesystem::canonical(drives_root, ec);
		if (!ec) {
			policy_paths.allowed_bases.push_back(canonical);
			engine_drives_root = canonical;
		}
	}

	for (const auto& p : policy_paths.allowed_bases) {
		augra::log_info("mount-policy", "allowed base: %s", p.string().c_str());
	}
	for (const auto& p : policy_paths.allowed_image_roots) {
		augra::log_info("mount-policy",
		                "allowed image root: %s",
		                p.string().c_str());
	}
}

const std::vector<std::filesystem::path>& AllowedBases()
{
	assert(policy_initialized);
	return policy_paths.allowed_bases;
}

const std::vector<std::filesystem::path>& AllowedImageRoots()
{
	assert(policy_initialized);
	return policy_paths.allowed_image_roots;
}

std::filesystem::path ConfAnchor()
{
	if (!control || control->anchor_config_path.empty()) {
		return {};
	}
	auto program_folder = std::filesystem::path();
	if (is_portable_layout()) {
		auto ec = std::error_code();
		program_folder = std::filesystem::weakly_canonical(get_config_dir(),
		                                                   ec);
	}
	auto hidden_by_drives = CodeFolders();
	for (const auto& folder : archive_folders) {
		auto ec = std::error_code();
		hidden_by_drives.push_back(
		        std::filesystem::weakly_canonical(folder, ec));
	}
	return AnchorFor(control->anchor_config_path.parent_path(),
	                 EngineClosedFolders(),
	                 program_folder,
	                 hidden_by_drives);
}

std::vector<std::filesystem::path> EngineFolders()
{
	auto folders   = std::vector<std::filesystem::path>{};
	const auto add = [&folders](const std::filesystem::path& folder) {
		auto ec = std::error_code();
		const auto canonical = std::filesystem::weakly_canonical(folder, ec);
		if (!ec && !canonical.empty()) {
			folders.push_back(canonical);
		}
	};
	if (!is_portable_layout()) {
		add(get_config_dir());
	}
	add(get_data_dir());
	add(get_cache_dir());
	for (const auto& folder : archive_folders) {
		add(folder);
	}
	return folders;
}

// The resource folder the webserver serves from, whole, unless resources
// come from the working, config or program folder: then its two folders.
static std::vector<std::filesystem::path> ServedResourceFolders()
{
	auto ec = std::error_code();
	const auto web = std::filesystem::weakly_canonical(get_resource_path("webserver"),
	                                                   ec);
	if (ec || web.empty() || !web.has_parent_path()) {
		return {};
	}
	const auto parent  = web.parent_path();
	const auto is_user = [&](const std::filesystem::path& folder) {
		auto same_ec = std::error_code();
		return std::filesystem::equivalent(parent, folder, same_ec);
	};
	if (!is_user(std::filesystem::current_path(ec)) &&
	    !is_user(get_config_dir()) && !is_user(get_executable_path())) {
		return {parent};
	}
	auto folders     = std::vector<std::filesystem::path>{web};
	const auto tools = std::filesystem::weakly_canonical(
	        get_resource_path("webserver-tools"), ec);
	if (!ec && !tools.empty()) {
		folders.push_back(tools);
	}
	return folders;
}

static std::vector<std::filesystem::path> CodeFolders()
{
	auto folders = ServedResourceFolders();
	auto code    = get_plugin_path_candidates();
	code.push_back(get_executable_path() / "lib");
	for (const auto& candidate : code) {
		// weakly_canonical leaves a relative path that does not exist
		// relative.
		auto ec           = std::error_code();
		const auto folder = std::filesystem::weakly_canonical(
		        std::filesystem::absolute(candidate, ec), ec);
		if (!ec && !folder.empty()) {
			folders.push_back(folder);
		}
	}
	return folders;
}

std::vector<std::filesystem::path> EngineClosedFolders()
{
	auto folders     = EngineFolders();
	auto ec          = std::error_code();
	const auto token = std::filesystem::weakly_canonical(
	        get_config_dir() / DefaultWebserverDir, ec);
	if (!ec && !token.empty()) {
		folders.push_back(token);
	}
	for (const auto& folder : CodeFolders()) {
		folders.push_back(folder);
	}
	return folders;
}

bool OverlayFolderReachesEngineFiles(const std::filesystem::path& overlay_dir)
{
	const auto canonical = CanonicalizeExisting(overlay_dir);
	if (!canonical) {
		return true;
	}
	if (!HiddenBelow(*canonical).IsEmpty()) {
		return true;
	}
	return IsUnderAnyRoot(*canonical, EngineClosedFolders());
}

void SetArchiveFolders(std::vector<std::filesystem::path> folders)
{
	archive_folders = std::move(folders);
}

namespace {

// weakly_canonical keeps a trailing separator; the comparisons do not.
std::string ComparablePath(const std::filesystem::path& path)
{
	auto ec        = std::error_code();
	auto canonical = std::filesystem::weakly_canonical(path, ec);
	if (ec) {
		return {};
	}
	if (canonical.has_parent_path() && canonical.filename().empty()) {
		canonical = canonical.parent_path();
	}
	auto text = std::string();
	try {
		text = ArchiveMount::PathToUtf8(canonical);
	} catch (const std::system_error&) {
		// An unpaired surrogate; callers hide what they cannot compare.
		return {};
	}
#if defined(WIN32) || defined(__APPLE__)
	// Mostly case-insensitive volumes: hiding too much is the safe side.
	std::transform(text.begin(), text.end(), text.begin(), [](const unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
#endif
	return text;
}

// What a host loads as code: .dll, .dylib, .so and versioned .so.N.
bool IsLoadableLibraryName(const std::filesystem::path& name)
{
	auto text = std::string();
	try {
		text = ArchiveMount::PathToUtf8(name);
	} catch (const std::system_error&) {
		return true;
	}
	std::transform(text.begin(), text.end(), text.begin(), [](const unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return text.ends_with(".dll") || text.ends_with(".dylib") ||
	       text.ends_with(".so") || text.find(".so.") != std::string::npos;
}

} // namespace

bool HiddenPaths::IsEmpty() const
{
	return folders.empty() && files.empty() && code_in.empty();
}

bool HiddenPaths::Hides(const std::filesystem::path& host_path) const
{
	if (IsEmpty()) {
		return false;
	}
	// weakly_canonical keeps a link whose target is missing as it stands.
	auto ec = std::error_code();
	if (std::filesystem::is_symlink(std::filesystem::symlink_status(host_path, ec)) &&
	    !std::filesystem::exists(host_path, ec)) {
		return true;
	}
	const auto path = ComparablePath(host_path);
	if (path.empty()) {
		return true;
	}
	const auto below = [&](const auto& folder) {
		return PathIsAtOrBelow(path, ArchiveMount::PathToUtf8(folder));
	};
	const auto equal = [&](const auto& file) {
		return PathEquals(path, ArchiveMount::PathToUtf8(file));
	};
	const auto library = [&](const auto& folder) {
		const auto stored = ArchiveMount::PathFromUtf8(path);
		return stored && IsLoadableLibraryName(stored->filename()) &&
		       PathEquals(ArchiveMount::PathToUtf8(stored->parent_path()),
		                  ArchiveMount::PathToUtf8(folder));
	};
	return std::any_of(folders.begin(), folders.end(), below) ||
	       std::any_of(files.begin(), files.end(), equal) ||
	       std::any_of(code_in.begin(), code_in.end(), library);
}

bool HiddenPaths::HoldsAny(const std::filesystem::path& host_path) const
{
	if (IsEmpty()) {
		return false;
	}
	const auto path = ComparablePath(host_path);
	if (path.empty()) {
		return true;
	}
	const auto inside = [&](const auto& entry) {
		return PathIsAtOrBelow(ArchiveMount::PathToUtf8(entry), path);
	};
	return std::any_of(folders.begin(), folders.end(), inside) ||
	       std::any_of(files.begin(), files.end(), inside) ||
	       std::any_of(code_in.begin(), code_in.end(), inside);
}

HiddenPaths HiddenBelow(const std::filesystem::path& drive_root)
{
	auto hidden     = HiddenPaths{};
	const auto root = ComparablePath(drive_root);
	if (root.empty()) {
		return hidden;
	}
	const auto below = [&root](const std::string& path) {
		return !path.empty() && !PathEquals(path, root) &&
		       PathIsAtOrBelow(path, root);
	};
	for (const auto& folder : EngineClosedFolders()) {
		if (const auto path = ComparablePath(folder); below(path)) {
			if (auto stored = ArchiveMount::PathFromUtf8(path)) {
				hidden.folders.push_back(std::move(*stored));
			}
		}
	}
	for (const auto& file :
	     {get_primary_config_path(),
	      get_executable_file(),
	      ArchiveMount::ArchiveHelperClient::DefaultHelperPath()}) {
		if (const auto path = ComparablePath(file); below(path)) {
			if (auto stored = ArchiveMount::PathFromUtf8(path)) {
				hidden.files.push_back(std::move(*stored));
			}
		}
	}
	return hidden;
}

HiddenPaths DriveHiddenPaths(const std::filesystem::path& drive_root)
{
	auto hidden     = HiddenPaths{};
	const auto root = ComparablePath(drive_root);
	const auto keep = [](std::vector<std::filesystem::path>& list,
	                     const std::string& path) {
		if (auto stored = ArchiveMount::PathFromUtf8(path)) {
			list.push_back(std::move(*stored));
		}
	};
	for (const auto& folder : EngineClosedFolders()) {
		const auto path = ComparablePath(folder);
		if (!path.empty() && (root.empty() || !PathIsAtOrBelow(root, path))) {
			keep(hidden.folders, path);
		}
	}
	auto files = std::vector<std::filesystem::path>{
	        get_primary_config_path(),
	        get_executable_file(),
	        ArchiveMount::ArchiveHelperClient::DefaultHelperPath()};
	// The scripts the packages ship; a tarball's launcher lies above bin/.
	for (const auto& folder :
	     {get_executable_path(), get_executable_path() / ".."}) {
		for (const auto* name : {DOSBOX_PROJECT_NAME,
		                         "dosboxctl",
		                         "cheat-workbench.sh",
		                         "cheat-workbench.cmd"}) {
			files.push_back(folder / name);
		}
	}
	for (const auto& file : files) {
		if (const auto path = ComparablePath(file); !path.empty()) {
			keep(hidden.files, path);
		}
	}
	if (const auto path = ComparablePath(get_executable_path()); !path.empty()) {
		keep(hidden.code_in, path);
	}
	return hidden;
}

void SetDrivesRootOverride(const std::filesystem::path& drives_root)
{
	drives_root_override = drives_root;
}

std::filesystem::path AnchorFor(const std::filesystem::path& conf_dir,
                                const std::vector<std::filesystem::path>& engine_folders,
                                const std::filesystem::path& portable_program_folder,
                                const std::vector<std::filesystem::path>& hidden_by_drives)
{
	// The portable program folder holds the primary conf and the token file.
	if (!portable_program_folder.empty() &&
	    PathIsAtOrBelow(portable_program_folder.string(), conf_dir.string())) {
		return {};
	}
	// A folder above an engine folder opens it from the outside.
	for (const auto& folder : engine_folders) {
		if (PathIsAtOrBelow(conf_dir.string(), folder.string())) {
			return {};
		}
		const bool hidden_anyway = std::find(hidden_by_drives.begin(),
		                                     hidden_by_drives.end(),
		                                     folder) !=
		                           hidden_by_drives.end();
		if (!hidden_anyway &&
		    PathIsAtOrBelow(folder.string(), conf_dir.string())) {
			return {};
		}
	}
	return conf_dir;
}

ArchiveVerdict ValidateArchivePath(
        const std::filesystem::path& raw_path, const MountOrigin origin,
        const std::vector<std::filesystem::path>& allowed_image_roots,
        const std::filesystem::path& conf_anchor, const bool sequential_allowed)
{
	ArchiveVerdict out = {};
	out.verdict = ValidateHostFilePath(raw_path, origin, allowed_image_roots, conf_anchor);
	if (out.verdict.allowed) {
		const int fd = ArchiveMount::OpenReadOnlyShared(out.verdict.resolved);
		if (fd < 0) {
			out.verdict.allowed = false;
			out.verdict.reason  = DenyReason::NotRegularFile;
		} else {
			out.sniff = ArchiveMount::SniffFile(fd);
			ArchiveMount::CloseDescriptor(fd);
			// ada-deu0: a cue sheet, or a raw track under an .iso name.
			const bool cd_image = out.sniff.kind == ArchiveMount::HeadKind::Unknown &&
			                      ArchiveMount::CdImageTrack(out.verdict.resolved);
			if (cd_image) {
				out.sniff = {ArchiveMount::HeadKind::Iso9660,
				             ArchiveMount::Access::PerMember};
			}
			if (out.sniff.kind == ArchiveMount::HeadKind::Unknown) {
				out.verdict.allowed = false;
				out.verdict.reason  = DenyReason::NotAnArchive;
			} else if (!cd_image && out.sniff.kind == ArchiveMount::HeadKind::Iso9660 &&
			           !ArchiveMount::IsIsoName(ArchiveMount::PathToUtf8(
			                   raw_path.filename()))) {
				// D12: the name and the bytes agree, for an ISO
				// too.
				out.verdict.allowed = false;
				out.verdict.reason  = DenyReason::NotAnArchive;
			} else if (!sequential_allowed && out.sniff.access &&
			           *out.sniff.access == ArchiveMount::Access::Sequential &&
			           // Plan 4b: one compressed image is one pass
			           // for one member.
			           ArchiveMount::ContainerKindByName(
			                   out.verdict.resolved) != out.sniff.kind) {
				out.verdict.allowed = false;
				out.verdict.reason = DenyReason::ArchiveSequential;
			}
		}
	}
	if (verdict_hook) {
		verdict_hook(raw_path, out.verdict);
	}
	return out;
}

DenyReason DenyReasonForArchiveError(const ArchiveMount::Error error)
{
	using ArchiveMount::Error;
	switch (error) {
	case Error::None: return DenyReason::None;
	case Error::NotAnArchive: return DenyReason::NotAnArchive;
	case Error::TooLarge:
	case Error::TooManyEntries: return DenyReason::ArchiveTooLarge;
	case Error::Encrypted: return DenyReason::ArchiveEncrypted;
	case Error::MultiVolume: return DenyReason::ArchiveMultiVolume;
	case Error::SolidUnsupported:
		return DenyReason::ArchiveSolidUnsupported;
	case Error::EntryRejected: return DenyReason::ArchiveEntryRejected;
	case Error::Changed: return DenyReason::ArchiveChanged;
	case Error::Unsupported: return DenyReason::ArchiveUnsupported;
	case Error::HelperFailed:
	case Error::Timeout: return DenyReason::ArchiveHelperFailed;
	case Error::OpenFailed:
	case Error::Corrupt:
	case Error::NotFound: return DenyReason::ArchiveCorrupt;
	}
	return DenyReason::ArchiveCorrupt;
}

const char* DenyReasonText(const DenyReason reason)
{
	switch (reason) {
	case DenyReason::None: return "";
	case DenyReason::DoesNotResolve: return "path does not resolve";
	case DenyReason::NotRegularFile: return "not a regular file";
	case DenyReason::SymlinkComponent: return "symlink in path";
	case DenyReason::SystemPath: return "system path";
	case DenyReason::OutsideWhitelist: return "outside allowed directories";
	case DenyReason::OutsideImageRoots: return "outside allowed image roots";
	case DenyReason::NotADiskImage: return "not a recognized disk image";
	case DenyReason::NotADirectory: return "not a directory";
	case DenyReason::ReservedDeviceName: return "reserved device name";
	case DenyReason::NotAnArchive: return "not a recognized archive";
	case DenyReason::ArchiveTooLarge:
		return "archive over the configured caps";
	case DenyReason::ArchiveSequential: return "sequential archive format";
	case DenyReason::ArchiveSolidUnsupported: return "solid RAR 4 archive";
	case DenyReason::ArchiveEncrypted: return "encrypted archive";
	case DenyReason::ArchiveMultiVolume: return "multi-volume archive";
	case DenyReason::ArchiveUnsupported:
		return "unsupported compression method";
	case DenyReason::ArchiveEntryRejected:
		return "an entry name is not allowed";
	case DenyReason::ArchiveCorrupt: return "archive cannot be read";
	case DenyReason::ArchiveChanged:
		return "archive changed while it was read";
	case DenyReason::ArchiveHelperFailed: return "archive helper failed";
	case DenyReason::ArchiveRootNotFound:
		return "root directory not in the archive";
	case DenyReason::CacheUnavailable: return "archive cache unavailable";
	case DenyReason::SidecarBusy:
		return "the sidecar is in use by another mount";
	case DenyReason::SidecarUnavailable: return "sidecar unavailable";
	case DenyReason::ArchiveMemberNotFound:
		return "no such member in the archive";
	case DenyReason::ArchiveCueRejected:
		return "the cue sheet cannot be served from the archive";
	case DenyReason::ArchiveOnePerDrive:
		return "an archive drive takes one archive";
	case DenyReason::EngineFolder: return "dosbox-automation's own folder";
	case DenyReason::StartPackage:
		return "the game package the engine started with";
	}
	return "";
}

const char* DenyMessageId(const DenyReason reason)
{
	switch (reason) {
	case DenyReason::None: return "";
	case DenyReason::DoesNotResolve: return "PROGRAM_MOUNT_ERROR_1";
	case DenyReason::NotRegularFile:
	case DenyReason::NotADiskImage:
	case DenyReason::NotADirectory: return "PROGRAM_MOUNT_ERROR_2";
	case DenyReason::SymlinkComponent:
		return "PROGRAM_MOUNT_POLICY_SYMLINK";
	case DenyReason::OutsideWhitelist: return "PROGRAM_MOUNT_POLICY_REFUSED";
	case DenyReason::OutsideImageRoots:
		return "PROGRAM_MOUNT_POLICY_REFUSED_FILE";
	case DenyReason::SystemPath:
	case DenyReason::ReservedDeviceName:
	case DenyReason::EngineFolder: return "PROGRAM_MOUNT_POLICY_SYSTEM";
	// MAKEIMG only, with a message of its own.
	case DenyReason::StartPackage: return "";
	case DenyReason::NotAnArchive: return "PROGRAM_MOUNT_ERROR_2";
	case DenyReason::ArchiveSequential:
		return "PROGRAM_MOUNT_ARCHIVE_SEQUENTIAL";
	case DenyReason::CacheUnavailable: return "PROGRAM_MOUNT_ARCHIVE_CACHE";
	case DenyReason::ArchiveUnsupported:
		return "PROGRAM_MOUNT_ARCHIVE_UNSUPPORTED";
	case DenyReason::SidecarBusy: return "PROGRAM_MOUNT_SIDECAR_BUSY";
	case DenyReason::SidecarUnavailable:
		return "PROGRAM_MOUNT_ARCHIVE_SIDECAR";
	case DenyReason::ArchiveRootNotFound:
		return "PROGRAM_MOUNT_ARCHIVE_ROOT";
	case DenyReason::ArchiveTooLarge:
	case DenyReason::ArchiveSolidUnsupported:
	case DenyReason::ArchiveEncrypted:
	case DenyReason::ArchiveMultiVolume:
	case DenyReason::ArchiveEntryRejected:
	case DenyReason::ArchiveCorrupt:
	case DenyReason::ArchiveChanged:
	case DenyReason::ArchiveHelperFailed:
	case DenyReason::ArchiveMemberNotFound:
	case DenyReason::ArchiveCueRejected:
	case DenyReason::ArchiveOnePerDrive:
		return "PROGRAM_MOUNT_ARCHIVE_REFUSED";
	}
	return "";
}

std::string HostPathFromDos(const std::string& dos_path)
{
	if (const auto original = HostPathWords::OriginalOf(dos_path)) {
		return *original;
	}
	return dos_to_utf8(dos_path, DosStringConvertMode::NoSpecialCharacters);
}

} // namespace MountPolicy
