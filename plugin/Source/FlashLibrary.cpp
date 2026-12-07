// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Patrick Demichiel
#include "FlashLibrary.h"

#include <cstring>

namespace FlashLibrary
{
	namespace
	{
		constexpr juce::int64 g_maxImage = 1024 * 1024;			// the chip holds 64 KB; a reader may pad
		constexpr juce::int64 g_maxZip = 32 * 1024 * 1024;
		constexpr int g_maxFiles = 5000;

		struct Seen { juce::int64 size = -1, modified = 0; bool ok = false; };
		Seen g_seen;
		juce::File g_folder;
		juce::CriticalSection g_seenLock;

		struct Found
		{
			bool added = false, already = false;
			juce::String rejected;		// why the last image-sized file was not taken

			juce::String summary() const
			{
				if (added) return "Flash image added";
				if (already) return "Flash image already installed";
				if (rejected.isNotEmpty()) return "Not a supported image: " + rejected;
				return "No flash image found";
			}
		};

		void consider(const void* _data, const size_t _size, Found& _found)
		{
			if (_found.added || _size < 10 || static_cast<juce::int64>(_size) > g_maxImage)
				return;
			const auto* p = static_cast<const uint8_t*>(_data);
			ep::Program program;
			if (const auto err = ep::parseFlash(std::vector<uint8_t>(p, p + _size), program))
			{
				_found.rejected = juce::String(*err);
				return;
			}
			if (has())
			{
				_found.already = true;
				return;
			}
			folder().createDirectory();
			if (file().replaceWithData(_data, _size))
				_found.added = true;
			const juce::ScopedLock sl(g_seenLock);
			g_seen = {};
		}

		void considerBlock(const juce::MemoryBlock& _data, Found& _found, int _depth);

		void considerZip(const juce::MemoryBlock& _data, Found& _found, const int _depth)
		{
			juce::MemoryInputStream in(_data, false);
			juce::ZipFile zip(in);
			for (int i = 0; i < zip.getNumEntries() && !_found.added; ++i)
			{
				const auto* e = zip.getEntry(i);
				if (e == nullptr || e->uncompressedSize > g_maxZip || e->filename.endsWithChar('/'))
					continue;
				std::unique_ptr<juce::InputStream> s(zip.createStreamForEntry(i));
				if (!s)
					continue;
				juce::MemoryBlock mb;
				s->readIntoMemoryBlock(mb, g_maxZip);
				considerBlock(mb, _found, _depth + 1);
			}
		}

		void considerBlock(const juce::MemoryBlock& _data, Found& _found, const int _depth)
		{
			if (_data.getSize() >= 4 && std::memcmp(_data.getData(), "PK\x03\x04", 4) == 0)
			{
				if (_depth < 3)
					considerZip(_data, _found, _depth);
				return;
			}
			consider(_data.getData(), _data.getSize(), _found);
		}

		void considerFile(const juce::File& _f, Found& _found)
		{
			const auto size = _f.getSize();
			if (!(size <= g_maxImage || (size <= g_maxZip && _f.hasFileExtension("zip"))))
				return;
			juce::MemoryBlock mb;
			if (_f.loadFileAsData(mb))
				considerBlock(mb, _found, 0);
		}
	}

	void setFolder(const juce::File& _folder)
	{
		g_folder = _folder;
		const juce::ScopedLock sl(g_seenLock);
		g_seen = {};
	}

	juce::File folder()
	{
		if (g_folder != juce::File())
			return g_folder;
		return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("EchoDock");
	}

	juce::File file()
	{
		return folder().getChildFile("flash.bin");
	}

	bool load(ep::Program& _program)
	{
		juce::MemoryBlock data;
		const auto f = file();
		if (!f.existsAsFile() || f.getSize() > g_maxImage || !f.loadFileAsData(data))
			return false;
		const auto* p = static_cast<const uint8_t*>(data.getData());
		return !ep::parseFlash(std::vector<uint8_t>(p, p + data.getSize()), _program);
	}

	bool has()
	{
		// the editors ask many times a second
		const auto f = file();
		const juce::int64 size = f.existsAsFile() ? f.getSize() : -1;
		const juce::int64 modified = size < 0 ? 0 : f.getLastModificationTime().toMilliseconds();
		const juce::ScopedLock sl(g_seenLock);
		if (size != g_seen.size || modified != g_seen.modified)
		{
			ep::Program program;
			g_seen = {size, modified, size > 0 && load(program)};
		}
		return g_seen.ok;
	}

	juce::String import(const juce::Array<juce::File>& _items)
	{
		Found found;
		int files = 0;
		for (const auto& item : _items)
		{
			if (item.isDirectory())
			{
				for (const auto& entry : juce::RangedDirectoryIterator(item, true, "*", juce::File::findFiles))
				{
					considerFile(entry.getFile(), found);
					if (++files > g_maxFiles || found.added)
						break;
				}
			}
			else
			{
				considerFile(item, found);
			}
		}
		return found.summary();
	}

	juce::String importData(const std::vector<juce::MemoryBlock>& _files)
	{
		Found found;
		for (const auto& data : _files)
			considerBlock(data, found, 0);
		return found.summary();
	}
}
