// This file is part of the augra-disk Project.
// License: GPL-3.0-or-later. Contact: augra-project@trinity2k.net
//

#include "optical/bin_reader.h"

#include <fstream>
#include <stdexcept>

namespace augra {

int TrackRange::sector_count() const
{
    if (sector_size == 0)
        return 0;
    return static_cast<int>(byte_length / sector_size);
}

int64_t TrackRange::content_start_byte() const
{
    return start_byte +
           static_cast<int64_t>(pregap_sectors) * sector_size;
}

std::vector<TrackRange> compute_track_ranges(
    const CueSheet &sheet,
    const std::map<std::string, int64_t> &file_sizes)
{
    std::vector<TrackRange> ranges;

    for (const auto &cue_file : sheet.files) {
        const auto &tracks = cue_file.tracks;
        int64_t byte_offset = 0;

        for (size_t i = 0; i < tracks.size(); ++i) {
            const auto &track = tracks[i];

            auto idx1_it = track.indices.find(1);
            if (idx1_it == track.indices.end())
                continue;

            bool has_pregap = false;
            int start_sector = 0;
            int pregap_sectors = 0;

            auto idx0_it = track.indices.find(0);
            if (idx0_it != track.indices.end()) {
                has_pregap = true;
                start_sector = idx0_it->second.to_sectors();
                pregap_sectors =
                    idx1_it->second.to_sectors() - start_sector;
            } else if (track.pregap.has_value()) {
                start_sector = idx1_it->second.to_sectors();
                pregap_sectors = track.pregap->to_sectors();
                has_pregap = false;
            } else {
                start_sector = idx1_it->second.to_sectors();
                pregap_sectors = 0;
            }

            int end_sector;
            if (i + 1 < tracks.size()) {
                const auto &next = tracks[i + 1];
                auto next_idx0 = next.indices.find(0);
                auto next_idx1 = next.indices.find(1);
                if (next_idx0 != next.indices.end())
                    end_sector = next_idx0->second.to_sectors();
                else if (next_idx1 != next.indices.end())
                    end_sector = next_idx1->second.to_sectors();
                else
                    end_sector = start_sector;
            } else {
                auto fs_it = file_sizes.find(cue_file.filename);
                if (fs_it != file_sizes.end()) {
                    int64_t remaining = fs_it->second - byte_offset;
                    int sc = static_cast<int>(remaining / track.sector_size);
                    end_sector = start_sector + sc;
                } else {
                    end_sector = start_sector;
                }
            }

            int sc = end_sector - start_sector;
            int64_t track_bytes =
                static_cast<int64_t>(sc) * track.sector_size;

            std::map<int, int> idx_map;
            for (const auto &[k, v] : track.indices)
                idx_map[k] = v.to_sectors();

            TrackRange tr;
            tr.number = track.number;
            tr.mode = track.mode;
            tr.sector_size = track.sector_size;
            tr.start_byte = byte_offset;
            tr.byte_length = track_bytes;
            tr.bin_file = cue_file.filename;
            tr.has_pregap = has_pregap;
            tr.pregap_sectors = pregap_sectors;
            tr.all_indices = std::move(idx_map);
            ranges.push_back(std::move(tr));

            byte_offset += track_bytes;
        }
    }

    return ranges;
}

std::vector<uint8_t> read_track_sectors(
    const std::filesystem::path &bin_path,
    const TrackRange &track)
{
    std::ifstream file(bin_path, std::ios::binary);
    if (!file.is_open())
        throw std::runtime_error(
            "cannot open BIN file: " + bin_path.string());

    file.seekg(track.start_byte);
    std::vector<uint8_t> data(static_cast<size_t>(track.byte_length));
    file.read(reinterpret_cast<char *>(data.data()),
              static_cast<std::streamsize>(track.byte_length));
    return data;
}

std::vector<uint8_t> read_track_audio(
    const std::filesystem::path &bin_path,
    const TrackRange &track)
{
    std::ifstream file(bin_path, std::ios::binary);
    if (!file.is_open())
        throw std::runtime_error(
            "cannot open BIN file: " + bin_path.string());

    int64_t content_offset = track.content_start_byte();
    int64_t content_bytes =
        track.byte_length -
        static_cast<int64_t>(track.pregap_sectors) * track.sector_size;

    file.seekg(content_offset);
    std::vector<uint8_t> data(static_cast<size_t>(content_bytes));
    file.read(reinterpret_cast<char *>(data.data()),
              static_cast<std::streamsize>(content_bytes));
    return data;
}

std::vector<uint8_t> strip_mode1_to_iso(const std::vector<uint8_t> &raw)
{
    constexpr int raw_sector = 2352;
    constexpr int user_offset = 16;
    constexpr int user_size = 2048;

    std::vector<uint8_t> out;
    out.reserve((raw.size() / raw_sector) * user_size);

    for (size_t i = 0; i + raw_sector <= raw.size(); i += raw_sector)
        out.insert(out.end(),
                   raw.begin() + static_cast<ptrdiff_t>(i + user_offset),
                   raw.begin() + static_cast<ptrdiff_t>(i + user_offset + user_size));

    return out;
}

bool detect_embedded_subchannel(
    const std::filesystem::path &bin_path,
    int expected_sector_size)
{
    auto size = std::filesystem::file_size(bin_path);
    if (expected_sector_size == 2352 &&
        size % 2448 == 0 && size % 2352 != 0)
        return true;
    return false;
}

void verify_sub_file(
    const std::filesystem::path &sub_path,
    const std::filesystem::path &bin_path,
    int sector_size)
{
    auto sub_size = std::filesystem::file_size(sub_path);
    auto bin_size = std::filesystem::file_size(bin_path);

    if (sub_size % 96 != 0)
        throw std::invalid_argument(
            ".sub file size " + std::to_string(sub_size) +
            " is not a multiple of 96");

    auto expected_sectors = bin_size / static_cast<uint64_t>(sector_size);
    auto expected_sub = expected_sectors * 96;

    if (sub_size != expected_sub)
        throw std::invalid_argument(
            ".sub size mismatch: " + std::to_string(sub_size) +
            " bytes (expected " + std::to_string(expected_sub) +
            " for " + std::to_string(expected_sectors) + " sectors)");
}

} // namespace augra
