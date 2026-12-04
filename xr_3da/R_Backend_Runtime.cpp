#include "stdafx.h"
#pragma hdrstop

#pragma warning(push)
#pragma warning(disable:4995)
#include <d3dx9.h>
#pragma warning(pop)

#include "frustum.h"

void CBackend::OnFrameEnd	()
{
#ifndef DEDICATED_SERVER
	// Shader samplers exceed the fixed-function MaxSimultaneousTextures count.
	const u32 pixel_stages = HW.Caps.raster_major>=2 ? 16 : HW.Caps.raster.dwStages;
	for (u32 stage=0; stage<pixel_stages; stage++)
		CHK_DX(HW.pDevice->SetTexture(stage,0));
	if (HW.Caps.geometry_major>=3)
		for (u32 stage=0; stage<4; stage++)
			CHK_DX(HW.pDevice->SetTexture(D3DVERTEXTEXTURESAMPLER0+stage,0));
	if (textures_vs[0]) CHK_DX(HW.pDevice->SetTexture(D3DDMAPSAMPLER,0));
	CHK_DX				(HW.pDevice->SetStreamSource	(0,0,0,0));
	CHK_DX				(HW.pDevice->SetIndices			(0));
	CHK_DX				(HW.pDevice->SetVertexShader	(0));
	CHK_DX				(HW.pDevice->SetPixelShader		(0));
	Invalidate			();
#endif
}

void CBackend::OnFrameBegin	()
{
#ifndef DEDICATED_SERVER
	PGO					(Msg("PGO:*****frame[%d]*****",Device.dwFrame));
	Memory.mem_fill		(&stat,0,sizeof(stat));
	Vertex.Flush		();
	Index.Flush			();
	set_Stencil			(FALSE);
#endif
}

void CBackend::Invalidate	()
{
	pRT[0]						= NULL;
	pRT[1]						= NULL;
	pRT[2]						= NULL;
	pRT[3]						= NULL;
	pZB							= NULL;

	decl						= NULL;
	vb							= NULL;
	ib							= NULL;
	vb_stride					= 0;

	state						= NULL;
	ps							= NULL;
	vs							= NULL;
	ctable						= NULL;

	T							= NULL;
	M							= NULL;
	C							= NULL;

	colorwrite_mask				= u32(-1);

	for (u32 ps_it =0; ps_it<16;)	textures_ps	[ps_it++]	= 0;
	for (u32 vs_it =0; vs_it< 5;)	textures_vs	[vs_it++]	= 0;
#ifdef _EDITOR
	for (u32 m_it =0; m_it< 8;)		matrices	[m_it++]	= 0;
#endif
}

void	CBackend::set_ClipPlanes	(u32 _enable, Fplane*	_planes /*=NULL */, u32 count/* =0*/)
{
	if (0==HW.Caps.geometry.dwClipPlanes)	return;
	if (!_enable)	{
		CHK_DX	(HW.pDevice->SetRenderState(D3DRS_CLIPPLANEENABLE,FALSE));
		return;
	}

	// Enable and setup planes
	VERIFY	(_planes && count);
	if		(count>HW.Caps.geometry.dwClipPlanes)	count=HW.Caps.geometry.dwClipPlanes;

	D3DXMATRIX			worldToClipMatrixIT;
	D3DXMatrixInverse	(&worldToClipMatrixIT,NULL,(D3DXMATRIX*)&Device.mFullTransform);
	D3DXMatrixTranspose	(&worldToClipMatrixIT,&worldToClipMatrixIT);
	for		(u32 it=0; it<count; it++)		{
		Fplane&		P			= _planes	[it];
		D3DXPLANE	planeWorld	(-P.n.x,-P.n.y,-P.n.z,-P.d), planeClip;
		D3DXPlaneNormalize		(&planeWorld,	&planeWorld);
		D3DXPlaneTransform		(&planeClip,	&planeWorld, &worldToClipMatrixIT);
		CHK_DX					(HW.pDevice->SetClipPlane(it,planeClip));
	}

	// Enable them
	u32		e_mask	= (1<<count)-1;
	CHK_DX	(HW.pDevice->SetRenderState(D3DRS_CLIPPLANEENABLE,e_mask));
}

#ifndef DEDICATED_SREVER
void	CBackend::set_ClipPlanes	(u32 _enable, Fmatrix*	_xform  /*=NULL */, u32 fmask/* =0xff */)
{
	if (0==HW.Caps.geometry.dwClipPlanes)	return;
	if (!_enable)	{
		CHK_DX	(HW.pDevice->SetRenderState(D3DRS_CLIPPLANEENABLE,FALSE));
		return;
	}
	VERIFY		(_xform && fmask);
	CFrustum	F;
	F.CreateFromMatrix	(*_xform,fmask);
	set_ClipPlanes		(_enable,F.planes,F.p_count);
}

void CBackend::set_Textures			(STextureList* _T)
{
	if (T == _T)	return;
	T				= _T;
	u32 used_ps	= 0;
	u32 used_vs	= 0;
	STextureList::iterator	_it		= _T->begin	();
	STextureList::iterator	_end	= _T->end	();
	for (; _it!=_end; _it++)
	{
		std::pair<u32,ref_texture>&		loader	=	*_it;
		u32			load_id		= loader.first		;
		CTexture*	load_surf	= &*loader.second	;
		if (load_id<256)		{
			// ordinary pixel surface
			used_ps |= 1u << load_id;
			if (!load_surf || textures_ps[load_id]!=load_surf)	{
				textures_ps[load_id]	= load_surf			;
#ifdef DEBUG
				stat.textures			++;
#endif
				if (load_surf)			{
					PGO					(Msg("PGO:tex%d:%s",load_id,load_surf->cName.c_str()));
					load_surf->bind		(load_id);
//					load_surf->Apply	(load_id);
				} else {
					CHK_DX(HW.pDevice->SetTexture(load_id,NULL));
				}
			}
		} else {
			// d-map or vertex	
			u32		load_id_remapped	= load_id-256;
			used_vs |= 1u << load_id_remapped;
			if (!load_surf || textures_vs[load_id_remapped]!=load_surf)	{
				textures_vs[load_id_remapped]	= load_surf			;
#ifdef DEBUG
				stat.textures	++;
#endif
				if (load_surf)	{
					PGO					(Msg("PGO:tex%d:%s",load_id,load_surf->cName.c_str()));
					load_surf->bind		(load_id);
//					load_surf->Apply	(load_id);
				} else {
					CHK_DX(HW.pDevice->SetTexture(load_id,NULL));
				}
			}
		}
	}

	// clear remaining stages (PS)
	for (u32 stage=0; stage<16; ++stage) {
		if ((used_ps & (1u << stage)) || !textures_ps[stage]) continue;
		textures_ps[stage]			= 0;
		CHK_DX							(HW.pDevice->SetTexture(stage,NULL));
	}
	// clear remaining stages (VS)
	for (u32 stage=0; stage<5; ++stage) {
		if ((used_vs & (1u << stage)) || !textures_vs[stage]) continue;
		textures_vs[stage]			= 0;
		CHK_DX							(HW.pDevice->SetTexture(stage+256,NULL));
	}
}
#else

void	CBackend::set_ClipPlanes	(u32 _enable, Fmatrix*	_xform  /*=NULL */, u32 fmask/* =0xff */) {}
void CBackend::set_Textures			(STextureList* _T) {}

#endif