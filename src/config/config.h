// SPDX-FileCopyrightText:  2019-2026 The DOSBox Staging Team
// SPDX-FileCopyrightText:  2002-2021 The DOSBox Team
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 dosbox-automation contributors

#ifndef DOSBOX_CONFIG_H
#define DOSBOX_CONFIG_H

#include <cassert>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "config/setup.h"
#include "misc/std_filesystem.h"
#include "shell/command_line.h"

// clang-format off
enum class StartupVerbosity {
	//        Welcome | Early Stdout |
	Quiet, //   no    |     no       |
	Low,   //   no    |     yes      |
	High,  //   yes   |     yes      |
};
// clang-format on

struct CommandLineArguments {
	bool printconf;
	bool noprimaryconf;
	bool nolocalconf;
	bool fullscreen;
	bool list_countries;
	bool list_layouts;
	bool list_code_pages;
	bool list_shaders;
	// Design 6.1; present with an empty word when the switch had none.
	std::optional<std::string> archive_cache;
	std::optional<std::string> sidecar;
	bool version;
	bool help;
	bool eraseconf;
	bool erasemapper;
	bool noconsole;
	bool startmapper;
	bool exit;
	bool securemode;
	bool noautoexec;

	std::string working_dir;
	std::string run;
	std::string lang;
	std::string machine;
	std::vector<std::string> conf;
	std::vector<std::string> set;
	std::optional<std::vector<std::string>> editconf;

	std::optional<int> socket;
	std::optional<int> wait_pid;
	std::optional<uint64_t> parent_window;
};

class Config {
public:
	CommandLine* cmdline = nullptr;

	CommandLineArguments arguments = {};

private:
	std::deque<Section*> sections                = {};
	AutoExecSection overwritten_autoexec_section = {};
	std::string overwritten_autoexec_conf        = {};

	std::vector<std::string> parsed_settings = {};

	bool secure_mode = false;

	void ParseArguments();

	std::vector<std::string> ParseConfigLines(
	        const std::function<bool(std::string&)>& next_line,
	        const std::string& config_file_name,
	        const std::function<std::optional<std::string>(const std::string&)>&
	                autoexec_line                            = {},
	        const std::vector<std::string>& ignored_sections = {});

public:
	std::vector<std::string> startup_params                 = {};
	std::vector<std::string> config_files                   = {};
	// A conf from the command line's archive or game folder was loaded after
	// the local conf, and its MOUNT lines mount some drive and C: (ada-0lv8).
	bool package_conf_loaded  = false;
	bool package_is_folder    = false;
	bool package_mounts_drive = false;
	bool package_mounts_c     = false;
	// One of them mounts a drive without a letter.
	bool package_mounts_letterless = false;
	// Its [autoexec] is empty or ends with C:.
	bool package_ends_at_prompt = false;
	// One of its MOUNT lines takes the archive's sidecar.
	bool package_mounts_archive = false;
	// MOUNT lines for its drives/<x> folders, before its [autoexec]; the
	// second form beside a MOUNT of the whole archive, which keeps the sidecar.
	std::vector<std::string> package_drive_lines            = {};
	std::vector<std::string> package_drive_lines_beside_archive_mount = {};
	std::vector<std::string> package_drive_sidecar_notes              = {};
	std::vector<std_fs::path> loaded_config_paths_canonical = {};
	// The last -conf file or local dosbox.conf, never the primary conf: the
	// mount policy's anchor (ada-fl3c).
	std_fs::path anchor_config_path = {};

	Config(CommandLine* cmd)
	        : cmdline(cmd),
	          overwritten_autoexec_section("overwritten-autoexec")
	{
		assert(cmdline);
		startup_params = cmdline->GetArguments();
		startup_params.emplace(startup_params.begin(),
		                       cmdline->GetFileName());

		ParseArguments();
	}

	Config() = default;

	// move constructor
	Config(Config&& source) noexcept;

	// prevent copying
	Config(const Config&) = delete;

	// prevent assignment assignment
	Config& operator=(Config&& source) noexcept;
	Config& operator=(const Config&) = delete;

	~Config();

	SectionProp* AddSection(const char* section_name);
	AutoExecSection* AddAutoexecSection();

	auto begin()
	{
		return sections.begin();
	}
	auto end()
	{
		return sections.end();
	}

	Section* GetSection(const std::string_view section_name) const;
	Section* GetSectionFromProperty(const char* prop) const;

	void OverwriteAutoexec(const std::string& conf, const std::string& line);
	const AutoExecSection& GetOverwrittenAutoexecSection() const;
	const std::string& GetOverwrittenAutoexecConf() const;

	void ApplyQueuedValuesToCli(std::vector<std::string>& args) const;

	void Init() const;

	bool WriteConfig(const std_fs::path& path) const;
	bool ParseConfigFile(const std::string& type,
	                     const std::string& config_file_name);

	// Returns the line to keep, or none to leave it out.
	using AutoexecLine = std::function<std::optional<std::string>(const std::string&)>;

	// A conf that is no host file, read as ParseConfigFile reads one with
	// relative paths from base_dir; [autoexec] lines pass autoexec_line. An
	// ignored section or "section.key" is dropped, and the keys are returned.
	std::vector<std::string> ParseConfigText(
	        const std::string& type, const std::string& config_name,
	        std::string_view text, const std_fs::path& base_dir,
	        const AutoexecLine& autoexec_line                = {},
	        const std::vector<std::string>& ignored_sections = {});

	// The --set commands; with only, just the settings it accepts by
	// section and key.
	void ApplySetCommands(
	        const std::vector<std::string>& set_args, bool report_problems = true,
	        const std::function<bool(const std::string& section,
	                                 const std::string& key)>& only = {});

	// after_local runs between the local dosbox.conf and the -conf files.
	void ParseConfigFiles(const std_fs::path& config_path,
	                      const std::function<void()>& after_local = {});

	std::string SetPropertyFromCli(std::vector<std::string>& parameters);

	const std::string& GetArgumentLanguage();

	bool SecureMode() const
	{
		return secure_mode;
	}

	void SwitchToSecureMode()
	{
		secure_mode = true;
	}

	StartupVerbosity GetStartupVerbosity() const;

	// Should be called after a config setting is parsed when reading the
	// config files to store the setting parse order.
	void AppendParsedSetting(const std::string& section_name,
	                         const std::string& property_name);

	// Return the parse order of the setting during reading the config files.
	// Higher numbers means the setting was parsed later. -1 is returned if
	// the setting wasn't set in the configs.
	int GetSettingParseOrder(const std::string& section_name,
	                         const std::string& property_name);
};

using ConfigPtr = std::unique_ptr<Config>;
extern ConfigPtr control;

extern std_fs::path current_config_dir;

#endif // DOSBOX_CONFIG_H
