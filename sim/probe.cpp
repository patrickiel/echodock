// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
// Runs the Echo Park DSP program from an SPI flash image and records what it outputs.
//
// probe <image.bin> [--pins hex] [--set addr=val ...] [--at frame:addr=val ...]
//       [--in silence|impulse|click:period|sine:hz:amp|noise:amp] [--frames n] [--out file.f32] [--dump]
//       [--trace x:addr ... --trace-out file.u32]  (one 24-bit word per traced address per frame)
//
// Parameters are written straight into X memory: the same as the module's SHI command
// (bit 0: address, value), without the transfer timing. --out writes stereo float32.
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "dsp56kEmu/dsp.h"
#include "dsp56kEmu/jit.h"
#include "dsp56kEmu/memory.h"
#include "dsp56kEmu/peripherals.h"
#include "dsp56kEmu/shi.h"

using Word = uint32_t;
constexpr double g_rate = 39060.0;			// 3.6864 MHz × 434 / 16 / 2560
constexpr uint32_t g_extal = 3686400;

struct Poke { uint64_t frame; uint32_t addr; Word val; };

static uint32_t hex(const char* s) { return static_cast<uint32_t>(std::strtoul(s, nullptr, 16)); }

int main(int argc, char** argv)
{
	if (argc < 2) { std::fprintf(stderr, "usage: probe image.bin [options]\n"); return 2; }

	std::vector<uint8_t> img;
	{
		std::ifstream f(argv[1], std::ios::binary);
		img.assign(std::istreambuf_iterator<char>(f), {});
	}
	if (img.size() < 7) { std::fprintf(stderr, "bad image\n"); return 1; }
	const size_t len = (img[0] << 8) | img[1];
	unsigned sum = 0;
	for (size_t i = 3; i < 3 + len; ++i) sum += img[i];
	if ((sum & 0xff) != img[2]) { std::fprintf(stderr, "checksum mismatch\n"); return 1; }
	std::vector<Word> prog;
	for (size_t i = 7; i + 3 <= 3 + len; i += 3)
		prog.push_back((img[i] << 16) | (img[i + 1] << 8) | img[i + 2]);

	std::vector<Poke> pokes;
	std::string in = "silence", outPath;
	uint64_t frames = 39060;
	Word pins = 0;
	bool dump = false;
	std::vector<std::pair<dsp56k::EMemArea, uint32_t>> traces;
	std::string traceOut;
	for (int i = 2; i < argc; ++i)
	{
		const std::string a = argv[i];
		auto next = [&]() { return i + 1 < argc ? argv[++i] : (std::fprintf(stderr, "missing value\n"), std::exit(2), ""); };
		if (a == "--pins") pins = hex(next());
		else if (a == "--set" || a == "--at")
		{
			std::string s = next();
			uint64_t fr = 0;
			if (a == "--at") { const auto c = s.find(':'); fr = std::strtoull(s.c_str(), nullptr, 10); s = s.substr(c + 1); }
			const auto eq = s.find('=');
			pokes.push_back({fr, hex(s.substr(0, eq).c_str()), hex(s.substr(eq + 1).c_str()) & 0xffffff});
		}
		else if (a == "--in") in = next();
		else if (a == "--frames") frames = std::strtoull(next(), nullptr, 10);
		else if (a == "--out") outPath = next();
		else if (a == "--dump") dump = true;
		else if (a == "--trace")
		{
			const std::string t = next();
			traces.push_back({t[0] == 'y' ? dsp56k::MemArea_Y : dsp56k::MemArea_X, hex(t.c_str() + 2)});
		}
		else if (a == "--trace-out") traceOut = next();
		else { std::fprintf(stderr, "unknown option %s\n", a.c_str()); return 2; }
	}

	dsp56k::DefaultMemoryValidator validator;
	dsp56k::Peripherals56362 periphX;
	dsp56k::PeripheralsNop periphY;
	dsp56k::Memory mem(validator, 0x10000, 0x800000, 0x200000);
	dsp56k::DSP dsp(mem, &periphX, &periphY);
	periphX.setDeviceId(0x364);
	auto cfg = dsp.getJit().getConfig();
	cfg.dynamicFastInterrupts = true;
	cfg.doLoopExitOnPendingInterrupt = true;
	cfg.supportBranchAtLoopEnd = true;	// P:$195: a BSR ends a DO loop
	dsp.getJit().setConfig(cfg);
	periphX.getEsaiClock().setExternalClockFrequency(g_extal);
	periphX.getEsaiClock().setSamplerate(static_cast<uint32_t>(g_rate));
	periphX.getPortC().hostWrite(pins);

	std::deque<std::array<Word, 2>> qin, qout;
	periphX.getEsai().setReadRxCallback([&](uint64_t& idx, dsp56k::Audio::RxFrame& f)
	{
		f.resize(2);
		std::array<Word, 2> fr{0, 0};
		if (!qin.empty()) { fr = qin.front(); qin.pop_front(); }
		f[0] = {fr[0], 0, 0, 0};
		f[1] = {fr[1], 0, 0, 0};
		++idx;
	});
	periphX.getEsai().setWriteTxCallback([&](uint64_t& idx, const dsp56k::Audio::TxFrame& f)
	{
		qout.push_back({f.size() > 0 ? f[0][0] : 0, f.size() > 1 ? f[1][0] : 0});
		++idx;
	});

	auto step = [&](uint32_t n)
	{
		const auto target = dsp.getInstructionCounter() + n;
		uint64_t execs = 0;
		while (dsp.getInstructionCounter() < target && execs++ < 4ull * n)
			dsp.exec();
	};

	for (size_t i = 0; i < prog.size(); ++i)
		mem.set(dsp56k::MemArea_P, static_cast<dsp56k::TWord>(i), prog[i]);
	dsp.setPC(0);
	bool up = false;
	for (int i = 0; i < 2000 && !up; ++i)
	{
		step(1000);
		up = periphX.getSHI().isEnabled();
	}
	if (!up) { std::fprintf(stderr, "DSP never enabled SHI, pc %06x\n", dsp.getPC().toWord()); return 1; }
	step(20000);

	auto run = [&](size_t n, auto&& gen, std::vector<float>* out)
	{
		auto toDsp = [](double f) -> Word
		{
			f = std::fmin(std::fmax(f, -1.0), 0.99999988);
			return static_cast<Word>(static_cast<int32_t>(std::lround(f * 8388608.0))) & 0xffffff;
		};
		auto fromDsp = [](Word w) { return static_cast<float>(static_cast<int32_t>(w << 8) >> 8) / 8388608.0f; };
		for (size_t i = 0; i < n; ++i)
		{
			const double s = gen();
			qin.push_back({toDsp(s), toDsp(s)});
		}
		for (int g = 0; qout.size() < n && g < 1000000; ++g)
			step(256);
		for (size_t i = 0; i < n; ++i)
		{
			std::array<Word, 2> fr{0, 0};
			if (!qout.empty()) { fr = qout.front(); qout.pop_front(); }
			if (out) { out->push_back(fromDsp(fr[0])); out->push_back(fromDsp(fr[1])); }
		}
	};

	// settle on silence with the defaults, so the smoothed values reach their targets first
	run(2000, [] { return 0.0; }, nullptr);
	for (const auto& p : pokes)
		if (p.frame == 0) mem.set(dsp56k::MemArea_X, p.addr, p.val);
	run(8000, [] { return 0.0; }, nullptr);

	if (dump)
	{
		for (char area : {'x', 'y'})
			for (uint32_t a = 0; a < 0x70; a += 8)
			{
				std::printf("%c:%02X ", area, a);
				for (uint32_t k = 0; k < 8; ++k)
					std::printf(" %06X", mem.get(area == 'x' ? dsp56k::MemArea_X : dsp56k::MemArea_Y, a + k));
				std::printf("\n");
			}
	}

	std::mt19937 rng(1);
	std::uniform_real_distribution<double> uni(-1.0, 1.0);
	uint64_t t = 0;
	double hz = 440, amp = 0.5;
	uint64_t period = 0;
	const auto c1 = in.find(':');
	if (c1 != std::string::npos)
	{
		const auto rest = in.substr(c1 + 1);
		if (in.rfind("sine", 0) == 0) { hz = std::atof(rest.c_str()); const auto c2 = rest.find(':'); if (c2 != std::string::npos) amp = std::atof(rest.c_str() + c2 + 1); }
		else if (in.rfind("noise", 0) == 0) amp = std::atof(rest.c_str());
		else if (in.rfind("click", 0) == 0) period = std::strtoull(rest.c_str(), nullptr, 10);
	}
	std::vector<uint32_t> traceData;
	auto gen = [&]() -> double
	{
		const uint64_t k = t++;
		for (const auto& tr : traces)
			traceData.push_back(mem.get(tr.first, tr.second));
		for (const auto& p : pokes)
			if (p.frame != 0 && p.frame == k) mem.set(dsp56k::MemArea_X, p.addr, p.val);
		if (in == "impulse") return k == 0 ? 0.5 : 0.0;
		if (in.rfind("click", 0) == 0) return period && k % period == 0 ? 0.5 : 0.0;
		if (in.rfind("sine", 0) == 0) return amp * std::sin(2 * M_PI * hz * k / g_rate);
		if (in.rfind("noise", 0) == 0) return amp * uni(rng);
		return 0.0;
	};

	std::vector<float> out;
	out.reserve(frames * 2);
	// one sample at a time so --at pokes land on their frame
	const size_t block = pokes.size() > 0 || !traces.empty() ? 1 : 512;
	for (uint64_t done = 0; done < frames; done += block)
		run(std::min<uint64_t>(block, frames - done), gen, &out);

	if (!outPath.empty())
	{
		std::ofstream f(outPath, std::ios::binary);
		f.write(reinterpret_cast<const char*>(out.data()), out.size() * sizeof(float));
	}
	if (!traceOut.empty())
	{
		std::ofstream f(traceOut, std::ios::binary);
		f.write(reinterpret_cast<const char*>(traceData.data()), traceData.size() * sizeof(uint32_t));
	}
	return 0;
}
