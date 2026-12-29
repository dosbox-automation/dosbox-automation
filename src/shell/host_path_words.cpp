// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#include "shell/host_path_words.h"

#include "dos/archive/member_path.h"
#include "misc/unicode.h"
#include "utils/checks.h"
#include "utils/string_utils.h"

#include <algorithm>
#include <filesystem>
#include <string_view>
#include <system_error>
#include <unordered_map>

CHECK_NARROWING();

namespace HostPathWords {

namespace {

constexpr std::string_view Blanks = " \t";

std::unordered_map<std::string, std::string> originals = {};

std::string ToDos(const std::string& text, const uint16_t code_page)
{
	return utf8_to_dos(text,
	                   DosStringConvertMode::WithControlCodes,
	                   UnicodeFallback::Box,
	                   code_page);
}

std::string FromDos(const std::string& text, const uint16_t code_page)
{
	return dos_to_utf8(text, DosStringConvertMode::NoSpecialCharacters, code_page);
}

// The end of the command's name, or npos when it takes no host path.
size_t EndOfHostPathCommand(const std::string& line)
{
	const auto start = line.find_first_not_of(" \t@");
	if (start == std::string::npos) {
		return std::string::npos;
	}
	const auto end = std::min(line.find_first_of(Blanks, start), line.size());
	auto name = line.substr(start, end - start);
	if (const auto folder = name.find_last_of("\\:");
	    folder != std::string::npos) {
		name.erase(0, folder + 1);
	}
	for (const auto* command : {"MOUNT", "IMGMOUNT", "BOOT"}) {
		if (iequals(name, command) ||
		    iequals(name, std::string(command) + ".COM")) {
			return end;
		}
	}
	return std::string::npos;
}

// A batch file's %% is one % by the time the command reads the word.
std::string SinglePercent(std::string text)
{
	for (auto i = text.find("%%"); i != std::string::npos;
	     i      = text.find("%%", i + 1)) {
		text.erase(i, 1);
	}
	return text;
}

// Free when nothing else has the text, be it another original or a real path.
bool IsFreeFor(const std::string& dos_word, const std::string& original,
               const uint16_t code_page)
{
	if (const auto it = originals.find(dos_word); it != originals.end()) {
		return it->second == original;
	}
	const auto path = ArchiveMount::PathFromUtf8(FromDos(dos_word, code_page));
	std::error_code ec = {};
	return !path || !std::filesystem::exists(*path, ec);
}

std::string WordToDos(const std::string& word, const uint16_t code_page)
{
	const auto dos_text = ToDos(word, code_page);
	const auto original = SinglePercent(word);
	const auto dos_word = SinglePercent(dos_text);
	if (FromDos(dos_word, code_page) == original) {
		return dos_text;
	}
	std::string suffix = {};
	for (int n = 2; !IsFreeFor(dos_word + suffix, original, code_page); ++n) {
		suffix = "::" + std::to_string(n);
	}
	originals.insert_or_assign(dos_word + suffix, original);
	return dos_text + suffix;
}

} // namespace

std::string LineToDos(const std::string& line_utf8, const uint16_t code_page)
{
	auto pos = EndOfHostPathCommand(line_utf8);
	if (pos == std::string::npos) {
		return ToDos(line_utf8, code_page);
	}
	auto dos_line = ToDos(line_utf8.substr(0, pos), code_page);
	while (pos < line_utf8.size()) {
		const auto c = line_utf8[pos];
		if (c == '"' || Blanks.find(c) != std::string_view::npos) {
			dos_line += c;
			++pos;
			if (c != '"') {
				continue;
			}
		}
		const auto end = std::min(c == '"' ? line_utf8.find('"', pos)
		                                   : line_utf8.find_first_of(" \t\"",
		                                                             pos),
		                          line_utf8.size());
		dos_line += WordToDos(line_utf8.substr(pos, end - pos), code_page);
		pos = end;
		if (c == '"' && pos < line_utf8.size()) {
			dos_line += '"';
			++pos;
		}
	}
	return dos_line;
}

std::optional<std::string> OriginalOf(const std::string& dos_word)
{
	if (const auto it = originals.find(dos_word); it != originals.end()) {
		return it->second;
	}
	return {};
}

void Clear()
{
	originals.clear();
}

} // namespace HostPathWords
