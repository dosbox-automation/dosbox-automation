// This file is part of the augra-disk Project.
// License: GPL-3.0-or-later. Contact: augra-project@trinity2k.net
//

#include "optical/cue_parser.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace augra {

int Timestamp::to_sectors() const
{
    return minutes * 4500 + seconds * 75 + frames;
}

int64_t Timestamp::to_bytes(int sector_size) const
{
    return static_cast<int64_t>(to_sectors()) * sector_size;
}

std::string Timestamp::to_string() const
{
    char buf[12];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", minutes, seconds, frames);
    return buf;
}

Timestamp Timestamp::from_string(const std::string &s)
{
    static const std::regex re(R"~~((\d+):(\d+):(\d+))~~");
    std::smatch m;
    if (!std::regex_search(s, m, re))
        throw std::invalid_argument("invalid CUE timestamp: " + s);
    return {std::stoi(m[1]), std::stoi(m[2]), std::stoi(m[3])};
}

static const std::unordered_map<std::string, int> mode_sector_sizes = {
    {"MODE1/2048", 2048},
    {"MODE1/2352", 2352},
    {"MODE2/2336", 2336},
    {"MODE2/2352", 2352},
    {"MODE2/2048", 2048},
    {"MODE2/2324", 2324},
    {"AUDIO", 2352},
    {"CDG", 2448},
    {"CDI/2336", 2336},
    {"CDI/2352", 2352},
};

static std::string to_upper(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return std::toupper(c); });
    return s;
}

int sector_size_for_mode(const std::string &mode)
{
    auto upper = to_upper(mode);
    auto it = mode_sector_sizes.find(upper);
    if (it == mode_sector_sizes.end())
        throw std::invalid_argument("unknown CUE track mode: " + mode);
    return it->second;
}

static std::string unquote(const std::string &s)
{
    auto trimmed = s;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front())))
        trimmed.erase(trimmed.begin());
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
        trimmed.pop_back();

    if (trimmed.size() >= 2 && trimmed.front() == '"' && trimmed.back() == '"')
        return trimmed.substr(1, trimmed.size() - 2);
    return trimmed;
}

std::vector<std::pair<const CueFile *, const CueTrack *>>
CueSheet::all_tracks() const
{
    std::vector<std::pair<const CueFile *, const CueTrack *>> result;
    for (const auto &f : files)
        for (const auto &t : f.tracks)
            result.emplace_back(&f, &t);
    return result;
}

CueSheet parse_cue(const std::string &text)
{
    CueSheet sheet;
    CueFile *current_file = nullptr;
    CueTrack *current_track = nullptr;

    static const std::regex re_file_quoted(
        R"~~(FILE\s+"(.+?)"\s+(\S+))~~", std::regex::icase);
    static const std::regex re_file_unquoted(
        R"~~(FILE\s+(\S+)\s+(\S+))~~", std::regex::icase);
    static const std::regex re_track(
        R"~~(TRACK\s+(\d+)\s+(\S+))~~", std::regex::icase);
    static const std::regex re_index(
        R"~~(INDEX\s+(\d+)\s+(\S+))~~", std::regex::icase);
    static const std::regex re_pregap(
        R"~~(PREGAP\s+(\S+))~~", std::regex::icase);
    static const std::regex re_postgap(
        R"~~(POSTGAP\s+(\S+))~~", std::regex::icase);

    std::istringstream stream(text);
    std::string raw_line;

    while (std::getline(stream, raw_line)) {
        auto line = raw_line;
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front())))
            line.erase(line.begin());
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back())))
            line.pop_back();
        if (line.empty())
            continue;

        auto upper = to_upper(line);
        std::smatch m;

        if (upper.starts_with("FILE ")) {
            if (std::regex_search(line, m, re_file_quoted) ||
                std::regex_search(line, m, re_file_unquoted)) {
                sheet.files.push_back({m[1], to_upper(m[2]), {}});
                current_file = &sheet.files.back();
                current_track = nullptr;
            }
        } else if (upper.starts_with("TRACK ")) {
            if (std::regex_search(line, m, re_track) && current_file) {
                auto mode = to_upper(m[2]);
                CueTrack track;
                track.number = std::stoi(m[1]);
                track.mode = mode;
                track.sector_size = sector_size_for_mode(mode);
                current_file->tracks.push_back(std::move(track));
                current_track = &current_file->tracks.back();
            }
        } else if (upper.starts_with("INDEX ")) {
            if (std::regex_search(line, m, re_index) && current_track)
                current_track->indices[std::stoi(m[1])] =
                    Timestamp::from_string(m[2]);
        } else if (upper.starts_with("PREGAP ")) {
            if (std::regex_search(line, m, re_pregap) && current_track)
                current_track->pregap = Timestamp::from_string(m[1]);
        } else if (upper.starts_with("POSTGAP ")) {
            if (std::regex_search(line, m, re_postgap) && current_track)
                current_track->postgap = Timestamp::from_string(m[1]);
        } else if (upper.starts_with("TITLE ")) {
            auto val = unquote(line.substr(6));
            if (current_track)
                current_track->title = val;
            else
                sheet.title = val;
        } else if (upper.starts_with("PERFORMER ")) {
            auto val = unquote(line.substr(10));
            if (current_track)
                current_track->performer = val;
            else
                sheet.performer = val;
        } else if (upper.starts_with("SONGWRITER ")) {
            auto val = unquote(line.substr(11));
            if (current_track)
                current_track->songwriter = val;
            else
                sheet.songwriter = val;
        } else if (upper.starts_with("CATALOG ")) {
            auto val = line.substr(8);
            while (!val.empty() && std::isspace(static_cast<unsigned char>(val.front())))
                val.erase(val.begin());
            sheet.catalog = val;
        } else if (upper.starts_with("ISRC ")) {
            if (current_track) {
                auto val = line.substr(5);
                while (!val.empty() &&
                       std::isspace(static_cast<unsigned char>(val.front())))
                    val.erase(val.begin());
                current_track->isrc = val;
            }
        } else if (upper.starts_with("FLAGS ")) {
            if (current_track) {
                auto flags_str = to_upper(line.substr(6));
                std::istringstream fs(flags_str);
                std::string flag;
                current_track->flags.clear();
                while (fs >> flag)
                    current_track->flags.push_back(flag);
            }
        }
    }

    return sheet;
}

CueSheet parse_cue_file(const std::string &path)
{
    std::ifstream file(path);
    if (!file.is_open())
        throw std::runtime_error("cannot open CUE file: " + path);

    std::ostringstream ss;
    ss << file.rdbuf();
    return parse_cue(ss.str());
}

} // namespace augra
