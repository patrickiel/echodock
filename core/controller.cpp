// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#include "controller.h"

#include <algorithm>
#include <cmath>

#include "dock.h"

namespace ep
{
	namespace
	{
		constexpr double Pi = 3.14159265358979323846;
		constexpr double Fs = Dock::SampleRate;

		// X addresses (dumps/NOTES.md)
		enum : uint32_t
		{
			XRun = 0x0C, XLfo1Rate = 0x0D, XLfo2Rate = 0x0E, XSweepRange = 0x0F, XSweepBase = 0x10,
			XRepeats = 0x11, XTimeNow = 0x13, XSweepDamp = 0x15, XSwellRise = 0x1F,
			XDuckThresh = 0x24, XDuckDepth = 0x26, XLp1 = 0x2D, XLp2 = 0x2E, XLp3 = 0x2F,
			XBqB2 = 0x30, XBqB1 = 0x31, XBqB0 = 0x32, XBqA2 = 0x33, XBqA1 = 0x34, XBqDirect = 0x35,
			XModDepth = 0x36, XWowDepth = 0x37, XWowHold = 0x38, XFlutDepth = 0x39, XFlutHold = 0x3A,
			XTime = 0x3C, XTimeGlide = 0x3D, XDry = 0x3E, XWet = 0x40, XInput = 0x42, XMode = 0x4A,
			XClear = 0x57, XSatDrive = 0x59, XSatShift = 0x5A, XSatLevel = 0x5B,
			XSweepLevel = 0x5D, XDuckRecover = 0x5E, XSweepSmooth = 0x63,
		};

		// mode word bits
		enum : int32_t
		{
			BSwell = 1 << 0, BSweep = 1 << 1, BLowpass = 1 << 2, BBiquad = 1 << 3, BReverse = 1 << 4,
			BPingPong = 1 << 5, BMulti = 1 << 6, BMulti2 = 1 << 7, BDucking = 1 << 8, BSaturate = 1 << 10,
		};

		int32_t frac(double _v)
		{
			const auto i = static_cast<int64_t>(std::llround(_v * 8388608.0));
			return static_cast<int32_t>(std::clamp<int64_t>(i, -8388608, 8388607) & 0xffffff);
		}
		int32_t samples32(double _ms) { return static_cast<int32_t>(std::llround(_ms * Fs / 1000.0) * 32) & 0xffffff; }
		int32_t lfoRate(double _hz) { return frac(2.0 * Pi * _hz / Fs); }
		int32_t svfFreq(double _hz) { return frac(2.0 * std::sin(Pi * _hz / Fs)); }

		// the program's biquad: y = 2 (c30 x2 + c31 x1 + c32 x0 - c33 y2 - c34 y1), plus c35 x0
		void biquad(std::array<int32_t, 0x70>& _t, double _b0, double _b1, double _b2, double _a1, double _a2)
		{
			_t[XBqB0] = frac(_b0 / 2); _t[XBqB1] = frac(_b1 / 2); _t[XBqB2] = frac(_b2 / 2);
			_t[XBqA1] = frac(_a1 / 2); _t[XBqA2] = frac(_a2 / 2); _t[XBqDirect] = 0;
		}
		// RBJ cookbook low-pass / high-pass
		void lowpass(std::array<int32_t, 0x70>& _t, double _hz, double _q)
		{
			const double w = 2 * Pi * _hz / Fs, c = std::cos(w), al = std::sin(w) / (2 * _q), a0 = 1 + al;
			biquad(_t, (1 - c) / 2 / a0, (1 - c) / a0, (1 - c) / 2 / a0, -2 * c / a0, (1 - al) / a0);
		}
		void highpass(std::array<int32_t, 0x70>& _t, double _hz, double _q)
		{
			const double w = 2 * Pi * _hz / Fs, c = std::cos(w), al = std::sin(w) / (2 * _q), a0 = 1 + al;
			biquad(_t, (1 + c) / 2 / a0, -(1 + c) / a0, (1 + c) / 2 / a0, -2 * c / a0, (1 - al) / a0);
		}

		// the soft clip in the loop: y = (2x' - x'|x'|) * level, x' = x * drive * 2^shift. Unity for small signals
		void saturate(std::array<int32_t, 0x70>& _t, double _drive)
		{
			int shift = 0;
			double d = _drive;
			while (d >= 1.0) { d /= 2; ++shift; }
			_t[XSatDrive] = frac(d);
			_t[XSatShift] = shift;
			_t[XSatLevel] = frac(1.0 / (2.0 * _drive));
		}

		struct Range { double knobMin, knobMax, tapMin, tapMax, subdivision; };
		Range rangeOf(const Function _f)
		{
			// owner's manual: the Time knob covers 53 ms .. 2.235 s, tap tempo up to 2.5 s; tapped quarter notes
			// become 8th triplets, dotted 8ths or (Slap) 16ths
			switch (_f)
			{
			case Function::Triplet: return {53, 2235, 13, 833, 1.0 / 3};
			case Function::Dotted:  return {53, 2235, 30, 1875, 0.75};
			case Function::Slap:    return {10, 150, 10, 625, 0.25};
			default:                return {53, 2235, 53, 2500, 1.0};
			}
		}

		bool monoFunction(const Function _f)
		{
			// these sum the inputs to one delay line (the DSP clears mode bit 9 for them)
			return _f == Function::Multi1 || _f == Function::Multi2 || _f == Function::PingPong || _f == Function::Reverse;
		}

		// A new function or model starts with an empty delay line, as the module presumably makes it start with the
		// program's clear (X:$57). The program polls that every sample, so the module uses it while running, and
		// between a stereo and a mono function it lays the delay line out anew without clearing it itself: what it
		// held would come back from the wrong places. The echo, the input to the delay line and the repeats fade out,
		// the delay line is cleared (Dock::clearDelay, the same at a fraction of the cost) and they fade back in. The
		// dry signal passes.
		// The program reads its mode word every sample, so a block switched on or off mid-signal makes a step; besides
		// the echo, what has to fade depends on where the blocks sit (P:$16F onwards, NOTES.md):
		// - Swell works on the input, before the dry signal and the delay line: the dry signal fades too. Its output
		//   comes through a 256-sample lookahead (Y:$58, P:$339) that only moves while Swell is on: switched back on, it
		//   would first play what it held from the last time. The dry signal and the input stay silent until it has
		//   been refilled.
		// - Sweep's filter, Multi's extra heads (fed back through Y:$D) and the models' tone blocks sit in the loop: the
		//   clear waits until the blocks just switched on (or given new coefficients) have rung out on their old state.
		enum : unsigned
		{
			FadeWet = 1 << 0, FadeInput = 1 << 1, FadeDry = 1 << 2, FadeRepeats = 1 << 3, NeedFlush = 1 << 4, NeedSettle = 1 << 5,
		};
		// in the order of the bits above. A smoothed pair (the DSP glides addr + 1 toward addr) gets both words written
		struct Faded { uint32_t addr; bool pair; };
		constexpr Faded FadeOf[] = {{XWet, true}, {XInput, true}, {XDry, true}, {XRepeats, false}};
		constexpr double FadeFrames = 0.008 * Fs;				// each way
		constexpr uint32_t FadeInterval = 1;					// frames per step: a ramp, not a staircase
		constexpr uint64_t SettleFrames = static_cast<uint64_t>(0.030 * Fs);	// Tape's 40 Hz high-pass rings ~5 ms
		constexpr uint64_t SwellFrames = 256 + 4;			// the lookahead, and a little

		// _changed: another function or model
		unsigned switchNeeds(const bool _changed, const int32_t _from, const int _fromLayout, const int32_t _to, const int _toLayout)
		{
			const int32_t d = _from ^ _to;
			unsigned n = 0;
			// the input too: what goes into the emptied delay line starts with a fade, or it would come back with a step
			if (_changed || d || _fromLayout != _toLayout)
				n |= FadeWet | FadeInput | FadeRepeats | NeedFlush;
			if (d & BSwell)
				n |= FadeDry;
			if ((d & (BSweep | BLowpass | BBiquad | BMulti | BMulti2 | BSaturate)) || _fromLayout != _toLayout)
				n |= NeedSettle;
			return n;
		}
	}

	double Controller::knobTimeMs(const float _knob, const Function _f)
	{
		const auto r = rangeOf(_f);
		return r.knobMin * std::pow(r.knobMax / r.knobMin, std::clamp(_knob, 0.0f, 1.0f));
	}

	double Controller::mixGain(const float _knob)
	{
		return std::pow(std::min(1.0, 2.0 * std::clamp(_knob, 0.0f, 1.0f)), 1.6);
	}

	double Controller::dryGain(const float _knob)
	{
		return std::pow(std::min(1.0, 2.0 * (1.0 - std::clamp(_knob, 0.0f, 1.0f))), 1.6);
	}

	double Controller::repeatGain(const float _knob, const Model _m)
	{
		// one repeat at the minimum, endless at the maximum. Tape and Analog lose highs (and Tape lows) on every
		// pass, so they get a little more than unity there, about 0.3 dB above what their loop loses where it loses
		// least (Tape 0.48 dB at 600 Hz); their saturation keeps it from growing without end
		const double g = 1.0 - std::pow(1.0 - std::clamp(_knob, 0.0f, 1.0f), 1.6);
		return g * (_m == Model::Tape ? 1.10 : _m == Model::Analog ? 1.06 : 1.0);
	}

	void Controller::setPanel(const Panel& _panel)
	{
		if (m_tapActive && std::abs(_panel.time - m_knobAtTap) > 0.004f)
			m_tapActive = false;
		m_panel = _panel;
	}

	void Controller::tap(const uint64_t _frame)
	{
		const double gap = static_cast<double>(_frame - m_lastTap);
		if (m_haveTap && _frame > m_lastTap && gap <= 3.0 * Fs)
		{
			if (gap < 0.005 * Fs)
				return;		// a bounce
			m_tapSum += gap;
			++m_tapCount;
			m_tapQuarter = m_tapSum / m_tapCount;
			m_tapActive = true;
			m_knobAtTap = m_panel.time;
		}
		else
		{
			m_tapSum = 0;
			m_tapCount = 0;
		}
		m_haveTap = true;
		m_lastTap = _frame;
	}

	double Controller::delayMs() const
	{
		return delayFrames() * 1000.0 / Fs;
	}

	double Controller::quarterMs() const
	{
		if (m_tapActive)
			return m_tapQuarter * 1000.0 / Fs;
		return delayMs() / rangeOf(m_panel.function).subdivision;
	}

	uint32_t Controller::delayFrames() const
	{
		const auto r = rangeOf(m_panel.function);
		double ms = m_tapActive ? std::clamp(m_tapQuarter * 1000.0 / Fs * r.subdivision, r.tapMin, r.tapMax)
			: knobTimeMs(m_panel.time, m_panel.function);
		// what the delay line holds: two rings of $15555 samples in stereo, one of $2AAAA in mono. Reverse reads
		// back up to twice the delay time
		const bool mono = monoFunction(m_panel.function) || !m_stereo;
		double limit = (mono ? 0x2AAAA : 0x15555) - 8;
		if (m_panel.function == Function::Reverse)
			limit = 0x2AAAA / 2 - 8;
		return static_cast<uint32_t>(std::clamp(std::round(ms * Fs / 1000.0), 2.0, limit));
	}

	Controller::Table Controller::targets() const
	{
		Table t;
		t.fill(-1);
		const auto& p = m_panel;

		t[XRun] = 1;
		t[XTime] = static_cast<int32_t>(delayFrames() * 32) & 0xffffff;
		// the dry signal: by the Mix knob, at full in bypass. Summed to one channel, each side carries half
		const double dry = (m_engaged ? dryGain(p.mix) : 1.0) * (m_monoOut ? 0.5 : 1.0);
		t[XDry] = frac(dry);

		// the echo is 4 × X:$40 × the input in the stereo path and 2 × X:$40 × (L+R) in the mono one: the same for a
		// mono input, which reaches both sides. Summed to one channel, Multi's and Ping Pong's echoes come on one side
		// at a time (Multi's main head at half on each), the other functions' on both
		const bool oneSided = p.function == Function::Multi1 || p.function == Function::Multi2 || p.function == Function::PingPong;
		const double wet = mixGain(p.mix) / (m_monoOut && !oneSided ? 8.0 : 4.0);
		const double fb = repeatGain(p.repeat, p.model) / 4.0;
		const bool trailsOnly = !m_engaged && p.trails;
		t[XInput] = m_engaged ? 0x7FFFFF : 0;
		t[XWet] = m_engaged || trailsOnly ? frac(wet) : 0;
		t[XRepeats] = m_engaged || trailsOnly ? frac(fb) : 0;

		int32_t mode = 0;
		switch (p.function)
		{
		case Function::Swell:    mode |= BSwell; break;
		case Function::Sweep:    mode |= BSweep; break;
		case Function::Ducking:  mode |= BDucking; break;
		case Function::Multi1:   mode |= BMulti; break;
		case Function::Multi2:   mode |= BMulti | BMulti2; break;
		case Function::PingPong: mode |= BPingPong; break;
		case Function::Reverse:  mode |= BReverse; break;
		default: break;
		}
		if (!m_engaged)
			mode &= ~BSwell;	// the swell works on the dry signal too, which must pass as it is

		// the models: tone and saturation in the loop, and the Mod knob's kind of modulation
		const double k = std::clamp(p.mod, 0.0f, 1.0f);
		t[XWowDepth] = 0;
		t[XFlutDepth] = 0;
		switch (p.model)
		{
		case Model::Tape:
			// measured from a recording of a real module (dumps/NOTES.md, "A real module"): every repeat loses highs
			// and some lows; mild saturation. Wow: a random delay offset held for 5.8 s, up to 13 ms. The program
			// moves the two sides in opposite directions, so the echo sits on one side and may jump to the other at
			// each new value, with a quick pitch swoop. Flutter: small, fast random steps
			mode |= BLowpass | BBiquad | BSaturate;
			t[XLp1] = t[XLp2] = t[XLp3] = frac(0.5);
			highpass(t, 100.0, 0.5);
			saturate(t, 0.75);
			t[XLfo1Rate] = lfoRate(5.5);
			t[XModDepth] = samples32(0.08 * k);
			t[XWowDepth] = samples32(13.0 * k);
			t[XWowHold] = static_cast<int32_t>(5.8 * Fs);
			t[XFlutDepth] = samples32(0.25 * k);
			t[XFlutHold] = static_cast<int32_t>(0.07 * Fs);
			break;
		case Model::Analog:
			// a darker, distorted bucket brigade: low-pass and saturation in the loop; vibrato. Not measured: deeper
			// after a real module's owner found it far too shallow
			mode |= BBiquad | BSaturate;
			lowpass(t, 2600.0, 0.65);
			saturate(t, 1.3);
			t[XLfo1Rate] = lfoRate(4.5);
			t[XModDepth] = samples32(1.5 * k);
			break;
		case Model::Digital:
			// clean; chorus. Not measured: deeper after a real module's owner found it far too shallow
			t[XLfo1Rate] = lfoRate(0.6);
			t[XModDepth] = samples32(6.0 * k);
			break;
		}

		// function settings
		t[XLfo2Rate] = lfoRate(0.25);			// Sweep: the filter goes up and down twice per cycle
		t[XSweepBase] = svfFreq(250.0);
		t[XSweepRange] = frac(2.0 * std::sin(Pi * 2500.0 / Fs) - 2.0 * std::sin(Pi * 250.0 / Fs));
		t[XSweepDamp] = frac(0.5);			// a broad band: the echoes pass through it again on every repeat
		t[XSweepLevel] = frac(0.34);
		t[XSweepSmooth] = 0;
		t[XDuckThresh] = frac(0.02);
		t[XDuckDepth] = frac(0.85);
		t[XDuckRecover] = frac(1.0 / (0.35 * Fs));

		t[XMode] = mode;
		return t;
	}

	uint32_t Controller::interval() const
	{
		// fine steps while a level moves or may turn; while one is held at 0, no further than to the end of its hold
		uint64_t n = Interval;
		for (const auto& f : m_fades)
		{
			if (!f.down)
			{
				if (f.level < 1.0)
					return FadeInterval;
			}
			else if (f.level > 0.0 || f.holdUntil <= m_lastFrame)
				return FadeInterval;
			else
				n = std::min(n, f.holdUntil - m_lastFrame);
		}
		return static_cast<uint32_t>(n);
	}

	void Controller::update(Dock& _dock)
	{
		const auto t = targets();
		const int layout = monoFunction(m_panel.function) || !m_stereo ? 0 : 1;
		const uint64_t now = _dock.frames();
		const double elapsed = m_first ? 0.0 : static_cast<double>(now - m_lastFrame);
		m_lastFrame = now;

		const auto hold = [&](const unsigned _fades, const uint64_t _until)
		{
			for (int g = 0; g < NumFades; ++g)
				if (_fades & (1u << g))
					m_fades[g].holdUntil = std::max(m_fades[g].holdUntil, _until);
		};

		// the effect comes on after a bypass without trails: what the delay line holds is old. The echo and the
		// repeats are at 0 in that bypass already
		if (!m_engaged && !m_panel.trails)
			m_wasCleared = false;
		else if (m_engaged && !m_wasCleared)
		{
			_dock.clearDelay();
			m_wasCleared = true;
		}
		if (m_clearPending && now >= m_clearAt)
		{
			_dock.clearDelay();
			m_clearPending = false;
		}

		if (m_first)
		{
			for (uint32_t a = 0; a < t.size(); ++a)
				if (t[a] >= 0)
				{
					_dock.write(a, static_cast<uint32_t>(t[a]));
					m_sent[a] = t[a];
				}
			// no glide from wherever the DSP started: the delay time and the levels are there at once
			_dock.write(XTimeGlide, static_cast<uint32_t>(t[XTime]));
			_dock.write(XTimeNow, static_cast<uint32_t>(t[XTime]));
			for (const uint32_t a : {XDry, XWet, XInput})
				_dock.write(a + 1, static_cast<uint32_t>(t[a]));
			// the program does not clear the delay line when it boots: what the frames it ran since left there goes
			_dock.clearDelay();
			m_ringLayout = layout;
			m_liveFunction = m_panel.function;
			m_liveModel = m_panel.model;
			m_first = false;
			return;
		}

		// a new mode word waits until what it affects is silent: those levels fade toward 0 while it waits, and back to 1
		// after the switch, or once a hold that the switch set has passed
		const int32_t liveMode = m_sent[XMode];
		const bool changed = m_panel.function != m_liveFunction || m_panel.model != m_liveModel;
		const unsigned need = switchNeeds(changed, liveMode, m_ringLayout, t[XMode], layout);
		const double step = elapsed / FadeFrames;
		bool silent = true;
		for (int g = 0; g < NumFades; ++g)
		{
			auto& f = m_fades[g];
			const auto [a, pair] = FadeOf[g];
			const bool down = (need & (1u << g)) != 0 || now < f.holdUntil;
			if (down && !f.down)	// fade out from what the DSP has (mid-glide perhaps), or from where a fade in had got to
				f.from = f.level < 1.0 ? t[a] : pair ? static_cast<int32_t>(_dock.read(a + 1)) : m_sent[a];
			// a fade that starts or turns now takes its first step at the next update: until now the level stood still
			const double s = f.active && down == f.down ? step : 0.0;
			f.down = down;
			f.level = down ? std::max(0.0, f.level - s) : std::min(1.0, f.level + s);
			if (down && f.level > 0.0)
				silent = false;
			if (!f.active && !down)
				continue;	// as the panel says: written below like the rest
			const auto v = static_cast<int32_t>(std::lround((down ? f.from : t[a]) * f.level));
			_dock.write(a, static_cast<uint32_t>(v));
			if (pair)
				_dock.write(a + 1, static_cast<uint32_t>(v));
			m_sent[a] = v;
			f.active = down || f.level < 1.0;
		}
		// the rest, the mode word with it, waits for the switch
		if (need == 0 || silent)
		{
			for (uint32_t a = 0; a < t.size(); ++a)
			{
				if (t[a] < 0 || t[a] == m_sent[a])
					continue;
				bool faded = false;
				for (int g = 0; g < NumFades; ++g)
					faded |= FadeOf[g].addr == a && m_fades[g].active;
				if (!faded)
				{
					_dock.write(a, static_cast<uint32_t>(t[a]));
					m_sent[a] = t[a];
				}
			}
			if (need & NeedFlush)
			{
				// nothing old will be heard: the delay time can be there at once, without a glide. What is silent now
				// stays so until the clear
				_dock.write(XTimeGlide, static_cast<uint32_t>(t[XTime]));
				_dock.write(XTimeNow, static_cast<uint32_t>(t[XTime]));
				if (need & NeedSettle)
				{
					m_clearPending = true;
					m_clearAt = now + SettleFrames;
					hold(FadeWet | FadeInput | FadeRepeats, m_clearAt);
				}
				else
					_dock.clearDelay();
			}
			if (t[XMode] & ~liveMode & BSwell)
				hold(FadeInput | FadeDry, now + SwellFrames);
			m_ringLayout = layout;
			m_liveFunction = m_panel.function;
			m_liveModel = m_panel.model;
		}
	}
}
