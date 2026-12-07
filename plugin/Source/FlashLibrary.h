// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#pragma once
// The user's own read of the module's SPI flash, identified by the SHA-256 of its used part and kept in a private
// folder of this computer (~/.config/EchoDock on Linux), so that every instance and session finds it again.
// Nothing here downloads or ships firmware.

#include <vector>

#include <juce_core/juce_core.h>

#include "flash.h"

namespace FlashLibrary
{
	juce::File folder();
	void setFolder(const juce::File& _folder);	// tests: a folder of their own in place of the user's
	juce::File file();
	bool has();
	bool load(ep::Program& _program);

	// files, folders (searched recursively) and .zip archives: the first file that is a supported flash image is
	// copied into the library. Returns what was found, for the UI
	juce::String import(const juce::Array<juce::File>& _items);
	juce::String importData(const std::vector<juce::MemoryBlock>& _files);
}
