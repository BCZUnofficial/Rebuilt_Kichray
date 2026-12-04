#pragma once

#include "xrUIXmlParser.h"
#include "../ui_base.h"

// UI XML can include aspect-specific files even when the root file has no wide variant.
class CUINewsLayout
{
public:
	explicit CUINewsLayout(LPCSTR filename) : m_filename(filename) {}

	CUIXml& Get()
	{
		CUIXml& xml = m_documents[ui_core::is_16_9_mode() ? 1 : 0];
		if (!xml.GetRoot())
		{
			const bool loaded = xml.Init(CONFIG_PATH, UI_PATH, m_filename);
			R_ASSERT3(loaded, "xml file not found", m_filename);
		}
		xml.SetLocalRoot(NULL);
		return xml;
	}

private:
	LPCSTR m_filename;
	CUIXml m_documents[2];
};
