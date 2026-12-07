// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#include "flash.h"

#include <fstream>
#include <iterator>

#include "sha256.h"

namespace ep
{
	std::optional<std::string> parseFlash(const std::vector<uint8_t>& _bytes, Program& _program)
	{
		// u16 BE length of what follows the checksum, u8 checksum (sum of those bytes), ASCII version, the words
		if (_bytes.size() < 10 || _bytes.size() > 1024 * 1024)
			return "not an SPI flash image of the module";
		const size_t len = static_cast<size_t>(_bytes[0]) << 8 | _bytes[1];
		if (len < 7 || 3 + len > _bytes.size() || (len - 4) % 3 != 0)
			return "not an SPI flash image of the module";
		unsigned sum = 0;
		for (size_t i = 3; i < 3 + len; ++i)
			sum += _bytes[i];
		if ((sum & 0xff) != _bytes[2])
			return "checksum mismatch: a bad read?";

		const auto hash = sha256hex(_bytes.data(), 3 + len);
		const char* version = nullptr;
		for (const auto& k : KnownImages)
			if (hash == k.sha256)
				version = k.version;
		if (!version)
			return "unknown program, SHA-256 of its used part " + hash;

		_program.version = version;
		_program.sha256 = hash;
		_program.words.clear();
		for (size_t i = 7; i + 3 <= 3 + len; i += 3)
			_program.words.push_back(static_cast<uint32_t>(_bytes[i]) << 16 | static_cast<uint32_t>(_bytes[i + 1]) << 8 | _bytes[i + 2]);
		return std::nullopt;
	}

	std::optional<std::string> loadFlash(const std::string& _path, Program& _program)
	{
		std::ifstream f(_path, std::ios::binary);
		if (!f)
			return "cannot open " + _path;
		std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
		return parseFlash(bytes, _program);
	}
}
