// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#include "dock.h"

#include <algorithm>

#include "dsp56kEmu/dsp.h"
#include "dsp56kEmu/jit.h"
#include "dsp56kEmu/memory.h"
#include "dsp56kEmu/peripherals.h"
#include "dsp56kEmu/shi.h"

namespace ep
{
	namespace
	{
		constexpr uint32_t g_extal = 3686400;
		constexpr uint32_t g_perFrame = 2560;		// core cycles per frame; instructions take one or more

		uint32_t toDsp(float _f)
		{
			_f = std::clamp(_f, -1.0f, 0.99999988f);
			return static_cast<uint32_t>(static_cast<int32_t>(_f * 8388608.0f)) & 0xffffff;
		}

		float fromDsp(uint32_t _w)
		{
			return static_cast<float>(static_cast<int32_t>(_w << 8) >> 8) / 8388608.0f;
		}
	}

	Dock::Dock(const Program& _program, const uint32_t _pins)
	{
		m_validator = std::make_unique<dsp56k::DefaultMemoryValidator>();
		m_periphX = std::make_unique<dsp56k::Peripherals56362>();
		m_periphY = std::make_unique<dsp56k::PeripheralsNop>();
		// X/Y from $200000 up is the dock's SRAM (AAR0 $240000, AAR1 $200000): 512 KB, one byte per bus address. The clear (X:$57) runs one word past its end
		m_mem = std::make_unique<dsp56k::Memory>(*m_validator, 0x300000, 0x800000, 0x200000);
		m_dsp = std::make_unique<dsp56k::DSP>(*m_mem, m_periphX.get(), m_periphY.get());
		m_periphX->setDeviceId(0x364);

		auto cfg = m_dsp->getJit().getConfig();
		cfg.dynamicFastInterrupts = true;
		cfg.doLoopExitOnPendingInterrupt = true;
		cfg.supportBranchAtLoopEnd = true;		// P:$195: a BSR ends the DO loop of the parameter smoothers
		m_dsp->getJit().setConfig(cfg);

		m_periphX->getEsaiClock().setExternalClockFrequency(g_extal);
		m_periphX->getEsaiClock().setSamplerate(static_cast<uint32_t>(SampleRate));
		m_periphX->getPortC().hostWrite(_pins);

		auto& esai = m_periphX->getEsai();
		esai.setReadRxCallback([this](uint64_t& _idx, dsp56k::Audio::RxFrame& _f)
		{
			_f.resize(2);
			std::array<uint32_t, 2> fr{0, 0};
			if (!m_in.empty()) { fr = m_in.front(); m_in.pop_front(); }
			_f[0] = {fr[0], 0, 0, 0};
			_f[1] = {fr[1], 0, 0, 0};
			++_idx;
		});
		esai.setWriteTxCallback([this](uint64_t& _idx, const dsp56k::Audio::TxFrame& _f)
		{
			m_out.push_back({_f.size() > 0 ? _f[0][0] : 0, _f.size() > 1 ? _f[1][0] : 0});
			++_idx;
		});

		for (size_t i = 0; i < _program.words.size(); ++i)
			m_mem->set(dsp56k::MemArea_P, static_cast<dsp56k::TWord>(i), _program.words[i]);
		m_dsp->setPC(0);

		// the program sets up its peripherals, enables SHI and waits for the module's parameters
		for (int i = 0; i < 2000 && !m_ready; ++i)
		{
			step(1000);
			m_ready = m_periphX->getSHI().isEnabled();
		}
		if (!m_ready)
			return;
		step(20000);
		warmUp();
		std::vector<float> in(2 * 256, 0.0f), out(2 * 256);
		for (int i = 0; i < 8; ++i)
			process(in.data(), out.data(), 256);
	}

	void Dock::warmUp()
	{
		// The JIT compiles each block of the program the first time it runs, which takes milliseconds: in a host's
		// audio thread, longer than its buffer. So every block runs here once, the delay engine on (X:$0C) with each
		// mode the controller uses (X:$4A, NOTES.md), on noise and then on silence. Then the program's memory is put
		// back as it was, and the delay line emptied: the blocks that only run in their mode (Ducking's gain, Swell's
		// envelope) keep their state until then, and would start from what this left
		auto* const x = m_mem->getMemAreaPtr(dsp56k::MemArea_X);
		auto* const y = m_mem->getMemAreaPtr(dsp56k::MemArea_Y);
		const std::vector<dsp56k::TWord> keptX(x, x + InternalWords), keptY(y, y + InternalWords);
		write(0x3C, 2000 * 32);		// a delay time, so that the heads read somewhere
		write(0x0C, 1);
		std::vector<float> noise(2 * 512), silence(2 * 1024, 0.0f), out(2 * 1024);
		uint32_t seed = 1;
		for (auto& v : noise)
		{
			seed = seed * 1664525u + 1013904223u;
			v = 0.25f * (static_cast<float>(seed >> 8) / 8388608.0f - 1.0f);
		}
		for (const uint32_t mode : {0x000u, 0x001u, 0x002u, 0x40Cu, 0x100u, 0x010u, 0x020u, 0x040u, 0x0C0u})
		{
			write(0x4A, mode);
			process(noise.data(), out.data(), 512);
			process(silence.data(), out.data(), 1024);
		}
		process(silence.data(), out.data(), 1024);
		std::copy(keptX.begin(), keptX.end(), x);
		std::copy(keptY.begin(), keptY.end(), y);
		clearDelay();
	}

	void Dock::clearDelay()
	{
		// what X:$57 has the program fill by DMA, one word past the SRAM's end. From $200000 up, X and Y show P's words
		// (the memory is set up bridged): written here directly, they skip the emulator's per-word path
		auto* const p = m_mem->getMemAreaPtr(dsp56k::MemArea_P);
		std::fill(p + SramFirst, p + SramFirst + SramWords + 1, 0u);
	}

	Dock::~Dock() = default;

	void Dock::step(const uint32_t _instructions)
	{
		const auto target = m_dsp->getInstructionCounter() + _instructions;
		uint64_t execs = 0;
		while (m_dsp->getInstructionCounter() < target && execs++ < 4ull * _instructions)
			m_dsp->exec();
	}

	void Dock::write(const uint32_t _addr, const uint32_t _value)
	{
		m_mem->set(dsp56k::MemArea_X, _addr, _value & 0xffffff);
	}

	uint32_t Dock::read(const uint32_t _addr) const
	{
		return m_mem->get(dsp56k::MemArea_X, _addr);
	}

	void Dock::setPins(const uint32_t _pins)
	{
		m_periphX->getPortC().hostWrite(_pins);
	}

	void Dock::process(const float* _in, float* _out, const size_t _frames)
	{
		for (size_t i = 0; i < _frames; ++i)
			m_in.push_back({toDsp(_in[2 * i]), toDsp(_in[2 * i + 1])});
		for (int guard = 0; m_out.size() < _frames && guard < 64 * static_cast<int>(_frames) + 64; ++guard)
			step(g_perFrame / 8);
		for (size_t i = 0; i < _frames; ++i)
		{
			std::array<uint32_t, 2> fr{0, 0};
			if (!m_out.empty()) { fr = m_out.front(); m_out.pop_front(); }
			_out[2 * i] = fromDsp(fr[0]);
			_out[2 * i + 1] = fromDsp(fr[1]);
		}
		m_frames += _frames;
	}
}
