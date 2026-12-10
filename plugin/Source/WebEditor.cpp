// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#include "WebEditor.h"

#include "BinaryData.h"
#include "FlashLibrary.h"

#if JUCE_LINUX || JUCE_BSD
 #include <dlfcn.h>
#endif

namespace
{
	constexpr int g_width = 640, g_height = 746;	// the page: a 36 px bar, and the pedal at 640 x 710, which scales to fit
	const char* g_event = "echodock";
	// the four knobs and Tape's tuning sliders: the page gets and sends them from 0 to 1
	const juce::StringArray g_floats = []
	{
		juce::StringArray ids{"mix", "repeat", "time", "mod"};
		for (const auto& t : ep::TapeTuneInfos)
			ids.add(t.id);
		return ids;
	}();
	const juce::StringArray g_choices{"function", "model"};
	const juce::StringArray g_toggles{"trails", "on"};

	std::vector<std::byte> pageBytes()
	{
		const auto* p = reinterpret_cast<const std::byte*>(BinaryData::index_html);
		return {p, p + BinaryData::index_htmlSize};
	}

	// What the page needs of the WebView. On Windows that is WebView2, which JUCE only uses when asked to, and which
	// keeps its data in a folder that has to be writable: the host's own often is not
	juce::WebBrowserComponent::Options baseOptions()
	{
		return juce::WebBrowserComponent::Options{}
#if JUCE_WINDOWS
			.withBackend(juce::WebBrowserComponent::Options::Backend::webview2)
			.withWinWebView2Options(juce::WebBrowserComponent::Options::WinWebView2{}
				.withUserDataFolder(FlashLibrary::folder().getChildFile("WebView2")))
#endif
			.withNativeIntegrationEnabled();
	}
}

struct EchoDockWebEditor::Browser : juce::WebBrowserComponent
{
	Browser(const Options& _o, std::function<void()> _onLoaded) : WebBrowserComponent(_o), onLoaded(std::move(_onLoaded)) {}
	void pageFinishedLoading(const juce::String&) override { if (onLoaded) onLoaded(); }
	std::function<void()> onLoaded;
};

juce::WebBrowserComponent::Options EchoDockWebEditor::options(EchoDockWebEditor& _self)
{
	return baseOptions()
		.withKeepPageLoadedWhenBrowserIsHidden()
		.withResourceProvider([](const juce::String& _path) -> std::optional<juce::WebBrowserComponent::Resource>
		{
			if (_path == "/" || _path == "/index.html")
				return juce::WebBrowserComponent::Resource{pageBytes(), "text/html; charset=utf-8"};
			return std::nullopt;
		})
		.withEventListener(g_event, [&_self](const juce::var& _msg) { _self.onUiEvent(_msg); });
}

bool EchoDockWebEditor::isSupported()
{
#if JUCE_LINUX || JUCE_BSD
	// JUCE says yes here whether WebKitGTK is installed or not, and then shows an empty window
	static const bool installed = []
	{
		for (const char* name : {"libwebkit2gtk-4.1.so.0", "libwebkit2gtk-4.0.so.37"})
			if (void* lib = dlopen(name, RTLD_LAZY | RTLD_LOCAL))
			{
				dlclose(lib);
				return true;
			}
		return false;
	}();
	if (!installed)
		return false;
#endif
	return juce::WebBrowserComponent::areOptionsSupported(baseOptions());
}

EchoDockWebEditor::EchoDockWebEditor(EchoDockProcessor& _p) : AudioProcessorEditor(_p), m_proc(_p)
{
	m_browser = std::make_unique<Browser>(options(*this), [this]
	{
		m_loaded = true;
		pushAll();
	});
	addAndMakeVisible(*m_browser);

	setResizable(true, true);
	setResizeLimits(g_width * 3 / 5, g_height * 3 / 5, g_width * 3 / 2, g_height * 3 / 2);
	if (auto* c = getConstrainer())
		c->setFixedAspectRatio(static_cast<double>(g_width) / g_height);
	setSize(g_width * 4 / 5, g_height * 4 / 5);

	m_browser->goToURL(juce::WebBrowserComponent::getResourceProviderRoot());
	startTimerHz(30);
}

EchoDockWebEditor::~EchoDockWebEditor()
{
	stopTimer();
	for (const auto& [id, on] : m_dragging)
		if (on)
			if (auto* p = m_proc.state().getParameter(id))
				p->endChangeGesture();
}

void EchoDockWebEditor::resized()
{
	m_browser->setBounds(getLocalBounds());
}

void EchoDockWebEditor::call(const juce::String& _fn, const juce::Array<juce::var>& _args)
{
	if (!m_loaded)
		return;
	auto* o = new juce::DynamicObject();
	o->setProperty("fn", _fn);
	o->setProperty("args", _args);
	m_browser->emitEventIfBrowserIsVisible(g_event, juce::var(o));
}

void EchoDockWebEditor::onUiEvent(const juce::var& _msg)
{
	const auto type = _msg["type"].toString();
	const auto id = _msg["id"].toString();
	auto set = [this, &id](const float _normalised)
	{
		auto* p = m_proc.state().getParameter(id);
		if (p == nullptr)
			return;
		const bool gesture = !m_dragging[id];
		if (gesture) p->beginChangeGesture();
		p->setValueNotifyingHost(_normalised);
		if (gesture) p->endChangeGesture();
		m_sent[id] = p->getValue();
	};

	if (type == "param" && g_floats.contains(id))
		set(juce::jlimit(0.0f, 1.0f, static_cast<float>(static_cast<double>(_msg["value"]))));
	else if (type == "choice" && g_choices.contains(id))
	{
		if (auto* p = m_proc.state().getParameter(id))
			set(p->convertTo0to1(static_cast<float>(static_cast<int>(_msg["value"]))));
	}
	else if (type == "toggle" && g_toggles.contains(id))
		set(static_cast<bool>(_msg["value"]) ? 1.0f : 0.0f);
	else if (type == "gesture" && g_floats.contains(id))
	{
		const bool begin = _msg["begin"];
		if (begin != m_dragging[id])
		{
			m_dragging[id] = begin;
			if (auto* p = m_proc.state().getParameter(id))
			{
				if (begin) p->beginChangeGesture();
				else p->endChangeGesture();
			}
		}
	}
	else if (type == "tap")
		m_proc.tap();
	else if (type == "footswitch")
		m_proc.toggle();
	else if (type == "addFlash")
		chooseFlash();
	else if (type == "flashData")
	{
		juce::MemoryOutputStream mo;
		if (juce::Base64::convertFromBase64(mo, _msg["data"].toString()))
			m_dropped.push_back(mo.getMemoryBlock());
	}
	else if (type == "flashDone")
	{
		const auto summary = m_proc.addFlashData(m_dropped);
		m_dropped.clear();
		imported(summary);
	}
}

void EchoDockWebEditor::imported(const juce::String& _summary)
{
	pushAll();
	call("notify", {_summary});
}

bool EchoDockWebEditor::isInterestedInFileDrag(const juce::StringArray&)
{
	return true;
}

void EchoDockWebEditor::fileDragEnter(const juce::StringArray&, int, int)
{
	call("setDragging", {true});
}

void EchoDockWebEditor::fileDragExit(const juce::StringArray&)
{
	call("setDragging", {false});
}

void EchoDockWebEditor::filesDropped(const juce::StringArray& _files, int, int)
{
	call("setDragging", {false});
	juce::Array<juce::File> items;
	for (const auto& f : _files)
		items.add(juce::File(f));
	imported(m_proc.addFlash(items));
}

void EchoDockWebEditor::chooseFlash()
{
	m_chooser = std::make_unique<juce::FileChooser>("Add the module's flash image (.bin, or .zip)",
		juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*");
	m_chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
		| juce::FileBrowserComponent::canSelectMultipleItems, [this](const juce::FileChooser& _fc)
	{
		const auto files = _fc.getResults();
		if (!files.isEmpty())
			imported(m_proc.addFlash(files));
	});
}

void EchoDockWebEditor::pushAll()
{
	if (!m_loaded)
		return;
	m_sent.clear();
	m_sentTempo.clear();
	m_sentFlash.clear();
	timerCallback();
}

void EchoDockWebEditor::timerCallback()
{
	if (!m_loaded)
		return;

	const juce::String flash = m_proc.hasFlash() ? m_proc.version() : juce::String("-");
	if (flash != m_sentFlash)
	{
		m_sentFlash = flash;
		call("setFlash", {m_proc.hasFlash(), m_proc.version()});
	}

	// parameters changed by the host (automation, presets, the generic editor)
	for (const auto& id : g_floats)
	{
		auto* p = m_proc.state().getParameter(id);
		const float v = p->getValue();
		const auto it = m_sent.find(id);
		if (!m_dragging[id] && (it == m_sent.end() || std::abs(v - it->second) > 1.0e-4f))
		{
			m_sent[id] = v;
			call("setParam", {id, v});
		}
	}
	for (const auto& id : g_choices)
	{
		auto* p = m_proc.state().getParameter(id);
		const float v = p->getValue();
		const auto it = m_sent.find(id);
		if (it == m_sent.end() || std::abs(v - it->second) > 1.0e-4f)
		{
			m_sent[id] = v;
			call("setChoice", {id, juce::roundToInt(p->convertFrom0to1(v))});
		}
	}
	for (const auto& id : g_toggles)
	{
		const float v = m_proc.state().getParameter(id)->getValue();
		const auto it = m_sent.find(id);
		if (it == m_sent.end() || std::abs(v - it->second) > 1.0e-4f)
		{
			m_sent[id] = v;
			call("setToggle", {id, v > 0.5f});
		}
	}

	// the delay time, the quarter note and whether tap tempo sets them, and the tap count
	const auto tempo = juce::String(m_proc.quarterMs(), 1) + "|" + juce::String(m_proc.delayMs(), 1) + "|"
		+ (m_proc.tapped() ? "1" : "0") + "|" + juce::String(m_proc.tapCount());
	if (tempo != m_sentTempo)
	{
		m_sentTempo = tempo;
		call("setTempo", {m_proc.quarterMs(), m_proc.delayMs(), m_proc.tapped(), static_cast<int>(m_proc.tapCount())});
	}
}
