// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#pragma once
// Streaming stereo sample rate converter: windowed-sinc interpolation from a fixed table of
// fractional phases. Push input at one rate, pull output at another.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

class StreamResampler
{
	static constexpr double Pi = 3.14159265358979323846;	// M_PI is not standard (MSVC lacks it)

public:
	static constexpr int Taps = 16;			// zero crossings per side * 2
	static constexpr int Phases = 256;
	// an output comes this many input samples after the input it shows: half the kernel, and one more from where
	// reset() starts reading
	static constexpr int Delay = Taps / 2 + 1;

	void setRates(double _inRate, double _outRate)
	{
		m_step = _inRate / _outRate;
		// cutoff below the lower Nyquist, a little margin for the transition band
		const double cutoff = 0.92 * std::min(1.0, 1.0 / m_step);
		for (int p = 0; p <= Phases; ++p)
		{
			const double frac = static_cast<double>(p) / Phases;
			double sum = 0;
			for (int t = 0; t < Taps; ++t)
			{
				const double x = (t - (Taps / 2 - 1)) - frac;	// distance to the output point
				const double sinc = x == 0.0 ? 1.0 : std::sin(Pi * x * cutoff) / (Pi * x * cutoff);
				const double w = 0.42 + 0.5 * std::cos(Pi * x / (Taps / 2)) + 0.08 * std::cos(2 * Pi * x / (Taps / 2));
				const double v = std::abs(x) >= Taps / 2 ? 0.0 : sinc * w * cutoff;
				m_table[p][t] = static_cast<float>(v);
				sum += v;
			}
			for (int t = 0; t < Taps; ++t)
				m_table[p][t] = static_cast<float>(m_table[p][t] / sum);
		}
		reset();
	}

	void reset()
	{
		m_l.assign(Taps, 0.0f);
		m_r.assign(Taps, 0.0f);
		m_pos = Taps / 2 - 1;
	}

	void push(const float* _l, const float* _r, size_t _n)
	{
		m_l.insert(m_l.end(), _l, _l + _n);
		m_r.insert(m_r.end(), _r, _r + _n);
	}

	// outputs that can be produced right now
	size_t available() const
	{
		const double last = static_cast<double>(m_l.size()) - Taps / 2 - 1;
		if (last < m_pos) return 0;
		return static_cast<size_t>((last - m_pos) / m_step) + 1;
	}

	void pull(float* _l, float* _r, size_t _n)
	{
		for (size_t i = 0; i < _n; ++i)
		{
			const auto ip = static_cast<size_t>(m_pos);
			const double frac = m_pos - static_cast<double>(ip);
			const auto ph = static_cast<int>(frac * Phases + 0.5);
			const auto& k = m_table[ph];
			const size_t base = ip - (Taps / 2 - 1);
			float sl = 0, sr = 0;
			for (int t = 0; t < Taps; ++t)
			{
				sl += k[t] * m_l[base + t];
				sr += k[t] * m_r[base + t];
			}
			_l[i] = sl;
			_r[i] = sr;
			m_pos += m_step;
		}
		// drop what no future output needs
		const auto keepFrom = static_cast<size_t>(m_pos) - (Taps / 2 - 1);
		if (keepFrom > 4096)
		{
			m_l.erase(m_l.begin(), m_l.begin() + static_cast<std::ptrdiff_t>(keepFrom));
			m_r.erase(m_r.begin(), m_r.begin() + static_cast<std::ptrdiff_t>(keepFrom));
			m_pos -= static_cast<double>(keepFrom);
		}
	}

private:
	double m_step = 1.0;
	double m_pos = 0;
	std::vector<float> m_l, m_r;
	std::array<std::array<float, Taps>, Phases + 1> m_table{};
};
