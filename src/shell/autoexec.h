// SPDX-FileCopyrightText:  2020-2025 The DOSBox Staging Team
// SPDX-FileCopyrightText:  2002-2021 The DOSBox Team
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 dosbox-automation contributors

#ifndef DOSBOX_AUTOEXEC_H
#define DOSBOX_AUTOEXEC_H

#include "config/setup.h"

#include <string>
#include <string_view>

// Creates or refreshes the AUTOEXEC.BAT file on the emulated Z: drive.
void AUTOEXEC_RefreshFile();

// Adds/updates environment variable to the AUTOEXEC.BAT file. Empty value
// removes the variable. If a shell is already running, it the environment is
// updated accordingly.
// The 'name' and 'value' have to be a printable, 7-bit ASCII variables.
void AUTOEXEC_SetVariable(const std::string& name, const std::string& value);

void AUTOEXEC_Init();

// The [drive] section of a drives/<x>.conf beside an auto-mounted drives/<x>.
struct AutoMountSettings {
	std::string override_drive = {};
	std::string type           = {};
	std::string label          = {};
	bool readonly              = false;
	std::string path           = {};
	bool verbose               = false;
};

// A drives/<x>.conf that is no host file, read as the one beside a folder.
AutoMountSettings AUTOEXEC_ParseDriveConfText(char dir_letter,
                                              const std::string& name,
                                              std::string_view text);

#endif
