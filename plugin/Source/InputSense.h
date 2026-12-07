// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#pragma once
// The dock's input jacks know whether a second cable is plugged in; a host's stereo input does not. A guitar on
// input 1 of a stereo track comes as a signal on the left and nothing on the right. InputSense finds such an empty
// side and gives it the other side's signal, as the dock does with nothing plugged into its right input.
//
// It errs on the side of leaving the input alone, so that it never changes a stereo signal:
// - only a side at the level of an unplugged input (below -80 dBFS) counts as empty, and only after half a second
//   of playing on the other side with it silent all along;
// - an empty side that carries anything (above -66 dBFS) is its own again at once;
// - once both sides have carried a signal of their own, the input is stereo until reset().

#include <algorithm>
#include <cmath>
#include <cstddef>

class InputSense
{
public:
	enum class Source { Both, Left, Right };	// Left: the left input feeds both sides

	void prepare(const double _sampleRate)
	{
		m_rate = _sampleRate;
		m_step = static_cast<float>(1.0 / (FadeSeconds * _sampleRate));
		reset();
	}

	void reset()
	{
		m_source = m_candidate = Source::Both;
		m_held = m_stereoHeld = 0;
		m_stereo = false;
		m_fillL = m_fillR = 0.0f;
	}

	Source source() const { return m_source; }
	bool stereo() const { return m_stereo; }		// a stereo source was seen: it stays stereo

	void process(const float* _l, const float* _r, float* _outL, float* _outR, const size_t _n)
	{
		float pl = 0.0f, pr = 0.0f;
		for (size_t i = 0; i < _n; ++i)
		{
			pl = std::max(pl, std::abs(_l[i]));
			pr = std::max(pr, std::abs(_r[i]));
		}
		decide(pl, pr, _n);

		// the empty side fades over to the other one's signal, and back
		const float toL = m_source == Source::Right ? 1.0f : 0.0f, toR = m_source == Source::Left ? 1.0f : 0.0f;
		for (size_t i = 0; i < _n; ++i)
		{
			m_fillL = toL > m_fillL ? std::min(toL, m_fillL + m_step) : std::max(toL, m_fillL - m_step);
			m_fillR = toR > m_fillR ? std::min(toR, m_fillR + m_step) : std::max(toR, m_fillR - m_step);
			const float l = _l[i], r = _r[i];
			_outL[i] = l + m_fillL * (r - l);
			_outR[i] = r + m_fillR * (l - r);
		}
	}

private:
	static constexpr float Silent = 1e-4f;		// -80 dBFS: an unplugged input
	static constexpr float Wake = 5e-4f;		// -66 dBFS: an empty side carrying this is in use
	static constexpr float Signal = 1e-3f;		// -60 dBFS: someone is playing
	static constexpr float Near = 0.03f;		// two sides within 30 dB of each other carry a signal each
	static constexpr double ToMonoSeconds = 0.5, StereoSeconds = 0.05, FadeSeconds = 0.02;

	void decide(const float _pl, const float _pr, const size_t _n)
	{
		if (m_stereo)
			return;

		// both sides with a signal of their own: a stereo source
		if (_pl > Signal && _pr > Signal && _pr > Near * _pl && _pl > Near * _pr)
		{
			m_stereoHeld += _n;
			if (static_cast<double>(m_stereoHeld) >= StereoSeconds * m_rate)
			{
				m_stereo = true;
				m_source = m_candidate = Source::Both;
				m_held = 0;
				return;
			}
		}

		// an empty side in use again
		if ((m_source == Source::Left && _pr > Wake) || (m_source == Source::Right && _pl > Wake))
		{
			m_source = m_candidate = Source::Both;
			m_held = 0;
			return;
		}
		if (m_source != Source::Both)
			return;

		// a side found empty must stay silent all the time it is watched
		const bool quietL = _pl < Silent, quietR = _pr < Silent;
		if ((m_candidate == Source::Left && !quietR) || (m_candidate == Source::Right && !quietL))
		{
			m_candidate = Source::Both;
			m_held = 0;
		}
		Source c = Source::Both;
		if (quietR && _pl > Signal)
			c = Source::Left;
		else if (quietL && _pr > Signal)
			c = Source::Right;
		if (c == Source::Both)
			return;		// nothing played: the count holds
		if (c != m_candidate)
		{
			m_candidate = c;
			m_held = 0;
		}
		m_held += _n;
		if (static_cast<double>(m_held) >= ToMonoSeconds * m_rate)
		{
			m_source = c;
			m_held = 0;
		}
	}

	double m_rate = 48000.0;
	float m_step = 0.001f;
	Source m_source = Source::Both, m_candidate = Source::Both;
	size_t m_held = 0;						// samples a one-sided input has held
	size_t m_stereoHeld = 0;				// samples with a signal on both sides
	bool m_stereo = false;
	float m_fillL = 0.0f, m_fillR = 0.0f;	// how much of the other side each side takes
};
