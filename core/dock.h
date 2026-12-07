// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#pragma once
// The dock: a DSP56364 (on the dsp56300 emulator) running the program from the module's flash, its codec at
// 39 060 Hz and the delay line's SRAM. The module talks to it over SHI; here its parameter writes go straight
// into X memory between two samples, which is what the program's SHI handler does with them (see NOTES.md).

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

#include "flash.h"

namespace dsp56k
{
	class DSP;
	class Memory;
	class Peripherals56362;
	class PeripheralsNop;
	class DefaultMemoryValidator;
}

namespace ep
{
	class Dock
	{
	public:
		// 3.6864 MHz × 434 / 16 = 99.99 MHz core, ESAI frame = core / 2560
		static constexpr double SampleRate = 39060.0;

		// Port C inputs the program reads (NOTES.md). Pin 9: stereo processing for the functions that allow it
		static constexpr uint32_t PinStereo = 1u << 9;

		// boots the program, runs each of its blocks once (so that the JIT has compiled them) and then a moment on
		// silence. ready() is false if it never came up
		explicit Dock(const Program& _program, uint32_t _pins = PinStereo);
		~Dock();

		bool ready() const { return m_ready; }

		// X memory, as the module's SHI command 1 (write) and 8 (read) do it
		void write(uint32_t _addr, uint32_t _value);
		uint32_t read(uint32_t _addr) const;
		void setPins(uint32_t _pins);

		// frames from an input sample to its output: the ESAI's queues and the program's own (measured)
		static constexpr int Latency = 12;

		// stereo in, stereo out, interleaved, at SampleRate. The output lags the input by Latency frames
		void process(const float* _in, float* _out, size_t _frames);

		uint64_t frames() const { return m_frames; }

		// empties the delay line at once, as the program's clear (X:$57) does. That one fills the SRAM by DMA, which the
		// emulator takes 5 to 8 ms for, within one frame
		void clearDelay();

	private:
		static constexpr uint32_t SramFirst = 0x200000, SramWords = 0x80000;
		static constexpr uint32_t InternalWords = 0x10000;	// X and Y below this: the DSP's own memory, with room

		void step(uint32_t _instructions);
		void warmUp();		// runs every block once (see dock.cpp)

		std::unique_ptr<dsp56k::DefaultMemoryValidator> m_validator;
		std::unique_ptr<dsp56k::Peripherals56362> m_periphX;
		std::unique_ptr<dsp56k::PeripheralsNop> m_periphY;
		std::unique_ptr<dsp56k::Memory> m_mem;
		std::unique_ptr<dsp56k::DSP> m_dsp;
		std::deque<std::array<uint32_t, 2>> m_in, m_out;
		bool m_ready = false;
		uint64_t m_frames = 0;
	};
}
