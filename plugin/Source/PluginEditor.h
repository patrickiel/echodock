// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#pragma once
// The plain editor, for systems without a WebView: the same controls as JUCE widgets.

#include <array>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"

class EchoDockEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
	explicit EchoDockEditor(EchoDockProcessor& _p);
	~EchoDockEditor() override;

	void paint(juce::Graphics& _g) override;
	void resized() override;

private:
	void timerCallback() override;
	void chooseFlash();

	using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
	using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
	using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

	EchoDockProcessor& m_proc;
	juce::TextButton m_add{"Add flash image..."};
	juce::Label m_status;
	std::array<juce::Slider, EchoDockProcessor::NumKnobs> m_knobs;
	std::array<juce::Label, EchoDockProcessor::NumKnobs> m_knobLabels;
	std::array<std::unique_ptr<SliderAttachment>, EchoDockProcessor::NumKnobs> m_knobAttachments;
	juce::ComboBox m_function, m_model;
	std::unique_ptr<ComboAttachment> m_functionAttachment, m_modelAttachment;
	juce::ToggleButton m_trails{"Trails"};
	std::unique_ptr<ButtonAttachment> m_trailsAttachment;
	juce::TextButton m_tap{"TAP"}, m_onOff{"ON / OFF"};
	juce::Rectangle<float> m_led;
	bool m_ledLit = false;
	juce::String m_note;
	uint32_t m_noteUntil = 0;

	std::unique_ptr<juce::FileChooser> m_chooser;
	juce::LookAndFeel_V4 m_laf;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(EchoDockEditor)
};
