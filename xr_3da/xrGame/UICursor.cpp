#include "stdafx.h"
#include "uicursor.h"

#include "../CustomHUD.h"
#include "UI.h"
#include "HUDManager.h"
#include "ui/UIStatic.h"


#define C_DEFAULT	D3DCOLOR_XRGB(0xff,0xff,0xff)

CUICursor::CUICursor()
{    
	bVisible				= false;
	bPositionInitialized	= false;
	vPos.set				(0.f,0.f);
	vPrevPos				= vPos;
	InitInternal			();
	Device.seqRender.Add	(this,2);
}
//--------------------------------------------------------------------
CUICursor::~CUICursor	()
{
	xr_delete				(m_static);
	Device.seqRender.Remove	(this);
}

void CUICursor::InitInternal()
{
	m_static					= xr_new<CUIStatic>();
	m_static->InitTextureEx		("ui\\ui_ani_cursor", "hud\\cursor");
	Frect						rect;
	rect.set					(0.0f,0.0f,40.0f,40.0f);
	m_static->SetOriginalRect	(rect);
	Fvector2					sz;
	sz.set						(rect.rb);
	if(UI()->is_16_9_mode())
		sz.x					/= 1.2f;

	m_static->SetWndSize		(sz);
	m_static->SetStretchTexture	(true);
}

//--------------------------------------------------------------------
u32 last_render_frame = 0;
void CUICursor::OnRender	()
{
	if( !IsVisible() ) return;
#ifdef DEBUG
	VERIFY(last_render_frame != Device.dwFrame);
	last_render_frame = Device.dwFrame;

	if(bDebug)
	{
	CGameFont* F		= UI()->Font()->pFontDI;
	F->SetAligment		(CGameFont::alCenter);
	F->SetHeightI		(0.02f);
	F->OutSetI			(0.f,-0.9f);
	F->SetColor			(0xffffffff);
	Fvector2			pt = GetCursorPosition();
	F->OutNext			("%f-%f",pt.x, pt.y);
	}
#endif

	m_static->SetWndPos	(vPos);
	m_static->Update	();
	m_static->Draw		();
}

Fvector2 CUICursor::GetCursorPosition()
{
	return  vPos;
}

Fvector2 CUICursor::GetCursorPositionDelta()
{
	Fvector2 res_delta;

	res_delta.x = vPos.x - vPrevPos.x;
	res_delta.y = vPos.y - vPrevPos.y;
	return res_delta;
}

void CUICursor::Show()
{
	if (bVisible)
		return;

	bVisible = true;
	// Gameplay moves the OS cursor while the last UI position stays unchanged.
	if (bPositionInitialized)
		SetUICursorPosition(vPos);
	else
		UpdateCursorPosition();
	vPrevPos = vPos;
}

void CUICursor::UpdateCursorPosition()
{
	if (!bVisible)
		return;

	POINT		p;
	BOOL r		= GetCursorPos(&p);
	R_ASSERT	(r);
	r = ScreenToClient(Device.m_hWnd, &p);
	R_ASSERT	(r);

	vPrevPos = vPos;

	vPos.x			= (float)p.x * (UI_BASE_WIDTH/(float)Device.dwWidth);
	vPos.y			= (float)p.y * (UI_BASE_HEIGHT/(float)Device.dwHeight);
	clamp			(vPos.x, 0.f, UI_BASE_WIDTH);
	clamp			(vPos.y, 0.f, UI_BASE_HEIGHT);
	bPositionInitialized = true;
}

void CUICursor::SetUICursorPosition(Fvector2 pos)
{
	vPos		= pos;
	vPrevPos	= vPos;
	bPositionInitialized = true;
	POINT		p;
	// Round to the nearest pixel so repeated hide/show cycles cannot drift.
	p.x			= iFloor(vPos.x / (UI_BASE_WIDTH/(float)Device.dwWidth) + 0.5f);
	p.y			= iFloor(vPos.y / (UI_BASE_HEIGHT/(float)Device.dwHeight) + 0.5f);
	BOOL r		= ClientToScreen(Device.m_hWnd, &p);
	R_ASSERT	(r);
	SetCursorPos(p.x, p.y);
}
