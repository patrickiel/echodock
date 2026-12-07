// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#pragma once
// Tiny WAV reader/writer: PCM 16/24 and float32 in, float32 out. Stereo or mono.
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace wav
{
	inline bool readStereo(const std::string& _path, std::vector<float>& _dst, size_t _frames, uint32_t _rate)
	{
		std::ifstream f(_path, std::ios::binary);
		if (!f) return false;
		char hdr[12];
		f.read(hdr, 12);
		if (std::memcmp(hdr, "RIFF", 4) || std::memcmp(hdr + 8, "WAVE", 4)) return false;
		uint16_t fmt = 0, ch = 0, bits = 0;
		uint32_t rate = 0;
		while (f)
		{
			char id[4]; uint32_t len = 0;
			f.read(id, 4); f.read(reinterpret_cast<char*>(&len), 4);
			if (!f) return false;
			if (!std::memcmp(id, "fmt ", 4))
			{
				std::vector<char> b(len); f.read(b.data(), len);
				std::memcpy(&fmt, &b[0], 2); std::memcpy(&ch, &b[2], 2);
				std::memcpy(&rate, &b[4], 4); std::memcpy(&bits, &b[14], 2);
				if (fmt == 0xFFFE && len >= 26) std::memcpy(&fmt, &b[24], 2);
			}
			else if (!std::memcmp(id, "data", 4))
			{
				if (rate != _rate || !ch || (fmt != 1 && fmt != 3)) return false;
				const size_t bps = bits / 8, n = std::min<size_t>(len / (bps * ch), _frames);
				std::vector<uint8_t> raw(n * bps * ch);
				f.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
				for (size_t i = 0; i < n; ++i)
					for (size_t c = 0; c < 2; ++c)
					{
						const uint8_t* p = &raw[(i * ch + std::min<size_t>(c, ch - 1)) * bps];
						float v = 0;
						if (fmt == 3 && bits == 32) std::memcpy(&v, p, 4);
						else if (bits == 16) v = static_cast<int16_t>(p[0] | p[1] << 8) / 32768.0f;
						else if (bits == 24) v = static_cast<float>(static_cast<int32_t>((p[0] << 8 | p[1] << 16 | p[2] << 24)) >> 8) / 8388608.0f;
						else return false;
						_dst[2 * i + c] = v;
					}
				return true;
			}
			else f.seekg(len + (len & 1), std::ios::cur);
		}
		return false;
	}

	inline bool writeStereoFloat(const std::string& _path, const std::vector<float>& _src, uint32_t _rate)
	{
		std::ofstream f(_path, std::ios::binary);
		if (!f) return false;
		auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
		auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
		const uint32_t dataLen = static_cast<uint32_t>(_src.size() * 4);
		f.write("RIFF", 4); u32(36 + dataLen); f.write("WAVE", 4);
		f.write("fmt ", 4); u32(16); u16(3); u16(2); u32(_rate); u32(_rate * 8); u16(8); u16(32);
		f.write("data", 4); u32(dataLen);
		f.write(reinterpret_cast<const char*>(_src.data()), dataLen);
		return static_cast<bool>(f);
	}
}
