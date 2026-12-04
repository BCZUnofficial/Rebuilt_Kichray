#include "stdafx.h"
#include "LoadingRenderNative.h"
#include "GameFont.h"
#include "NativeRenderResourcesDX11.h"

LoadingRenderNative::LoadingRenderNative()
    : hLevelLogo(0), ll_hGeom(0), ll_hGeom2(0), sh_progress(0) {}

LoadingRenderNative::~LoadingRenderNative()
{
    // Literal reverse destruction of the original CApplication resource fields.
    NativeRenderResourcesDX11& core = NativeResourcesDX11();
    core.ReleaseMaterial(sh_progress);
    core.ReleaseGeometry(ll_hGeom2);
    core.ReleaseGeometry(ll_hGeom);
    core.ReleaseMaterial(hLevelLogo);
}

void LoadingRenderNative::LoadBegin()
{
		NativeRenderResourcesDX11& core = NativeResourcesDX11();
        NativeUIGeometryDX11* geometry = core.AcquireGeometry(UITextureQuadVertices);
        core.ReleaseGeometry(ll_hGeom);
        ll_hGeom = geometry;
		NativeMaterialDX11* progress = core.AcquireMaterial("hud\\default", "ui\\ui_load");
        core.ReleaseMaterial(sh_progress);
        sh_progress = progress;
		NativeUIGeometryDX11* strip = core.AcquireGeometry(UITextureVertices);
        core.ReleaseGeometry(ll_hGeom2);
        ll_hGeom2 = strip;
}

void LoadingRenderNative::DestroyLoadingShaders()
{
    NativeResourcesDX11().ReleaseMaterial(hLevelLogo);
    NativeResourcesDX11().ReleaseMaterial(sh_progress);
}

void LoadingRenderNative::SetLevelLogo(LPCSTR texture)
{
    NativeRenderResourcesDX11& core = NativeResourcesDX11();
    NativeMaterialDX11* logo = core.AcquireMaterial("font", texture);
    core.ReleaseMaterial(hLevelLogo);
    hLevelLogo = logo;
}

static u32 native_calc_progress_color(u32, u32, int, int);

// Preserve the original SoC loading draw/progress floating-point compilation.
#pragma optimize("g", off)
void LoadingRenderNative::Draw(CGameFont* pFontSystem, LPCSTR app_title,
    const int& load_stage, const int& max_load_stage)
{
    NativeRenderResourcesDX11& core = NativeResourcesDX11();
	if(!sh_progress){
		core.ClearTarget(0);
		return;
	}
		// Draw logo
		u32	Offset;
		u32	C						= 0xffffffff;
		u32	_w						= Device.dwWidth;
		u32	_h						= Device.dwHeight;
		UIVertex* pv					= NULL;

//progress
		float bw					= 1024.0f;
		float bh					= 768.0f;
		Fvector2					k; k.set(float(_w)/bw, float(_h)/bh);

		core.BindMaterial(*sh_progress);
		NativeTextureDX11* T = core.ActiveTexture(0);
        const NativeTextureDescDX11 texture = core.DescribeTexture(*T);
		Fvector2					tsz;
		tsz.set						((float)texture.width,(float)texture.height);
		Frect						back_text_coords;
		Frect						back_coords;
		Fvector2					back_size;

//progress background
		static float offs			= -0.5f;

		back_size.set				(1024,768);
		back_text_coords.lt.set		(0,0);back_text_coords.rb.add(back_text_coords.lt,back_size);
		back_coords.lt.set			(offs, offs); back_coords.rb.add(back_coords.lt,back_size);

		back_coords.lt.mul			(k);back_coords.rb.mul(k);

		back_text_coords.lt.x/=tsz.x; back_text_coords.lt.y/=tsz.y; back_text_coords.rb.x/=tsz.x; back_text_coords.rb.y/=tsz.y;
		pv							= (UIVertex*) core.LockVertices(4,core.GeometryStride(*ll_hGeom),Offset);
		pv->set						(back_coords.lt.x,	back_coords.rb.y,	C,back_text_coords.lt.x,	back_text_coords.rb.y);	pv++;
		pv->set						(back_coords.lt.x,	back_coords.lt.y,	C,back_text_coords.lt.x,	back_text_coords.lt.y);	pv++;
		pv->set						(back_coords.rb.x,	back_coords.rb.y,	C,back_text_coords.rb.x,	back_text_coords.rb.y);	pv++;
		pv->set						(back_coords.rb.x,	back_coords.lt.y,	C,back_text_coords.rb.x,	back_text_coords.lt.y);	pv++;
		core.UnlockVertices		(4,core.GeometryStride(*ll_hGeom));

		core.BindGeometry(*ll_hGeom);
		core.DrawIndexed				(IUIRender::TriangleList,Offset,0,4,0,2);

//progress bar
		back_size.set				(268,37);
		back_text_coords.lt.set		(0,768);back_text_coords.rb.add(back_text_coords.lt,back_size);
		back_coords.lt.set			(379 ,726);back_coords.rb.add(back_coords.lt,back_size);

		back_coords.lt.mul			(k);back_coords.rb.mul(k);

		back_text_coords.lt.x/=tsz.x; back_text_coords.lt.y/=tsz.y; back_text_coords.rb.x/=tsz.x; back_text_coords.rb.y/=tsz.y;



		u32 v_cnt					= 40;
		pv							= (UIVertex*)core.LockVertices	(2*(v_cnt+1),core.GeometryStride(*ll_hGeom2),Offset);
		UIVertex* _pv				= pv;
		float pos_delta				= back_coords.width()/v_cnt;
		float tc_delta				= back_text_coords.width()/v_cnt;
		u32 clr = C;

		for(u32 idx=0; idx<v_cnt+1; ++idx){
			clr =					native_calc_progress_color(idx,v_cnt,load_stage,max_load_stage);
			pv->set					(back_coords.lt.x+pos_delta*idx+offs,	back_coords.rb.y+offs,	0+EPS_S, 1, clr, back_text_coords.lt.x+tc_delta*idx,	back_text_coords.rb.y);	pv++;
			pv->set					(back_coords.lt.x+pos_delta*idx+offs,	back_coords.lt.y+offs,	0+EPS_S, 1, clr, back_text_coords.lt.x+tc_delta*idx,	back_text_coords.lt.y);	pv++;
		}
		VERIFY						(u32(pv-_pv)==2*(v_cnt+1));
		core.UnlockVertices		(2*(v_cnt+1),core.GeometryStride(*ll_hGeom2));

		core.BindGeometry(*ll_hGeom2);
		core.DrawTriangleStrip(Offset, 2*v_cnt);


		// Draw title
		VERIFY						(pFontSystem);
		pFontSystem->Clear			();
		pFontSystem->SetColor		(color_rgba(157,140,120,255));
		pFontSystem->SetAligment	(CGameFont::alCenter);
		pFontSystem->OutI			(0.f,0.815f,app_title);
		pFontSystem->OnRender		();


//draw level-specific screenshot
		if(hLevelLogo){
			Frect						r;
			r.lt.set					(257,369);
			r.lt.x						+= offs;
			r.lt.y						+= offs;
			r.rb.add					(r.lt,Fvector2().set(512,256));
			r.lt.mul					(k);						
			r.rb.mul					(k);						
			pv							= (UIVertex*) core.LockVertices(4,core.GeometryStride(*ll_hGeom),Offset);
			pv->set						(r.lt.x,				r.rb.y,		C, 0, 1);	pv++;
			pv->set						(r.lt.x,				r.lt.y,		C, 0, 0);	pv++;
			pv->set						(r.rb.x,				r.rb.y,		C, 1, 1);	pv++;
			pv->set						(r.rb.x,				r.lt.y,		C, 1, 0);	pv++;
			core.UnlockVertices		(4,core.GeometryStride(*ll_hGeom));

			core.BindMaterial(*hLevelLogo);
			core.BindGeometry(*ll_hGeom);
			core.DrawIndexed				(IUIRender::TriangleList,Offset,0,4,0,2);
		}

}

static u32 native_calc_progress_color(u32 idx, u32 total, int stage, int max_stage)
{
	if(idx>(total/2)) 
		idx	= total-idx;


	float kk			= (float(stage+1)/float(max_stage))*(total/2.0f);
	float f				= 1/(exp((float(idx)-kk)*0.5f)+1.0f);

	return color_argb_f		(f,1.0f,1.0f,1.0f);
}
