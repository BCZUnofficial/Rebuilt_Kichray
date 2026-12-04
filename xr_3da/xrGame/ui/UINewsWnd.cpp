#include "stdafx.h"

#include "UINewsWnd.h"
#include "xrUIXmlParser.h"
#include "UIXmlInit.h"
#include "../UI.h"
#include "../HUDManager.h"
#include "../level.h"
#include "../game_news.h"
#include "../actor.h"
#include "../alife_registry_wrappers.h"
#include "UIInventoryUtilities.h"
#include "UINewsItemWnd.h"
#include "UIScrollView.h"

#define				NEWS_XML			"news.xml"

#define NEWS_TO_SHOW 50

CUINewsWnd::CUINewsWnd() : m_itemLayout(NEWS_XML), m_displayedLayout(NULL), m_registrySize(0)
{
	m_flags.zero();
}

CUINewsWnd::~CUINewsWnd()
{}

void CUINewsWnd::Init(LPCSTR xml_name, LPCSTR start_from)
{
	string512 pth;

	CUIXml customLayout;
	CUIXml& uiXml = xr_strcmp(xml_name, NEWS_XML) == 0 ? m_itemLayout.Get() : customLayout;
	if (&uiXml == &customLayout)
	{
		const bool loaded = uiXml.Init(CONFIG_PATH, UI_PATH, xml_name);
		R_ASSERT3(loaded, "xml file not found", xml_name);
	}
	CUIXmlInit xml_init;

	strconcat					(sizeof(pth),pth,start_from,"list");
	xml_init.InitWindow			(uiXml, pth, 0, this);
	UIScrollWnd					= xr_new<CUIScrollView>();UIScrollWnd->SetAutoDelete(true);
	AttachChild					(UIScrollWnd);
	xml_init.InitScrollView		(uiXml, pth, 0, UIScrollWnd);
}

void CUINewsWnd::Init()
{
	Init				(NEWS_XML,"");
}

static bool SameNewsRow(const GAME_NEWS_DATA& a, const GAME_NEWS_DATA& b)
{
	return a.m_type == b.m_type && a.receive_time == b.receive_time &&
		a.news_text == b.news_text && a.texture_name == b.texture_name &&
		a.tex_rect.x1 == b.tex_rect.x1 && a.tex_rect.y1 == b.tex_rect.y1 &&
		a.tex_rect.x2 == b.tex_rect.x2 && a.tex_rect.y2 == b.tex_rect.y2;
}

void CUINewsWnd::LoadNews()
{
	m_flags.set(eNeedAdd, FALSE);
	if (!Actor())
	{
		UIScrollWnd->Clear();
		m_displayedNews.clear();
		m_registrySize = 0;
		m_displayedLayout = NULL;
		return;
	}

	GAME_NEWS_VECTOR& news = Actor()->game_news_registry->registry().objects();
	CUIXml& layout = m_itemLayout.Get();
	const u32 total = news.size();
	const u32 visible = _min(total, u32(NEWS_TO_SHOW));
	u32 keep = 0;
	if (m_displayedLayout == &layout && total >= m_registrySize)
	{
		// Entries may also be restored from a save or appended by the talk window.
		keep = visible - _min(visible, total - m_registrySize);
		if (keep > m_displayedNews.size() || !std::equal(m_displayedNews.end() - keep,
			m_displayedNews.end(), news.end() - visible, SameNewsRow))
			keep = 0;
	}

	// The registry is chronological; scroll children are newest first.
	while (UIScrollWnd->GetSize() > keep)
		UIScrollWnd->RemoveWindow(UIScrollWnd->GetItem(UIScrollWnd->GetSize() - 1));
	auto firstNew = news.end() - (visible - keep);
	for (auto it = firstNew; it != news.end(); ++it)
		AddNewsItem(layout, *it);

	m_displayedNews.erase(m_displayedNews.begin(), m_displayedNews.end() - keep);
	m_displayedNews.insert(m_displayedNews.end(), firstNew, news.end());
	m_registrySize = total;
	m_displayedLayout = &layout;
	UIScrollWnd->ScrollToBegin();
}

void CUINewsWnd::Update()
{
	inherited::Update		();	
	if(m_flags.test(eNeedAdd))
		LoadNews			();
}

void CUINewsWnd::AddNews()
{
	m_flags.set(eNeedAdd,TRUE);
}

void CUINewsWnd::AddNewsItem(CUIXml& layout, GAME_NEWS_DATA& news_data)
{
	VERIFY(news_data.m_type == GAME_NEWS_DATA::eNews || news_data.m_type == GAME_NEWS_DATA::eTalk);
	CUINewsItemWnd* item = xr_new<CUINewsItemWnd>();
	item->Init(layout, news_data.m_type == GAME_NEWS_DATA::eTalk ? "talk_item" : "news_item");
	item->Setup(news_data);
	UIScrollWnd->PrependWindow(item, true);
}

void CUINewsWnd::Show(bool status)
{
	if (status)
		LoadNews();
	else
		InventoryUtilities::SendInfoToActor("ui_pda_news_hide");
	inherited::Show(status);

}