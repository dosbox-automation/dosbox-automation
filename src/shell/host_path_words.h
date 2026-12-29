// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#ifndef DOSBOX_HOST_PATH_WORDS_H
#define DOSBOX_HOST_PATH_WORDS_H

#include <cstdint>
#include <optional>
#include <string>

// Host paths on the engine's own command lines (AUTOEXEC.BAT, a package's
// lines). A path can hold characters the DOS code page lacks; the DOS text
// then stands for the original, which MOUNT and BOOT get back here (ada-1qhh).
namespace HostPathWords {

// The line in the code page. On a MOUNT, IMGMOUNT or BOOT line each word that
// would not come back the same is remembered under its DOS text, with "::2",
// "::3" behind it when that text already means something else.
std::string LineToDos(const std::string& line_utf8, uint16_t code_page);

// The UTF-8 word a DOS word of such a line stands for.
std::optional<std::string> OriginalOf(const std::string& dos_word);

void Clear();

} // namespace HostPathWords

#endif // DOSBOX_HOST_PATH_WORDS_H
