// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#pragma once
// The editor as the HTML page in ui/index.html, shown in a JUCE 8 WebView. Bridge contract (see the page's script):
// UI → host: event "echodock" {type: param {id, value} | gesture {id, begin} | choice {id, value} | toggle {id, value}
//   | tap | footswitch | addFlash | flashData {data (base64)} | flashDone}
// host → UI: event "echodock" {fn, args} calling window.echodock.<fn>(...args).

#include <map>
#include <memory>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include "PluginProcessor.h"

class EchoDockWebEditor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
	explicit EchoDockWebEditor(EchoDockProcessor& _p);
	~EchoDockWebEditor() override;

	void resized() override;

	// On Linux the page runs in WebKitGTK in another process: a file drag goes to the plugin window, never to the
	// page, so the editor takes the drop. Elsewhere the WebView takes drops itself
	bool isInterestedInFileDrag(const juce::StringArray& _files) override;
	void fileDragEnter(const juce::StringArray& _files, int _x, int _y) override;
	void fileDragExit(const juce::StringArray& _files) override;
	void filesDropped(const juce::StringArray& _files, int _x, int _y) override;

	static bool isSupported();

private:
	struct Browser;

	static juce::WebBrowserComponent::Options options(EchoDockWebEditor& _self);
	void onUiEvent(const juce::var& _msg);
	void call(const juce::String& _fn, const juce::Array<juce::var>& _args);
	void pushAll();
	void timerCallback() override;
	void chooseFlash();
	void imported(const juce::String& _summary);

	EchoDockProcessor& m_proc;
	std::unique_ptr<Browser> m_browser;
	bool m_loaded = false;

	// what the page shows, to send only changes
	std::map<juce::String, float> m_sent;
	std::map<juce::String, bool> m_dragging;
	juce::String m_sentTempo, m_sentFlash;

	std::unique_ptr<juce::FileChooser> m_chooser;
	std::vector<juce::MemoryBlock> m_dropped;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(EchoDockWebEditor)
};
