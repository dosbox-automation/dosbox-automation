// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "dos/cd_companion.h"

#include "dos/archive/member_path.h"
#include "dos/dos_names.h"
#include "utils/checks.h"

#include <algorithm>
#include <limits>
#include <system_error>
#include <utility>
#include <vector>

#if defined(WIN32)
#include <windows.h>
#endif

CHECK_NARROWING();

namespace CdCompanion {

namespace {

namespace fs = std::filesystem;

std::optional<Resolved> Refuse(std::string* why, const std::string& text)
{
	if (why) {
		*why = text;
	}
	return {};
}

// A name with a drive or a directory in it is a path from the ripper's
// machine; only its last component can mean anything here.
bool HasDirectoryPart(const std::string_view name)
{
	return name.find_first_of("/\\") != std::string_view::npos ||
	       (name.size() >= 2 && name[1] == ':');
}

std::string LastComponent(const std::string_view name)
{
	auto last = name;
	if (const auto slash = last.find_last_of("/\\");
	    slash != std::string_view::npos) {
		last.remove_prefix(slash + 1);
	} else if (last.size() >= 2 && last[1] == ':') {
		last.remove_prefix(2);
	}
	return std::string(last);
}

// ASCII case only, over the host's own spelling of names: a cue's bytes
// are whatever its ripper wrote, not UTF-8.
template <typename String>
bool EqualsIgnoringAsciiCase(const String& a, const String& b)
{
	const auto fold = [](const auto c) {
		return (c >= 'a' && c <= 'z') ? c - ('a' - 'A') : c;
	};
	return a.size() == b.size() &&
	       std::equal(a.begin(), a.end(), b.begin(), [&](const auto x, const auto y) {
		       return fold(x) == fold(y);
	       });
}

#if defined(WIN32)
// The system's ANSI code page, not the process one: the manifest makes the
// latter UTF-8, while a ripper on Windows writes the former (ada-qx4k).
UINT SystemAnsiCodePage()
{
	DWORD code_page  = 0;
	const auto chars = GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT,
	                                   LOCALE_IDEFAULTANSICODEPAGE |
	                                           LOCALE_RETURN_NUMBER,
	                                   reinterpret_cast<LPWSTR>(&code_page),
	                                   sizeof(code_page) / sizeof(wchar_t));
	return chars > 0 ? code_page : 0;
}

std::optional<fs::path> PathInCodePage(const std::string& bytes, const UINT code_page)
{
	if (bytes.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
		return {};
	}
	const auto size  = static_cast<int>(bytes.size());
	const auto chars = MultiByteToWideChar(
	        code_page, MB_ERR_INVALID_CHARS, bytes.data(), size, nullptr, 0);
	if (chars <= 0) {
		return {};
	}
	auto wide = std::wstring(static_cast<size_t>(chars), L'\0');
	if (MultiByteToWideChar(code_page,
	                        MB_ERR_INVALID_CHARS,
	                        bytes.data(),
	                        size,
	                        wide.data(),
	                        chars) != chars) {
		return {};
	}
	return fs::path(wide);
}
#endif

// A name as the cue wrote it: UTF-8 when it is valid UTF-8, else on Windows
// the system's ANSI code page; nothing when neither reads it.
std::optional<fs::path> CompanionName(const std::string& name)
{
#if defined(WIN32)
	if (auto utf8 = ArchiveMount::PathFromUtf8(name)) {
		return utf8;
	}
	const auto ansi = SystemAnsiCodePage();
	if (ansi == 0 || ansi == CP_UTF8) {
		return {};
	}
	return PathInCodePage(name, ansi);
#else
	return fs::path(name);
#endif
}

// The canonical path of candidate when it is a regular file, not a link,
// and a direct child of dir.
std::optional<fs::path> PlainChild(const fs::path& candidate, const fs::path& dir)
{
	std::error_code ec = {};
	const auto status  = fs::symlink_status(candidate, ec);
	if (ec || !fs::is_regular_file(status)) {
		return {};
	}
	auto canonical = fs::canonical(candidate, ec);
	if (ec || canonical.parent_path() != dir) {
		return {};
	}
	return canonical;
}

} // namespace

std::optional<Resolved> Resolve(const fs::path& image,
                                const std::string_view name, std::string* why)
{
	// A host call would stop at the NUL and open the file named before it.
	if (name.find('\0') != std::string_view::npos) {
		return Refuse(why, "the name holds a NUL byte");
	}
	std::error_code ec = {};
	const auto dir     = fs::canonical(image, ec).parent_path();
	if (ec) {
		return Refuse(why, "the image's directory cannot be resolved");
	}
	const auto last = LastComponent(name);
	if (last.empty() || last.front() == '.') {
		return Refuse(why, "'" + std::string(name) + "' is empty or dot-named");
	}
	if (DosNames::IsWindowsReservedDeviceName(last)) {
		return Refuse(why, "'" + last + "' is a device name");
	}
	const auto last_path = CompanionName(last);
	if (!last_path) {
		return Refuse(why, "'" + last + "' is in no code page this host reads");
	}

	if (!HasDirectoryPart(name)) {
		if (auto exact = PlainChild(dir / *last_path, dir)) {
			return Resolved{std::move(*exact), false};
		}
	}

	const auto want              = last_path->native();
	std::vector<fs::path> folded = {};
	auto it                      = fs::directory_iterator(dir, ec);
	for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
		const auto file = it->path().filename().native();
		if (file == want) {
			folded.assign(1, it->path());
			break;
		}
		if (EqualsIgnoringAsciiCase(file, want)) {
			folded.push_back(it->path());
		}
	}
	if (ec) {
		return Refuse(why, "the image's directory cannot be listed");
	}
	if (folded.empty()) {
		return Refuse(why, "no '" + last + "' beside the image");
	}
	if (folded.size() > 1) {
		return Refuse(why, "'" + last + "' is ambiguous beside the image");
	}
	auto plain = PlainChild(folded.front(), dir);
	if (!plain) {
		return Refuse(why, "'" + last + "' beside the image is not a plain file");
	}
	return Resolved{std::move(*plain), true};
}

} // namespace CdCompanion
