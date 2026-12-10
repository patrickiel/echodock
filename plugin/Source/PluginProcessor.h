// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#pragma once
// Runs the DSP program from the user's flash image on the emulated dock, with ep::Controller in place of the
// module's microcontroller. The dock runs at 39 060 Hz; two resamplers connect it to the host's rate.

#include <atomic>
#include <iterator>
#include <memory>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>

#include "InputSense.h"
#include "Resampler.h"
#include "controller.h"
#include "dock.h"

class EchoDockProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
	static constexpr int NumKnobs = 4;
	static constexpr const char* KnobIds[NumKnobs] = {"mix", "repeat", "time", "mod"};
	// Tape's wander (ep::TapeTune): parameters in their own units, not on the pedal's face
	static constexpr int NumTune = static_cast<int>(std::size(ep::TapeTuneInfos));

	EchoDockProcessor();
	~EchoDockProcessor() override;

	// the flash image (message thread). Returns a summary for the UI
	juce::String addFlash(const juce::Array<juce::File>& _items);
	juce::String addFlashData(const std::vector<juce::MemoryBlock>& _files);
	bool hasFlash() const { return m_haveEngine.load(); }
	// the input as the dock gets it: in stereo, or one side feeding both (InputSense)
	InputSense::Source inputSource() const { return m_inputSource.load(); }
	juce::String version() const { return m_version; }

	// the footswitch: a light tap sets the tempo, a full press switches the effect on and off
	void tap();
	void toggle();

	// what the LED shows: on (green) or off (amber), flashing every quarter note. tapCount() changes with every
	// tap, so the UI can start the flash anew
	bool engaged() const;
	double quarterMs() const { return m_quarterMs.load(); }
	double delayMs() const { return m_delayMs.load(); }
	bool tapped() const { return m_tapped.load(); }
	uint32_t tapCount() const { return m_tapCount.load(); }

	juce::AudioProcessorValueTreeState& state() { return m_state; }

	// AudioProcessor
	void prepareToPlay(double _sampleRate, int _blockSize) override;
	void releaseResources() override {}
	bool isBusesLayoutSupported(const BusesLayout& _layouts) const override;
	void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

	juce::AudioProcessorEditor* createEditor() override;
	bool hasEditor() const override { return true; }

	const juce::String getName() const override { return JucePlugin_Name; }
	bool acceptsMidi() const override { return false; }
	bool producesMidi() const override { return false; }
	bool isMidiEffect() const override { return false; }
	double getTailLengthSeconds() const override { return 10.0; }

	int getNumPrograms() override { return 1; }
	int getCurrentProgram() override { return 0; }
	void setCurrentProgram(int) override {}
	const juce::String getProgramName(int) override { return {}; }
	void changeProgramName(int, const juce::String&) override {}

	void getStateInformation(juce::MemoryBlock& _dest) override;
	void setStateInformation(const void* _data, int _size) override;

	static juce::StringArray functionNames();
	static juce::StringArray modelNames();

private:
	struct Engine
	{
		explicit Engine(const ep::Program& _p) : dock(_p) {}
		ep::Dock dock;
		ep::Controller controller;
	};

	static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
	void startEngine();						// message thread: boots the dock for the installed image
	void timerCallback() override;			// frees an engine the audio thread let go of
	ep::Panel panelNow() const;
	void runEngine(size_t _frames);

	juce::AudioProcessorValueTreeState m_state;
	std::atomic<float>* m_knobs[NumKnobs]{};
	std::atomic<float>* m_tune[NumTune]{};
	std::atomic<float>* m_function = nullptr;
	std::atomic<float>* m_model = nullptr;
	std::atomic<float>* m_trails = nullptr;
	std::atomic<float>* m_on = nullptr;

	// engines change hands through these slots, so that the audio thread never waits and never frees one
	std::unique_ptr<Engine> m_engine;		// audio thread
	std::atomic<Engine*> m_next{nullptr};
	std::atomic<Engine*> m_retired{nullptr};
	std::atomic<bool> m_haveEngine{false};
	juce::String m_version;

	// taps from the UI, with the time they came: the audio thread places each on the dock's clock
	static constexpr int TapRing = 16;
	std::array<double, TapRing> m_tapMs{};
	juce::AbstractFifo m_tapFifo{TapRing};
	juce::SpinLock m_tapLock;				// more than one writer (UI, tests)
	double m_blockMs = 0.0;					// audio thread: when the last block started, and the dock frame then
	uint64_t m_blockFrame = 0;

	StreamResampler m_toDock, m_fromDock;
	InputSense m_sense;
	std::vector<float> m_inL, m_inR, m_outL, m_outR, m_mono;
	double m_hostRate = 48000.0;
	bool m_monoOut = false;					// audio thread: the host takes one channel
	std::atomic<InputSense::Source> m_inputSource{InputSense::Source::Both};

	std::atomic<double> m_quarterMs{500.0}, m_delayMs{500.0};
	std::atomic<bool> m_tapped{false};
	std::atomic<uint32_t> m_tapCount{0};

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(EchoDockProcessor)
};
