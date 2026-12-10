// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
// Offline check of the plugin processor at a host rate: import, an echo at the time the controller says, the
// reported latency, tap tempo, the footswitch, a state round trip, the Mix knob, mono and stereo buses, no clicks
// from the function knob and the model switch, and Tape's tuning parameters.
// Usage: echodocktest <flash image, folder or zip> [host rate]. Exits 1 if a check fails.
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <thread>
#include <utility>
#include "../Source/FlashLibrary.h"
#include "../Source/PluginProcessor.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
	int g_failed = 0;

	void check(const char* _name, const bool _ok, const std::string& _detail = {})
	{
		std::printf("%s %s%s%s\n", _ok ? "ok  " : "FAIL", _name, _detail.empty() ? "" : ": ", _detail.c_str());
		if (!_ok) ++g_failed;
	}

	// one click at clickAt (seconds), 256-sample blocks; returns the left output
	std::vector<float> render(juce::AudioProcessor& _p, const double _sr, const double _seconds, const double _clickAt = -1)
	{
		const int bs = 256;
		juce::AudioBuffer<float> buf(2, bs);
		juce::MidiBuffer midi;
		std::vector<float> out;
		const auto total = static_cast<int>(std::lround(_seconds * _sr));
		const auto click = _clickAt < 0 ? -1 : static_cast<int>(_clickAt * _sr);
		for (int pos = 0; pos < total; pos += bs)
		{
			for (int i = 0; i < bs; ++i)
			{
				const float v = pos + i == click ? 0.5f : 0.0f;
				buf.setSample(0, i, v);
				buf.setSample(1, i, v);
			}
			_p.processBlock(buf, midi);
			for (int i = 0; i < bs; ++i)
				out.push_back(buf.getSample(0, i));
		}
		return out;
	}

	// the loudest samples, at least gap apart
	std::vector<size_t> peaks(const std::vector<float>& _x, const float _thresh, const size_t _gap)
	{
		std::vector<size_t> r;
		for (size_t i = 0; i < _x.size(); ++i)
		{
			if (std::abs(_x[i]) < _thresh) continue;
			if (!r.empty() && i - r.back() < _gap) { if (std::abs(_x[i]) > std::abs(_x[r.back()])) r.back() = i; continue; }
			r.push_back(i);
		}
		return r;
	}

	void setParam(juce::AudioProcessor& _p, const char* _id, const float _normalised)
	{
		auto& proc = dynamic_cast<EchoDockProcessor&>(_p);
		proc.state().getParameter(_id)->setValueNotifyingHost(_normalised);
	}

	// any bus layout: _in gives the input frame at a sample, the result is the output (right = 0 in mono)
	using Frame = std::array<float, 2>;
	std::vector<Frame> run(juce::AudioProcessor& _p, const int _chIn, const int _chOut, const double _sr, const double _seconds,
		const std::function<Frame(int)>& _in)
	{
		const int bs = 256;
		juce::AudioBuffer<float> buf(std::max(_chIn, _chOut), bs);
		juce::MidiBuffer midi;
		std::vector<Frame> out;
		const auto total = static_cast<int>(std::lround(_seconds * _sr));
		for (int pos = 0; pos < total; pos += bs)
		{
			buf.clear();
			for (int i = 0; i < bs; ++i)
			{
				const auto f = _in(pos + i);
				buf.setSample(0, i, f[0]);
				if (_chIn > 1) buf.setSample(1, i, f[1]);
			}
			_p.processBlock(buf, midi);
			for (int i = 0; i < bs; ++i)
				out.push_back({buf.getSample(0, i), _chOut > 1 ? buf.getSample(1, i) : 0.0f});
		}
		return out;
	}

	std::unique_ptr<juce::AudioProcessor> withLayout(const int _chIn, const int _chOut, const double _sr)
	{
		std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());	// the image is in the library already
		p->setPlayConfigDetails(_chIn, _chOut, _sr, 256);
		p->prepareToPlay(_sr, 256);
		setParam(*p, "model", 0.5f);
		setParam(*p, "repeat", 0.0f);
		setParam(*p, "mix", 0.5f);			// the dry signal at full, the echo a quarter of it
		return p;
	}

	float peak(const std::vector<Frame>& _x, const int _side, const size_t _from, const size_t _to)
	{
		float m = 0.0f;
		for (size_t i = _from; i < std::min(_to, _x.size()); ++i)
			m = std::max(m, std::abs(_x[i][static_cast<size_t>(_side)]));
		return m;
	}

	// the dry signal's and the loudest echo's peak, for a 20 ms burst of 0.25 on both inputs at 0.1 s
	std::pair<float, float> levels(juce::AudioProcessor& _p, const int _chIn, const int _chOut, const double _sr)
	{
		const int at = static_cast<int>(0.1 * _sr), len = static_cast<int>(0.02 * _sr);
		run(_p, _chIn, _chOut, _sr, 0.5, [](int) { return Frame{0.0f, 0.0f}; });		// settle the controls
		const auto out = run(_p, _chIn, _chOut, _sr, 1.5, [&](const int _i)
		{
			const int k = _i - at;
			const float v = k >= 0 && k < len ? 0.25f * static_cast<float>(std::sin(2 * M_PI * 440.0 * k / _sr) * std::sin(M_PI * k / len)) : 0.0f;
			return Frame{v, v};
		});
		const auto d0 = static_cast<size_t>(at + _p.getLatencySamples());
		const float dry = peak(out, 0, d0 - 50, d0 + static_cast<size_t>(0.025 * _sr));
		const float echo = peak(out, 0, d0 + static_cast<size_t>(0.032 * _sr), out.size());
		return {dry, echo};
	}

	// the loudest echo against the dry signal, in dB
	double echoVsDry(juce::AudioProcessor& _p, const int _chIn, const int _chOut, const double _sr)
	{
		const auto [dry, echo] = levels(_p, _chIn, _chOut, _sr);
		return 20.0 * std::log10(std::max(echo, 1e-6f) / std::max(dry, 1e-6f));
	}

	// Mix: dry only at the minimum, the dry signal at full up to the middle, the echo as the square of the knob, echo
	// only at the maximum; in bypass the dry signal at full whatever Mix says
	void mixKnob(const double _sr)
	{
		struct Layout { const char* name; int in, out; };
		for (const auto& l : {Layout{"stereo", 2, 2}, Layout{"mono", 1, 1}})
		{
			auto p = withLayout(l.in, l.out, _sr);
			auto& ed = dynamic_cast<EchoDockProcessor&>(*p);
			std::string detail;
			bool ok = true;
			struct Want { float mix, dry, echo; };
			for (const auto& w : {Want{0.0f, 0.25f, 0.0f}, Want{0.25f, 0.25f, 0.0156f}, Want{0.5f, 0.25f, 0.0625f}, Want{0.75f, 0.0825f, 0.1406f}, Want{1.0f, 0.0f, 0.25f}})
			{
				setParam(*p, "mix", w.mix);
				const auto [dry, echo] = levels(*p, l.in, l.out, _sr);
				ok = ok && std::abs(dry - w.dry) < 0.005f && std::abs(echo - w.echo) < 0.005f;
				detail += (detail.empty() ? "" : ", ") + juce::String(w.mix, 2).toStdString() + ": dry " + juce::String(dry, 3).toStdString()
					+ " echo " + juce::String(echo, 3).toStdString();
			}
			check((std::string("mix knob, ") + l.name).c_str(), ok, detail);

			ed.toggle();
			const auto [dry, echo] = levels(*p, l.in, l.out, _sr);
			check((std::string("mix 1, bypass: the dry signal at full, ") + l.name).c_str(), std::abs(dry - 0.25f) < 0.005f && echo < 0.005f,
				"dry " + std::to_string(dry) + ", echo " + std::to_string(echo));
		}
	}

	// the amplitude of one frequency in _x[from, to) (one side): the mean over windows of two periods of 110 Hz, so
	// that 220 and 330 Hz are apart in each, and Reverse's jumps in phase from chunk to chunk do not cancel out
	float toneLevel(const std::vector<Frame>& _x, const int _side, const size_t _from, const size_t _to, const double _hz, const double _sr)
	{
		const auto w = static_cast<size_t>(std::lround(_sr * 2.0 / 110.0));
		double sum = 0;
		int n = 0;
		for (size_t s = _from; s + w <= _to; s += w, ++n)
		{
			double re = 0, im = 0;
			for (size_t i = s; i < s + w; ++i)
			{
				const double a = 2 * M_PI * _hz * static_cast<double>(i - s) / _sr;
				re += _x[i][static_cast<size_t>(_side)] * std::cos(a);
				im += _x[i][static_cast<size_t>(_side)] * std::sin(a);
			}
			sum += 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(w);
		}
		return n ? static_cast<float>(sum / n) : 0.0f;
	}

	// a stereo source. Echo only (mix 1): the true stereo functions keep each side's echo on its side; Multi, Ping
	// Pong and Reverse take (L+R)/2 into one delay line, which both sides play. The dry signal (mix 0) stays stereo,
	// except in Swell, which makes the whole input mono (the DSP program does: NOTES.md)
	void stereoSource(const double _sr)
	{
		const double hzL = 220.0, hzR = 330.0;
		for (const int f : {0, 4, 5, 6, 7, 8, 9, 10})
			for (const float mix : {0.0f, 1.0f})
			{
				auto p = withLayout(2, 2, _sr);
				setParam(*p, "function", f / 10.0f);
				setParam(*p, "mix", mix);
				setParam(*p, "time", 0.2f);
				setParam(*p, "repeat", 0.0f);
				const auto out = run(*p, 2, 2, _sr, 3.0, [&](const int _i)
				{
					return Frame{0.2f * static_cast<float>(std::sin(2 * M_PI * hzL * _i / _sr)), 0.2f * static_cast<float>(std::sin(2 * M_PI * hzR * _i / _sr))};
				});
				const size_t to = out.size(), from = to - static_cast<size_t>(_sr);
				const float ll = toneLevel(out, 0, from, to, hzL, _sr), lr = toneLevel(out, 0, from, to, hzR, _sr);
				const float rl = toneLevel(out, 1, from, to, hzL, _sr), rr = toneLevel(out, 1, from, to, hzR, _sr);
				const bool summed = f == 4 || (mix > 0.5f && f >= 7);
				const bool ok = summed ? ll > 0.02f && lr > 0.02f && rl > 0.02f && rr > 0.02f		// both tones on both sides
					: ll > 0.02f && rr > 0.02f && lr < 0.03f * ll && rl < 0.03f * rr;					// each side its own, 30 dB apart
				const auto name = EchoDockProcessor::functionNames()[f].toStdString();
				const char* what = mix < 0.5f ? (summed ? ": dry in mono" : ": dry stays stereo") : summed ? ": both inputs in one delay line" : ": each side its own echo";
				check(("stereo source, " + name + what).c_str(), ok,
					"L out " + juce::String(ll, 3).toStdString() + " (L in) " + juce::String(lr, 4).toStdString() + " (R in), R out "
					+ juce::String(rl, 4).toStdString() + " (L in) " + juce::String(rr, 3).toStdString() + " (R in)");
			}
	}

	// mono in, mono out, stereo in, stereo out: every function's echo as loud as Normal's (12 dB under the dry signal
	// with Mix in the middle); a guitar on one side of
	// a stereo input reaches both
	void monoAndStereo(const double _sr)
	{
		struct Layout { const char* name; int in, out; };
		for (const auto& l : {Layout{"mono", 1, 1}, Layout{"mono to stereo", 1, 2}, Layout{"stereo", 2, 2}, Layout{"stereo to mono", 2, 1}})
		{
			auto p = withLayout(l.in, l.out, _sr);
			std::string detail;
			bool ok = true;
			for (const int f : {0, 7, 8, 9, 10})
			{
				setParam(*p, "function", f / 10.0f);
				const double db = echoVsDry(*p, l.in, l.out, _sr);
				ok = ok && std::abs(db + 12.04) < 0.5;
				detail += (detail.empty() ? "" : ", ") + EchoDockProcessor::functionNames()[f].toStdString() + " " + juce::String(db, 1).toStdString();
			}
			check((std::string("echo levels, ") + l.name).c_str(), ok, detail + " dB");
		}

		// the input detection: a guitar on one side, an interface's noise floor on the other, a stereo source
		const auto tone = [&_sr](const int _i, const double _hz) { return 0.2f * static_cast<float>(std::sin(2 * M_PI * _hz * _i / _sr)); };
		const auto noise = [](const int _i, const float _level)
		{
			const uint32_t h = static_cast<uint32_t>(_i) * 2654435761u;
			return _level * (static_cast<float>((h >> 8) & 0xffff) / 32768.0f - 1.0f);
		};
		struct Case
		{
			const char* name;
			std::function<Frame(int)> first, then;		// 1.5 s each
			InputSense::Source want;
			float wantRight;							// the right output's peak at the end (mix 0: the dry signal)
		};
		const int half = static_cast<int>(1.5 * _sr);
		const Case cases[] = {
			{"left only, -90 dBFS noise on the right: both sides",
				[&](int _i) { return Frame{tone(_i, 220), noise(_i, 3e-5f)}; }, nullptr, InputSense::Source::Left, 0.2f},
			{"right only: both sides",
				[&](int _i) { return Frame{0.0f, tone(_i, 220)}; }, nullptr, InputSense::Source::Right, 0.2f},
			{"left only, -70 dBFS on the right: left alone",
				[&](int _i) { return Frame{tone(_i, 220), noise(_i, 3e-4f)}; }, nullptr, InputSense::Source::Both, 3e-4f},
			{"stereo source: stays stereo",
				[&](int _i) { return Frame{tone(_i, 220), 0.5f * tone(_i, 330)}; }, nullptr, InputSense::Source::Both, 0.1f},
			{"stereo, then the left alone: stays stereo",
				[&](int _i) { return Frame{tone(_i, 220), 0.5f * tone(_i, 330)}; },
				[&](int _i) { return Frame{tone(_i, 220), 0.0f}; }, InputSense::Source::Both, 0.0f},
			{"left only, then the right comes in: stereo at once",
				[&](int _i) { return Frame{tone(_i, 220), 0.0f}; },
				[&](int _i) { return Frame{tone(_i, 220), _i < half + 512 ? 0.0f : 0.5f * tone(_i, 330)}; }, InputSense::Source::Both, 0.1f},
		};
		for (const auto& c : cases)
		{
			auto p = withLayout(2, 2, _sr);
			auto& ed = dynamic_cast<EchoDockProcessor&>(*p);
			setParam(*p, "mix", 0.0f);
			auto out = run(*p, 2, 2, _sr, 1.5, c.first);
			if (c.then)
			{
				// the change comes 512 samples in, and is in effect within 0.1 s
				out = run(*p, 2, 2, _sr, 0.1, [&](int _i) { return c.then(half + _i); });
				const auto again = c.then;
				out = run(*p, 2, 2, _sr, 0.2, [&](int _i) { return again(half + static_cast<int>(0.1 * _sr) + _i); });
			}
			const size_t tail = out.size() - static_cast<size_t>(0.1 * _sr);
			const float right = peak(out, 1, tail, out.size());
			const bool level = c.wantRight < 0.01f ? right < 0.01f : std::abs(right - c.wantRight) < 0.01f;
			check((std::string("stereo input, ") + c.name).c_str(), ed.inputSource() == c.want && level,
				"right " + std::to_string(right));
		}
	}

	// Tape's tuning: five parameters in their own units, at the controller's settings by default; a project saved
	// without them gets those; and they reach the DSP: the wander moves the two sides apart, with both depths at 0
	// they are the same
	void tapeTuning(const double _sr)
	{
		auto value = [](juce::AudioProcessor& _p, const char* _id)
		{
			auto* p = dynamic_cast<EchoDockProcessor&>(_p).state().getParameter(_id);
			return p->convertFrom0to1(p->getValue());
		};
		auto atDefaults = [&](juce::AudioProcessor& _p, std::string& _detail)
		{
			bool ok = true;
			const ep::TapeTune tune;
			for (const auto& t : ep::TapeTuneInfos)
			{
				const float v = value(_p, t.id);
				ok = ok && std::abs(v - tune.*t.field) < 1e-3 * (tune.*t.field);
				_detail += std::string(_detail.empty() ? "" : ", ") + juce::String(v, 2).toStdString() + " " + t.unit;
			}
			return ok;
		};

		std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
		std::string detail;
		check("tape tuning: defaults", atDefaults(*p, detail), detail);

		// a state from before 0.3.0: the same without these parameters
		juce::MemoryBlock state;
		p->getStateInformation(state);
		auto xml = juce::AudioProcessor::getXmlFromBinary(state.getData(), static_cast<int>(state.getSize()));
		int removed = 0;
		for (const auto& t : ep::TapeTuneInfos)
			if (auto* child = xml->getChildByAttribute("id", t.id)) { xml->removeChildElement(child, true); ++removed; }
		juce::MemoryBlock old;
		juce::AudioProcessor::copyXmlToBinary(*xml, old);
		for (const auto& t : ep::TapeTuneInfos)
			setParam(*p, t.id, 0.9f);
		p->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
		detail.clear();
		const bool ok = atDefaults(*p, detail);
		check("tape tuning: a state without them gives the defaults", ok && removed == EchoDockProcessor::NumTune, detail);

		auto sides = [&](const bool _still)
		{
			auto q = withLayout(2, 2, _sr);
			setParam(*q, "model", 0.0f);
			setParam(*q, "mix", 1.0f);
			setParam(*q, "mod", 0.0f);
			if (_still) { setParam(*q, "tapeWowDepth", 0.0f); setParam(*q, "tapeFlutterDepth", 0.0f); }
			const auto y = run(*q, 2, 2, _sr, 4.0, [&](const int _i) { const auto v = static_cast<float>(0.25 * std::sin(2 * M_PI * 440.0 * _i / _sr)); return Frame{v, v}; });
			double d = 0, e = 0;
			for (size_t i = static_cast<size_t>(_sr); i < y.size(); ++i) { d += (y[i][0] - y[i][1]) * (y[i][0] - y[i][1]); e += y[i][0] * y[i][0]; }
			return std::sqrt(d / std::max(1e-12, e));
		};
		const double wander = sides(false), still = sides(true);
		check("tape tuning: the depths reach the DSP", wander > 0.3 && still < 1e-3,
			"sides differ by " + std::to_string(wander) + " as it comes, " + std::to_string(still) + " with both at 0");
	}

	// The function knob through every position and back, then the model switch, over a steady 110 Hz sine: its second
	// difference is small, so a step stands out. The largest stays near what the functions make themselves (Reverse's
	// crossfades); a block switched mid-signal makes 0.1 to 0.6
	void switches(const double _sr)
	{
		auto p = withLayout(2, 2, _sr);
		setParam(*p, "repeat", 0.5f);
		setParam(*p, "time", 0.3f);
		std::vector<std::pair<const char*, float>> moves;
		for (int f = 1; f <= 10; ++f) moves.emplace_back("function", f / 10.0f);
		for (int f = 9; f >= 0; --f) moves.emplace_back("function", f / 10.0f);
		for (const float m : {0.0f, 1.0f, 0.5f, 1.0f, 0.0f, 0.5f}) moves.emplace_back("model", m);	// Tape, Analog, Digital
		const auto sine = [&](const int _i) { const auto v = static_cast<float>(0.3 * std::sin(2 * M_PI * 110.0 * _i / _sr)); return Frame{v, v}; };
		const auto every = static_cast<int>(0.25 * _sr);
		auto pos = 0;
		std::vector<Frame> out;
		const auto play = [&](const double _seconds)
		{
			const auto o = run(*p, 2, 2, _sr, _seconds, [&](const int _i) { return sine(pos + _i); });
			pos += static_cast<int>(o.size());
			out.insert(out.end(), o.begin(), o.end());
		};
		play(1.0);
		const auto from = out.size();
		for (const auto& [id, v] : moves)
		{
			setParam(*p, id, v);
			play(every / _sr);
		}
		play(1.5);
		double step = 0.0;
		for (size_t i = from; i < out.size(); ++i)
			for (size_t c = 0; c < 2; ++c)
				step = std::max(step, static_cast<double>(std::abs(out[i][c] - 2 * out[i - 1][c] + out[i - 2][c])));
		check("function knob and model switch: no clicks", step < 0.03, "largest second difference " + std::to_string(step));
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		std::fprintf(stderr, "usage: echodocktest <flash image> [host rate]\n");
		return 2;
	}
	juce::ScopedJuceInitialiser_GUI gui;
	const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("echodocktest");
	folder.deleteRecursively();
	FlashLibrary::setFolder(folder);

	std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
	auto& ed = dynamic_cast<EchoDockProcessor&>(*p);
	const double sr = argc > 2 ? std::atof(argv[2]) : 48000.0;
	p->setPlayConfigDetails(2, 2, sr, 256);
	p->prepareToPlay(sr, 256);
	check("no image: not running", !ed.hasFlash());
	const auto summary = ed.addFlash({juce::File(argv[1])});
	check("import", ed.hasFlash(), summary.toStdString() + ", version " + ed.version().toStdString());
	const int latency = p->getLatencySamples();

	// Digital, Normal, mix in the middle (the echo a quarter of the dry signal), no repeats: the click comes back once,
	// delayMs after the dry click
	setParam(*p, "model", 0.5f);
	setParam(*p, "function", 0.0f);
	setParam(*p, "mix", 0.5f);
	setParam(*p, "repeat", 0.0f);
	setParam(*p, "time", 0.3f);
	auto out = render(*p, sr, 1.0, 0.0);		// settle the controls
	out = render(*p, sr, 1.5, 0.1);
	const auto pk = peaks(out, 0.03f, 200);
	const double want = ep::Controller::knobTimeMs(0.3f, ep::Function::Normal);
	check("dry click at the reported latency", !pk.empty() && std::abs(static_cast<int>(pk[0]) - static_cast<int>(0.1 * sr) - latency) <= 2,
		pk.empty() ? "none" : std::to_string(static_cast<int>(pk[0]) - static_cast<int>(0.1 * sr)) + " vs " + std::to_string(latency));
	check("echo at the delay time", pk.size() == 2 && std::abs((pk[1] - pk[0]) * 1000.0 / sr - want) < 0.5,
		pk.size() < 2 ? "no echo" : std::to_string((pk[1] - pk[0]) * 1000.0 / sr) + " ms, want " + std::to_string(want));

	// taps 400 ms apart, with the blocks paced as a host does in real time
	const double blockMs = 256 * 1000.0 / sr;
	double next = juce::Time::getMillisecondCounterHiRes();
	for (int i = 0; i < 3; ++i)
	{
		ed.tap();
		for (int b = 0; b < static_cast<int>(400.0 / blockMs); ++b)
		{
			render(*p, sr, 256 / sr);
			next += blockMs;
			while (juce::Time::getMillisecondCounterHiRes() < next)
				std::this_thread::sleep_for(std::chrono::microseconds(200));
		}
	}
	render(*p, sr, 0.05);
	check("tap tempo", ed.tapped() && std::abs(ed.delayMs() - 400.0) < 15.0, std::to_string(ed.delayMs()) + " ms");

	// the footswitch: off without trails mutes the echo, the dry click passes
	ed.toggle();
	check("footswitch off", !ed.engaged());
	render(*p, sr, 0.5);
	out = render(*p, sr, 1.0, 0.1);
	const auto off = peaks(out, 0.1f, 200);
	check("off: dry only", off.size() == 1, std::to_string(off.size()) + " peaks");
	ed.toggle();

	// state round trip
	setParam(*p, "time", 0.62f);
	setParam(*p, "function", 9.0f / 10.0f);
	juce::MemoryBlock state;
	p->getStateInformation(state);
	std::unique_ptr<juce::AudioProcessor> q(createPluginFilter());
	q->setStateInformation(state.getData(), static_cast<int>(state.getSize()));
	auto& eq = dynamic_cast<EchoDockProcessor&>(*q);
	const float t = eq.state().getParameter("time")->getValue();
	const int f = juce::roundToInt(eq.state().getRawParameterValue("function")->load());
	check("state round trip", std::abs(t - 0.62f) < 1e-4f && f == 9, "time " + std::to_string(t) + ", function " + std::to_string(f));
	check("state holds no firmware", state.getSize() < 2000, std::to_string(state.getSize()) + " bytes");

	mixKnob(sr);
	stereoSource(sr);
	monoAndStereo(sr);
	switches(sr);
	tapeTuning(sr);

	folder.deleteRecursively();
	std::printf("%s\n", g_failed ? "FAILED" : "all passed");
	return g_failed ? 1 : 0;
}
