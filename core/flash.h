// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#pragma once
// The module's SPI flash (SST25VF512, 64 KB): a header and the DSP program the module sends the dock's DSP56364
// at power-up. See dumps/NOTES.md for the layout. Only images whose used part has a known SHA-256 are accepted:
// the controller writes the DSP's memory by address, and those addresses are known for this program only.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ep
{
	struct Program
	{
		std::string version;			// "1.02"
		std::string sha256;				// of the used part: header and program
		std::vector<uint32_t> words;	// 24-bit DSP words, loaded at P:0
	};

	// The SHA-256 of the used part (bytes 0 .. 3 + length) of each supported image: the same program whatever the
	// rest of the chip holds (a reader may fill it with 0xFF or anything else)
	struct KnownImage { const char* sha256; const char* version; };
	inline constexpr KnownImage KnownImages[] = {
		{"e886a61d6d5497f89530c06dc968f0bbf543d52e95f6fc1c5dcda6ac55554f45", "1.02"},
	};

	// Checks the length, the checksum and the hash. Returns an error message, or nothing on success
	std::optional<std::string> parseFlash(const std::vector<uint8_t>& _bytes, Program& _program);
	std::optional<std::string> loadFlash(const std::string& _path, Program& _program);
}
