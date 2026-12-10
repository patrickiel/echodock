// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#pragma once
// The module's controller: what its microcontroller (a P89LPC935, whose program is not in the flash and has not
// been read) does. It turns the panel (four knobs, the function knob, the model switch, the trails switch and the
// footswitch) into the X-memory values the DSP program runs with.
//
// Everything here is designed, not read from the original: the DSP's parameters and their units were measured
// (dumps/NOTES.md), the ranges come from the owner's manual, the Mod knob's modulation, Sweep, Mix and Tape's and
// Analog's filters were measured from recordings of a real module, the rest is tuned by ear.

#include <array>
#include <cstdint>

namespace ep
{
	class Dock;

	enum class Model { Tape, Digital, Analog };
	// the function knob, clockwise
	enum class Function { Normal, Triplet, Dotted, Slap, Swell, Sweep, Ducking, Multi1, Multi2, PingPong, Reverse };
	constexpr int NumFunctions = 11;
	constexpr int NumModels = 3;

	// Tape's wander, which the module's panel has no controls for: what lies behind its Mod knob on Tape, to tune by
	// ear against a real module. The defaults are the controller's own settings: the wow measured from recordings of a
	// real module, the flutter tuned by ear. Which values come up, and on which side, is the DSP program's own random
	// generator and cannot be set
	struct TapeTune
	{
		double wowDepth = 15.25;		// ms with Mod at the maximum: the slow random wander. Less Mod gives less of it
		double wowTime = 5.8;			// s each wow value is held
		double flutterDepth = 0.25;		// ms with Mod at the maximum: the fast random steps
		double flutterTime = 70.0;		// ms each flutter value is held
		double glide = 8.0;				// ms: the time constant the delay time moves to each new value with
	};
	// the same for a UI: a parameter id, a name, the unit and the range (log: evenly spaced by ratio)
	struct TapeTuneInfo
	{
		const char* id; const char* name; const char* unit;
		double TapeTune::* field;
		double min, max;
		bool log;
	};
	inline constexpr TapeTuneInfo TapeTuneInfos[] =
	{
		{"tapeWowDepth", "Tape Wow Depth", "ms", &TapeTune::wowDepth, 0.0, 30.0, false},
		{"tapeWowTime", "Tape Wow Time", "s", &TapeTune::wowTime, 0.5, 12.0, true},
		{"tapeFlutterDepth", "Tape Flutter Depth", "ms", &TapeTune::flutterDepth, 0.0, 2.0, false},
		{"tapeFlutterTime", "Tape Flutter Time", "ms", &TapeTune::flutterTime, 10.0, 500.0, true},
		{"tapeGlide", "Tape Glide", "ms", &TapeTune::glide, 1.0, 200.0, true},
	};

	struct Panel
	{
		float mix = 0.5f, repeat = 0.35f, time = 0.45f, mod = 0.0f;	// 0..1
		Function function = Function::Normal;
		Model model = Model::Digital;
		bool trails = false;
		TapeTune tape;					// not on the module's panel
	};

	class Controller
	{
	public:
		// stereo: the dock's stereo input and output are both in use (see Dock::PinStereo)
		explicit Controller(bool _stereo = true) : m_stereo(_stereo) {}

		void setPanel(const Panel& _panel);
		const Panel& panel() const { return m_panel; }
		void setEngaged(bool _on) { m_engaged = _on; }
		bool engaged() const { return m_engaged; }

		// the output is summed to one channel (L + R): each side then carries half the dry signal, and half the
		// echo where both sides echo at once, so that echoes on one side only (Multi, Ping Pong) keep their level
		void setMonoOutput(bool _mono) { m_monoOut = _mono; }

		// a light tap on the footswitch, at that dock frame. The first two set the tempo, more within 3 s are
		// averaged in. A tapped tempo holds until the Time knob moves
		void tap(uint64_t _frame);
		bool tapped() const { return m_tapActive; }

		// writes what changed since the last call into the DSP's memory. A change of function or model that changes
		// the DSP's mode word is made at silence: what it affects fades out, the mode word changes, and it fades in
		// again (see switchNeeds in controller.cpp)
		void update(Dock& _dock);

		// how many dock frames to run before the next update(): fewer while a fade runs, so that it moves in fine steps
		uint32_t interval() const;
		static constexpr uint32_t Interval = 64;		// at most: 1.6 ms

		// the delay time the DSP is given, in ms, and the quarter note
		double delayMs() const;
		double quarterMs() const;
		uint64_t lastTapFrame() const { return m_lastTap; }

		// the curves, for tests and for the UI
		static double knobTimeMs(float _knob, Function _f);
		// Mix: the echo comes up as the square of the knob (a quarter at the middle), the dry signal stays at full up
		// to the middle and fades out past it, and at the maximum only the echo is left
		static double mixGain(float _knob);					// first echo against the input
		static double dryGain(float _knob);					// dry signal against the input
		static double repeatGain(float _knob, Model _m);	// each repeat against the one before

	private:
		using Table = std::array<int32_t, 0x70>;	// value per X address, -1 = not ours
		Table targets() const;
		uint32_t delayFrames() const;

		Panel m_panel;
		bool m_stereo;
		bool m_engaged = true;
		bool m_monoOut = false;

		uint64_t m_lastTap = 0;
		bool m_haveTap = false;
		double m_tapSum = 0;
		int m_tapCount = 0;
		double m_tapQuarter = 0;				// frames
		bool m_tapActive = false;
		float m_knobAtTap = 0;

		// a level the controller fades: the echo (X:$40), the input into the delay line ($42), the dry signal ($3E) and
		// the repeats ($11). It writes both words of a smoothed pair while it fades, so that the DSP's glide doesn't lag it
		struct Fade
		{
			double level = 1.0;					// 1 = as the panel says, 0 = silent
			bool down = false;					// fading out, or held at 0
			bool active = false;				// down, or level < 1: the fade writes the value, not the panel
			int32_t from = 0;					// the value the fade out started from
			uint64_t holdUntil = 0;				// after a switch: held at 0 until this dock frame
		};
		static constexpr int NumFades = 4;

		Table m_sent{};							// what the DSP has. Its mode word X:$4A is m_sent[$4A]
		bool m_first = true;
		bool m_wasCleared = true;				// the delay line holds nothing old: no clear needed on engage
		int m_ringLayout = -1;					// 1 = two stereo rings, 0 = one mono ring
		Function m_liveFunction = Function::Normal;	// what the DSP runs: the panel's may still wait for the switch
		Model m_liveModel = Model::Digital;
		std::array<Fade, NumFades> m_fades{};
		bool m_clearPending = false;			// a switch has been made whose clear waits for the blocks to ring out:
		uint64_t m_clearAt = 0;					// until this dock frame
		uint64_t m_lastFrame = 0;				// the dock frame of the last update
	};
}
