// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#include "PluginEditor.h"

namespace
{
	const juce::Colour g_face{0xff1f4a25};
	const juce::Colour g_accent{0xfff4f3ee};
	const juce::Colour g_text{0xffffffff};
	const char* g_knobNames[EchoDockProcessor::NumKnobs] = {"MIX", "REPEAT", "TIME", "MOD"};
}

EchoDockEditor::EchoDockEditor(EchoDockProcessor& _p) : AudioProcessorEditor(_p), m_proc(_p)
{
	m_laf.setColour(juce::Slider::rotarySliderFillColourId, g_accent);
	m_laf.setColour(juce::Slider::rotarySliderOutlineColourId, g_face);
	m_laf.setColour(juce::ComboBox::backgroundColourId, g_face);
	m_laf.setColour(juce::TextButton::buttonColourId, g_face);
	setLookAndFeel(&m_laf);

	addAndMakeVisible(m_add);
	m_add.onClick = [this] { chooseFlash(); };
	m_status.setColour(juce::Label::textColourId, g_text);
	addAndMakeVisible(m_status);

	for (int k = 0; k < EchoDockProcessor::NumKnobs; ++k)
	{
		auto& s = m_knobs[static_cast<size_t>(k)];
		s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
		s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
		addAndMakeVisible(s);
		m_knobAttachments[static_cast<size_t>(k)] = std::make_unique<SliderAttachment>(m_proc.state(), EchoDockProcessor::KnobIds[k], s);
		auto& l = m_knobLabels[static_cast<size_t>(k)];
		l.setText(g_knobNames[k], juce::dontSendNotification);
		l.setJustificationType(juce::Justification::centred);
		l.setColour(juce::Label::textColourId, g_text);
		addAndMakeVisible(l);
	}
	m_function.addItemList(EchoDockProcessor::functionNames(), 1);
	m_model.addItemList(EchoDockProcessor::modelNames(), 1);
	addAndMakeVisible(m_function);
	addAndMakeVisible(m_model);
	m_functionAttachment = std::make_unique<ComboAttachment>(m_proc.state(), "function", m_function);
	m_modelAttachment = std::make_unique<ComboAttachment>(m_proc.state(), "model", m_model);
	addAndMakeVisible(m_trails);
	m_trailsAttachment = std::make_unique<ButtonAttachment>(m_proc.state(), "trails", m_trails);
	addAndMakeVisible(m_tap);
	addAndMakeVisible(m_onOff);
	m_tap.onStateChange = [this] { if (m_tap.isDown()) m_proc.tap(); };
	m_onOff.onClick = [this] { m_proc.toggle(); };

	setSize(560, 330);
	startTimerHz(30);
}

EchoDockEditor::~EchoDockEditor()
{
	setLookAndFeel(nullptr);
}

void EchoDockEditor::paint(juce::Graphics& _g)
{
	_g.fillAll(juce::Colour(0xff33733a));
	const auto colour = m_proc.engaged() ? juce::Colour(0xff5cff4a) : juce::Colour(0xffffb02e);
	_g.setColour(m_ledLit ? colour : colour.withBrightness(0.25f));
	_g.fillEllipse(m_led);
}

void EchoDockEditor::resized()
{
	auto r = getLocalBounds().reduced(12);
	auto top = r.removeFromTop(28);
	m_add.setBounds(top.removeFromLeft(150));
	top.removeFromLeft(10);
	m_status.setBounds(top);
	r.removeFromTop(10);
	auto knobs = r.removeFromTop(140);
	const int w = knobs.getWidth() / EchoDockProcessor::NumKnobs;
	for (size_t k = 0; k < m_knobs.size(); ++k)
	{
		auto c = knobs.removeFromLeft(w);
		m_knobLabels[k].setBounds(c.removeFromBottom(20));
		m_knobs[k].setBounds(c.reduced(8));
	}
	r.removeFromTop(10);
	auto row = r.removeFromTop(28);
	m_function.setBounds(row.removeFromLeft(200));
	row.removeFromLeft(10);
	m_model.setBounds(row.removeFromLeft(120));
	row.removeFromLeft(10);
	m_trails.setBounds(row.removeFromLeft(100));
	r.removeFromTop(16);
	auto feet = r.removeFromTop(40);
	m_led = feet.removeFromLeft(40).toFloat().withSizeKeepingCentre(14, 14);
	m_onOff.setBounds(feet.removeFromLeft(140));
	feet.removeFromLeft(10);
	m_tap.setBounds(feet.removeFromLeft(100));
}

void EchoDockEditor::timerCallback()
{
	const double q = std::max(20.0, m_proc.quarterMs());
	const bool lit = std::fmod(juce::Time::getMillisecondCounterHiRes(), q) < std::min(80.0, q / 2);
	if (lit != m_ledLit)
	{
		m_ledLit = lit;
		repaint(m_led.toNearestInt().expanded(2));
	}
	juce::String text;
	if (juce::Time::getMillisecondCounter() < m_noteUntil)
		text = m_note;
	else if (!m_proc.hasFlash())
		text = "Add your module's flash image to start";
	else
		text = juce::String(m_proc.delayMs(), 0) + " ms" + (m_proc.tapped() ? " (tapped)" : "");
	if (text != m_status.getText())
		m_status.setText(text, juce::dontSendNotification);
}

void EchoDockEditor::chooseFlash()
{
	m_chooser = std::make_unique<juce::FileChooser>("Add the module's flash image (.bin, or .zip)",
		juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*");
	m_chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this](const juce::FileChooser& _fc)
	{
		const auto files = _fc.getResults();
		if (files.isEmpty())
			return;
		m_note = m_proc.addFlash(files);
		m_noteUntil = juce::Time::getMillisecondCounter() + 5000;
	});
}
