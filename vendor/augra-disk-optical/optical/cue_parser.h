// This file is part of the augra-disk Project.
// License: GPL-3.0-or-later. Contact: augra-project@trinity2k.net
//

#ifndef AUGRA_DISK_OPTICAL_CUE_PARSER_H
#define AUGRA_DISK_OPTICAL_CUE_PARSER_H

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace augra {

struct Timestamp {
    int minutes = 0;
    int seconds = 0;
    int frames = 0;

    int to_sectors() const;
    int64_t to_bytes(int sector_size) const;
    std::string to_string() const;

    static Timestamp from_string(const std::string &s);

    bool operator==(const Timestamp &other) const = default;
};

int sector_size_for_mode(const std::string &mode);

struct CueTrack {
    int number = 0;
    std::string mode;
    int sector_size = 0;
    std::map<int, Timestamp> indices;
    std::optional<Timestamp> pregap;
    std::optional<Timestamp> postgap;
    std::optional<std::string> title;
    std::optional<std::string> performer;
    std::optional<std::string> songwriter;
    std::optional<std::string> isrc;
    std::vector<std::string> flags;
};

struct CueFile {
    std::string filename;
    std::string file_type;
    std::vector<CueTrack> tracks;
};

struct CueSheet {
    std::vector<CueFile> files;
    std::optional<std::string> title;
    std::optional<std::string> performer;
    std::optional<std::string> songwriter;
    std::optional<std::string> catalog;

    std::vector<std::pair<const CueFile *, const CueTrack *>>
    all_tracks() const;
};

CueSheet parse_cue(const std::string &text);
CueSheet parse_cue_file(const std::string &path);

} // namespace augra

#endif // AUGRA_DISK_OPTICAL_CUE_PARSER_H
