// Tracer.h: interface for the CTracer class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(AFX_TRACER_H__AC263474_060A_489E_B84A_E879CD630A1E__INCLUDED_)
#define AFX_TRACER_H__AC263474_060A_489E_B84A_E879CD630A1E__INCLUDED_
#pragma once

#include "../IWorldSpriteRender.h"

class CBulletManager;

class CTracer
{
	friend CBulletManager;
protected:
	EffectShaderRef		sh_Tracer;
	EffectRenderOwner<IWorldSpriteRender> sh_Geom;
	xr_vector<u32>		m_aColors;			
public:
						CTracer		();
						~CTracer	();

	void				Render		(EnvironmentEffectVertex*&verts, const Fvector& pos, const Fvector& center, const Fvector& dir, float length, float width, u8 colorID);
};

#endif // !defined(AFX_TRACER_H__AC263474_060A_489E_B84A_E879CD630A1E__INCLUDED_)
