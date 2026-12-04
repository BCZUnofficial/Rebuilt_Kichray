#pragma once

#include "UIWindow.h"
#include "UINewsLayout.h"
#include "../game_news.h"
class CUIScrollView;

class CUINewsWnd: public CUIWindow
{
	typedef CUIWindow inherited;
	enum eFlag{eNeedAdd=(1<<0),};
	Flags16			m_flags;
	CUINewsLayout m_itemLayout;
	CUIXml* m_displayedLayout;
	GAME_NEWS_VECTOR m_displayedNews;
	u32 m_registrySize;
public:
					CUINewsWnd	();
	virtual			~CUINewsWnd	();

			void	Init		();
			void	Init		(LPCSTR xml_name, LPCSTR start_from);
	void			AddNews		();
	virtual void	Show		(bool status);
	virtual void	Update		();

	CUIScrollView*	UIScrollWnd;


private:
	void			LoadNews		();
	void			AddNewsItem	(CUIXml& layout, GAME_NEWS_DATA& news_data);
};
