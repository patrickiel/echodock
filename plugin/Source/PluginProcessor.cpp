// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#include "PluginProcessor.h"

#include "FlashLibrary.h"
#include "PluginEditor.h"
#include "WebEditor.h"

namespace
{
	constexpr double g_dockRate = ep::Dock::SampleRate;
	constexpr int g_chunk = ep::Controller::Interval;	// dock frames per controller update at most (1.6 ms)
	constexpr int g_prime = 256;		// dock frames of output kept ahead of the host
}

EchoDockProcessor::EchoDockProcessor()
	: AudioProcessor(BusesProperties()
		.withInput("Input", juce::AudioChannelSet::stereo(), true)
		.withOutput("Output", juce::AudioChannelSet::stereo(), true))
	, m_state(*this, nullptr, "ECHODOCK", createLayout())
{
	for (int k = 0; k < NumKnobs; ++k)
		m_knobs[k] = m_state.getRawParameterValue(KnobIds[k]);
	for (int k = 0; k < NumTune; ++k)
		m_tune[k] = m_state.getRawParameterValue(ep::TapeTuneInfos[k].id);
	m_function = m_state.getRawParameterValue("function");
	m_model = m_state.getRawParameterValue("model");
	m_trails = m_state.getRawParameterValue("trails");
	m_on = m_state.getRawParameterValue("on");
	startEngine();
	startTimer(500);
}

EchoDockProcessor::~EchoDockProcessor()
{
	stopTimer();
	delete m_next.exchange(nullptr);
	delete m_retired.exchange(nullptr);
}

juce::StringArray EchoDockProcessor::functionNames()
{
	return {"Normal", "Tap 8th Triplet", "Tap Dotted 8th", "Slap", "Swell", "Sweep", "Ducking", "Multi 1", "Multi 2",
		"Ping Pong", "Reverse"};
}

juce::StringArray EchoDockProcessor::modelNames()
{
	return {"Tape", "Digital", "Analog"};
}

juce::AudioProcessorValueTreeState::ParameterLayout EchoDockProcessor::createLayout()
{
	juce::AudioProcessorValueTreeState::ParameterLayout l;
	const ep::Panel defaults;
	const char* names[NumKnobs] = {"Mix", "Repeat", "Time", "Mod"};
	const float values[NumKnobs] = {defaults.mix, defaults.repeat, defaults.time, defaults.mod};
	for (int k = 0; k < NumKnobs; ++k)
		l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{KnobIds[k], 1}, names[k], juce::NormalisableRange<float>(0.0f, 1.0f), values[k]));
	l.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"function", 1}, "Function", functionNames(), static_cast<int>(defaults.function)));
	l.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"model", 1}, "Model", modelNames(), static_cast<int>(defaults.model)));
	l.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"trails", 1}, "Trails", defaults.trails));
	l.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"on", 1}, "On", true));

	// Tape's wander, in its own units. Added in 0.3.0 (version hint 2); a project saved before has none of them and
	// gets the defaults
	const ep::TapeTune tune;
	for (const auto& t : ep::TapeTuneInfos)
	{
		const auto lo = static_cast<float>(t.min), hi = static_cast<float>(t.max);
		auto range = t.log
			? juce::NormalisableRange<float>(lo, hi,
				[](const float _lo, const float _hi, const float _n) { return _lo * std::pow(_hi / _lo, _n); },
				[](const float _lo, const float _hi, const float _v) { return juce::jlimit(0.0f, 1.0f, std::log(_v / _lo) / std::log(_hi / _lo)); })
			: juce::NormalisableRange<float>(lo, hi);
		l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{t.id, 2}, t.name, range, static_cast<float>(tune.*t.field),
			juce::AudioParameterFloatAttributes().withLabel(t.unit)
				.withStringFromValueFunction([](const float _v, int) { return juce::String(_v, 2); })));
	}
	return l;
}

void EchoDockProcessor::startEngine()
{
	ep::Program program;
	if (!FlashLibrary::load(program))
		return;
	auto engine = std::make_unique<Engine>(program);
	if (!engine->dock.ready())
		return;
	m_version = program.version;
	delete m_next.exchange(engine.release());
	m_haveEngine.store(true);
}

void EchoDockProcessor::timerCallback()
{
	delete m_retired.exchange(nullptr);
}

juce::String EchoDockProcessor::addFlash(const juce::Array<juce::File>& _items)
{
	const auto summary = FlashLibrary::import(_items);
	if (!m_haveEngine.load())
		startEngine();
	return summary;
}

juce::String EchoDockProcessor::addFlashData(const std::vector<juce::MemoryBlock>& _files)
{
	const auto summary = FlashLibrary::importData(_files);
	if (!m_haveEngine.load())
		startEngine();
	return summary;
}

void EchoDockProcessor::tap()
{
	const juce::SpinLock::ScopedLockType sl(m_tapLock);
	const double now = juce::Time::getMillisecondCounterHiRes();
	m_tapFifo.write(1).forEach([&](const int _i) { m_tapMs[static_cast<size_t>(_i)] = now; });
	m_tapCount.fetch_add(1);
}

void EchoDockProcessor::toggle()
{
	auto* p = m_state.getParameter("on");
	p->beginChangeGesture();
	p->setValueNotifyingHost(p->getValue() > 0.5f ? 0.0f : 1.0f);
	p->endChangeGesture();
}

bool EchoDockProcessor::engaged() const
{
	return m_on->load() > 0.5f;
}

ep::Panel EchoDockProcessor::panelNow() const
{
	ep::Panel p;
	p.mix = m_knobs[0]->load();
	p.repeat = m_knobs[1]->load();
	p.time = m_knobs[2]->load();
	p.mod = m_knobs[3]->load();
	p.function = static_cast<ep::Function>(juce::jlimit(0, ep::NumFunctions - 1, juce::roundToInt(m_function->load())));
	p.model = static_cast<ep::Model>(juce::jlimit(0, ep::NumModels - 1, juce::roundToInt(m_model->load())));
	p.trails = m_trails->load() > 0.5f;
	for (int k = 0; k < NumTune; ++k)
		p.tape.*ep::TapeTuneInfos[k].field = m_tune[k]->load();
	return p;
}

void EchoDockProcessor::prepareToPlay(const double _sampleRate, const int _blockSize)
{
	m_hostRate = _sampleRate;
	m_toDock.setRates(_sampleRate, g_dockRate);
	m_fromDock.setRates(g_dockRate, _sampleRate);
	std::vector<float> zeros(g_prime, 0.0f);
	m_fromDock.push(zeros.data(), zeros.data(), zeros.size());

	const auto maxIn = static_cast<size_t>(_blockSize) + 64;
	for (auto* v : {&m_inL, &m_inR, &m_outL, &m_outR, &m_mono})
		v->resize(maxIn);
	m_sense.prepare(_sampleRate);

	// into the dock through one resampler, out through the other, which starts g_prime frames ahead; the dock
	// adds its own
	const double latency = StreamResampler::Delay + (g_prime + StreamResampler::Delay + ep::Dock::Latency) / g_dockRate * _sampleRate;
	setLatencySamples(juce::roundToInt(latency));
}

bool EchoDockProcessor::isBusesLayoutSupported(const BusesLayout& _layouts) const
{
	const auto out = _layouts.getMainOutputChannelSet();
	const auto in = _layouts.getMainInputChannelSet();
	return (out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono())
		&& (in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono());
}

void EchoDockProcessor::runEngine(size_t _frames)
{
	auto& e = *m_engine;
	float l[g_chunk], r[g_chunk], io[2 * g_chunk], out[2 * g_chunk];
	while (_frames > 0)
	{
		// taps, placed on the dock's clock by the time they came at
		m_tapFifo.read(m_tapFifo.getNumReady()).forEach([&](const int _i)
		{
			const double ms = m_tapMs[static_cast<size_t>(_i)];
			const double frame = static_cast<double>(m_blockFrame) + (ms - m_blockMs) * g_dockRate / 1000.0;
			e.controller.tap(static_cast<uint64_t>(std::max(0.0, frame)));
		});

		e.controller.setPanel(panelNow());
		e.controller.setEngaged(engaged());
		e.controller.setMonoOutput(m_monoOut);
		e.controller.update(e.dock);

		// shorter steps while the controller fades around a switch
		const auto n = std::min<size_t>(_frames, e.controller.interval());
		m_toDock.pull(l, r, n);
		for (size_t i = 0; i < n; ++i) { io[2 * i] = l[i]; io[2 * i + 1] = r[i]; }
		e.dock.process(io, out, n);
		for (size_t i = 0; i < n; ++i) { l[i] = out[2 * i]; r[i] = out[2 * i + 1]; }
		m_fromDock.push(l, r, n);
		_frames -= n;
	}
	m_quarterMs.store(e.controller.quarterMs());
	m_delayMs.store(e.controller.delayMs());
	m_tapped.store(e.controller.tapped());
}

void EchoDockProcessor::processBlock(juce::AudioBuffer<float>& _buffer, juce::MidiBuffer&)
{
	juce::ScopedNoDenormals noDenormals;
	const int n = _buffer.getNumSamples();
	const int chIn = getTotalNumInputChannels(), chOut = getTotalNumOutputChannels();
	if (n == 0 || chOut == 0 || static_cast<size_t>(n) > m_outL.size())
		return;

	if (auto* next = m_next.exchange(nullptr))
	{
		if (m_engine)
			delete m_retired.exchange(m_engine.release());	// the timer frees it; at most one waits there
		m_engine.reset(next);
		m_toDock.reset();
		m_fromDock.reset();
		std::vector<float> zeros(g_prime, 0.0f);
		m_fromDock.push(zeros.data(), zeros.data(), zeros.size());
	}
	if (!m_engine)
		return;		// no flash image yet: the input passes as it is

	// a mono input feeds both sides, as the dock's right input jack does with nothing plugged into it. So does a
	// stereo input with one side empty
	const float* inL = _buffer.getReadPointer(0);
	const float* inR = inL;
	if (chIn > 1)
	{
		m_sense.process(inL, _buffer.getReadPointer(1), m_inL.data(), m_inR.data(), static_cast<size_t>(n));
		inL = m_inL.data();
		inR = m_inR.data();
	}
	m_inputSource.store(chIn > 1 ? m_sense.source() : InputSense::Source::Left);
	m_monoOut = chOut == 1;

	m_blockMs = juce::Time::getMillisecondCounterHiRes();
	m_blockFrame = m_engine->dock.frames();
	m_toDock.push(inL, inR, static_cast<size_t>(n));
	runEngine(m_toDock.available());

	const auto take = std::min<size_t>(m_fromDock.available(), static_cast<size_t>(n));
	m_fromDock.pull(m_outL.data(), m_outR.data(), take);
	for (size_t i = take; i < static_cast<size_t>(n); ++i)
		m_outL[i] = m_outR[i] = 0.0f;

	if (chOut > 1)
	{
		_buffer.copyFrom(0, 0, m_outL.data(), n);
		_buffer.copyFrom(1, 0, m_outR.data(), n);
	}
	else
	{
		// the sum: the controller gives each side half (Controller::setMonoOutput)
		for (int i = 0; i < n; ++i)
			m_mono[static_cast<size_t>(i)] = m_outL[static_cast<size_t>(i)] + m_outR[static_cast<size_t>(i)];
		_buffer.copyFrom(0, 0, m_mono.data(), n);
	}
}

void EchoDockProcessor::getStateInformation(juce::MemoryBlock& _dest)
{
	// the controls only, never the firmware
	if (auto xml = m_state.copyState().createXml())
		copyXmlToBinary(*xml, _dest);
}

void EchoDockProcessor::setStateInformation(const void* _data, const int _size)
{
	if (auto xml = getXmlFromBinary(_data, _size))
	{
		auto tree = juce::ValueTree::fromXml(*xml);
		if (tree.isValid() && tree.hasType(m_state.state.getType()))
			m_state.replaceState(tree);
	}
}

juce::AudioProcessorEditor* EchoDockProcessor::createEditor()
{
	// the HTML editor when the system has a WebView (WebKitGTK on Linux), the native one otherwise
	if (EchoDockWebEditor::isSupported())
		return new EchoDockWebEditor(*this);
	return new EchoDockEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
	return new EchoDockProcessor();
}
