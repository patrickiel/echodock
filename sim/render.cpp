// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
// Plays a signal through the DSP program with the controller in front of it, as the plugin does (without the
// sample-rate conversion), and writes the result as a WAV at the dock's 39 060 Hz.
//
// render <flash.bin> --out out.wav [--model tape|digital|analog] [--function normal|triplet|dotted|slap|swell|
//        sweep|ducking|multi1|multi2|pingpong|reverse] [--mix v] [--repeat v] [--time v] [--mod v] [--trails]
//        [--tap seconds ...] [--off seconds] [--on seconds] [--switch seconds function|model ...]
//        [--in file.wav | --signal impulse|pluck|noise|sine[:hz]|silence] [--seconds s] [--mono]
//        [--set addr=value ...] [--wow-depth ms] [--wow-time s] [--flutter-depth ms] [--flutter-time ms] [--glide ms]
//
// file.wav must be at 39 060 Hz. Knob values are 0..1. --tap / --off / --on happen at that time in the output, and so
// does --switch: the function knob or the model switch turned to that position. The sine is 440 Hz unless given.
// --set writes a word into the DSP's X memory (both in hex) after the controller's first update, over what the
// controller wrote there: for trying a setting. It holds as long as the controller's own value does not change.
// --wow-depth to --glide are Tape's wander (ep::TapeTune).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "controller.h"
#include "dock.h"
#include "flash.h"
#include "wav.h"

namespace
{
	struct Event { double at; int kind; int value = 0; };	// 0 tap, 1 off, 2 on, 3 function, 4 model

	int usage()
	{
		std::fprintf(stderr, "usage: render flash.bin --out out.wav [options], see render.cpp\n");
		return 2;
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
		return usage();
	ep::Program program;
	if (const auto err = ep::loadFlash(argv[1], program))
	{
		std::fprintf(stderr, "%s\n", err->c_str());
		return 1;
	}

	ep::Panel panel;
	std::string out, in, signal = "pluck";
	double seconds = 4.0;
	bool stereo = true;
	std::vector<Event> events;
	std::vector<std::pair<uint32_t, uint32_t>> pokes;
	const char* functions[] = {"normal", "triplet", "dotted", "slap", "swell", "sweep", "ducking", "multi1", "multi2", "pingpong", "reverse"};
	const char* models[] = {"tape", "digital", "analog"};
	for (int i = 2; i < argc; ++i)
	{
		const std::string a = argv[i];
		auto next = [&]() -> std::string { if (i + 1 >= argc) { std::fprintf(stderr, "missing value for %s\n", a.c_str()); std::exit(2); } return argv[++i]; };
		auto num = [&]() { return static_cast<float>(std::atof(next().c_str())); };
		if (a == "--out") out = next();
		else if (a == "--in") in = next();
		else if (a == "--signal") signal = next();
		else if (a == "--seconds") seconds = num();
		else if (a == "--mix") panel.mix = num();
		else if (a == "--repeat") panel.repeat = num();
		else if (a == "--time") panel.time = num();
		else if (a == "--mod") panel.mod = num();
		else if (a == "--trails") panel.trails = true;
		else if (a == "--wow-depth") panel.tape.wowDepth = num();
		else if (a == "--wow-time") panel.tape.wowTime = num();
		else if (a == "--flutter-depth") panel.tape.flutterDepth = num();
		else if (a == "--flutter-time") panel.tape.flutterTime = num();
		else if (a == "--glide") panel.tape.glide = num();
		else if (a == "--mono") stereo = false;
		else if (a == "--set")
		{
			const auto v = next();
			const auto eq = v.find('=');
			if (eq == std::string::npos) return usage();
			pokes.emplace_back(static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 16)),
				static_cast<uint32_t>(std::strtoul(v.c_str() + eq + 1, nullptr, 16)) & 0xffffff);
		}
		else if (a == "--tap") events.push_back({num(), 0});
		else if (a == "--off") events.push_back({num(), 1});
		else if (a == "--on") events.push_back({num(), 2});
		else if (a == "--function" || a == "--model" || a == "--switch")
		{
			const double at = a == "--switch" ? num() : 0.0;
			const auto v = next();
			int found = -1;
			if (a != "--model")
				for (int f = 0; f < ep::NumFunctions; ++f)
					if (v == functions[f]) { found = 3; if (a == "--switch") events.push_back({at, 3, f}); else panel.function = static_cast<ep::Function>(f); }
			if (a != "--function")
				for (int m = 0; m < ep::NumModels; ++m)
					if (v == models[m]) { found = 4; if (a == "--switch") events.push_back({at, 4, m}); else panel.model = static_cast<ep::Model>(m); }
			if (found < 0) { std::fprintf(stderr, "unknown %s %s\n", a.c_str(), v.c_str()); return 2; }
		}
		else return usage();
	}
	if (out.empty())
		return usage();

	const auto frames = static_cast<size_t>(seconds * ep::Dock::SampleRate);
	std::vector<float> input(2 * frames, 0.0f);
	if (!in.empty())
	{
		if (!wav::readStereo(in, input, frames, static_cast<uint32_t>(ep::Dock::SampleRate)))
		{
			std::fprintf(stderr, "cannot read %s (it must be a WAV at 39060 Hz)\n", in.c_str());
			return 1;
		}
	}
	else
	{
		std::mt19937 rng(1);
		std::uniform_real_distribution<float> uni(-1.0f, 1.0f);
		for (size_t i = 0; i < frames; ++i)
		{
			const double t = i / ep::Dock::SampleRate;
			float v = 0;
			if (signal == "silence") v = 0.0f;
			else if (signal == "impulse") v = i == 0 ? 0.5f : 0.0f;
			else if (signal == "noise") v = t < 0.2 ? 0.3f * uni(rng) : 0.0f;
			else if (signal.rfind("sine", 0) == 0)
				v = static_cast<float>(0.3 * std::sin(2 * M_PI * (signal.size() > 5 ? std::atof(signal.c_str() + 5) : 440.0) * t));
			else	// a plucked note, A2, decaying over half a second
				v = t < 0.6 ? static_cast<float>(0.4 * std::exp(-t * 7) * (std::sin(2 * M_PI * 110 * t) + 0.5 * std::sin(2 * M_PI * 220 * t)
					+ 0.25 * std::sin(2 * M_PI * 330 * t) + 0.12 * std::sin(2 * M_PI * 880 * t))) : 0.0f;
			input[2 * i] = input[2 * i + 1] = v;
		}
	}

	ep::Dock dock(program, stereo ? ep::Dock::PinStereo : 0);
	if (!dock.ready())
	{
		std::fprintf(stderr, "the DSP program did not start\n");
		return 1;
	}
	ep::Controller ctl(stereo);
	ctl.setPanel(panel);
	ctl.update(dock);
	for (const auto& [addr, value] : pokes)
		dock.write(addr, value);
	std::vector<float> settle(2 * 256, 0.0f), sink(2 * 256);
	for (int i = 0; i < 4; ++i)
		dock.process(settle.data(), sink.data(), 256);

	std::vector<float> output(2 * frames);
	const uint64_t start = dock.frames();
	std::vector<bool> applied(events.size(), false);
	for (size_t done = 0; done < frames;)
	{
		// the events up to the next update, as the controller's interval stands (the update may shorten it), once each
		const auto upTo = done + ctl.interval();
		for (size_t k = 0; k < events.size(); ++k)
		{
			const auto& e = events[k];
			const auto at = static_cast<size_t>(e.at * ep::Dock::SampleRate);
			if (applied[k] || at >= upTo)
				continue;
			applied[k] = true;
			if (e.kind == 0) ctl.tap(start + at);
			else if (e.kind <= 2) ctl.setEngaged(e.kind == 2);
			else
			{
				if (e.kind == 3) panel.function = static_cast<ep::Function>(e.value);
				else panel.model = static_cast<ep::Model>(e.value);
				ctl.setPanel(panel);
			}
		}
		ctl.update(dock);
		const auto n = std::min<size_t>(ctl.interval(), frames - done);
		dock.process(&input[2 * done], &output[2 * done], n);
		done += n;
	}
	std::printf("delay %.1f ms, quarter %.1f ms%s\n", ctl.delayMs(), ctl.quarterMs(), ctl.tapped() ? " (tapped)" : "");
	if (!wav::writeStereoFloat(out, output, static_cast<uint32_t>(ep::Dock::SampleRate)))
	{
		std::fprintf(stderr, "cannot write %s\n", out.c_str());
		return 1;
	}
	return 0;
}
