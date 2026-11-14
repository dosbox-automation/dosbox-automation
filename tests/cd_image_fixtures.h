// This file is part of the dosbox-automation Project.
// License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
//
#ifndef DOSBOX_TESTS_CD_IMAGE_FIXTURES_H
#define DOSBOX_TESTS_CD_IMAGE_FIXTURES_H

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

// CD images built from a 2048-byte ISO at test run time (archives on CD
// drives, ada-deu0): raw MODE1 and MODE2 tracks and a synthetic audio tone.
namespace CdImageFixtures {

constexpr int Cooked = 2048;
constexpr int Raw    = 2352;
constexpr int Xa     = 2336;

enum class Layout { Mode1Cooked, Mode1Raw, Mode2Raw, Mode2Xa };

inline const std::filesystem::path IsoNames = "tests/files/archives/iso-names";

inline std::vector<uint8_t> ReadAll(const std::filesystem::path& path)
{
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}

inline uint8_t Bcd(const int n)
{
	return static_cast<uint8_t>(((n / 10) << 4) | (n % 10));
}

// ECMA-130 14.2 sync, 14.3 header; CD-ROM XA form 1 subheader. EDC and ECC
// stay zero: nothing on the mount path checks them.
inline std::vector<uint8_t> Wrap(const std::vector<uint8_t>& iso, const Layout layout)
{
	std::vector<uint8_t> out = {};
	const uint8_t sync[12]   = {0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0};
	const uint8_t sub[8]     = {0, 0, 0x08, 0, 0, 0, 0x08, 0};
	for (size_t lba = 0; lba * Cooked < iso.size(); ++lba) {
		const auto user = iso.begin() + static_cast<ptrdiff_t>(lba * Cooked);
		const auto at   = static_cast<int>(lba) + 150;
		const uint8_t header[3] = {Bcd(at / 4500), Bcd((at / 75) % 60), Bcd(at % 75)};
		switch (layout) {
		case Layout::Mode1Cooked: out.insert(out.end(), user, user + Cooked); break;
		case Layout::Mode1Raw:
			out.insert(out.end(), sync, sync + 12);
			out.insert(out.end(), header, header + 3);
			out.push_back(1);
			out.insert(out.end(), user, user + Cooked);
			out.insert(out.end(), 4 + 8 + 276, 0);
			break;
		case Layout::Mode2Raw:
			out.insert(out.end(), sync, sync + 12);
			out.insert(out.end(), header, header + 3);
			out.push_back(2);
			out.insert(out.end(), sub, sub + 8);
			out.insert(out.end(), user, user + Cooked);
			out.insert(out.end(), 4 + 276, 0);
			break;
		case Layout::Mode2Xa:
			out.insert(out.end(), sub, sub + 8);
			out.insert(out.end(), user, user + Cooked);
			out.insert(out.end(), 4 + 276, 0);
			break;
		}
	}
	return out;
}

inline std::vector<uint8_t> Tone(const int sectors)
{
	std::vector<uint8_t> pcm = {};
	for (int i = 0; i < sectors * Raw / 4; ++i) {
		const auto sample = static_cast<int16_t>(
		        8000 * std::sin(2 * 3.14159265 * 440 * i / 44100.0));
		for (int channel = 0; channel < 2; ++channel) {
			pcm.push_back(static_cast<uint8_t>(sample & 0xff));
			pcm.push_back(static_cast<uint8_t>((sample >> 8) & 0xff));
		}
	}
	return pcm;
}

inline void WriteBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes)
{
	std::ofstream(path, std::ios::binary)
	        .write(reinterpret_cast<const char*>(bytes.data()),
	               static_cast<std::streamsize>(bytes.size()));
}

// A one-track disc beside its cue: `stem`.bin and `stem`.cue in `folder`.
inline std::filesystem::path WriteCueDisc(const std::filesystem::path& folder,
                                          const std::string& stem,
                                          const std::vector<uint8_t>& iso,
                                          const Layout layout, const std::string& mode)
{
	WriteBytes(folder / (stem + ".bin"), Wrap(iso, layout));
	const auto cue = folder / (stem + ".cue");
	std::ofstream(cue, std::ios::binary)
	        << "FILE \"" << stem << ".bin\" BINARY\n  TRACK 01 " << mode
	        << "\n    INDEX 01 00:00:00\n";
	return cue;
}

} // namespace CdImageFixtures

#endif // DOSBOX_TESTS_CD_IMAGE_FIXTURES_H
