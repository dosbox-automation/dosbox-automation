// This file is part of the augra-disk Project.
// License: GPL-3.0-or-later. Contact: augra-project@trinity2k.net
//

#ifndef AUGRA_DISK_OPTICAL_BIN_READER_H
#define AUGRA_DISK_OPTICAL_BIN_READER_H

#include "optical/cue_parser.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace augra {

struct TrackRange {
    int number = 0;
    std::string mode;
    int sector_size = 0;
    int64_t start_byte = 0;
    int64_t byte_length = 0;
    std::string bin_file;
    bool has_pregap = false;
    int pregap_sectors = 0;
    std::map<int, int> all_indices;

    bool is_audio() const { return mode == "AUDIO"; }
    bool is_data() const { return !is_audio(); }
    int sector_count() const;
    int64_t content_start_byte() const;
};

std::vector<TrackRange> compute_track_ranges(
    const CueSheet &sheet,
    const std::map<std::string, int64_t> &file_sizes = {});

std::vector<uint8_t> read_track_sectors(
    const std::filesystem::path &bin_path,
    const TrackRange &track);

std::vector<uint8_t> read_track_audio(
    const std::filesystem::path &bin_path,
    const TrackRange &track);

std::vector<uint8_t> strip_mode1_to_iso(const std::vector<uint8_t> &raw);

bool detect_embedded_subchannel(
    const std::filesystem::path &bin_path,
    int expected_sector_size);

void verify_sub_file(
    const std::filesystem::path &sub_path,
    const std::filesystem::path &bin_path,
    int sector_size);

} // namespace augra

#endif // AUGRA_DISK_OPTICAL_BIN_READER_H
