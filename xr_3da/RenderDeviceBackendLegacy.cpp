#include "stdafx.h"
#include "WorldSpriteRenderLegacy.h"
#include "IRenderDeviceBackend.h"
#include "ResourceManager.h"
#include "render.h"
#include "FontRenderLegacy.h"
#include "LoadingRenderLegacy.h"
#include "UIRenderLegacy.h"
#include "EnvironmentRenderLegacy.h"
#include "EnvironmentEffectsRenderLegacy.h"

namespace
{
// Forward existing SoC R1/R2 operations without changing resource ownership.
class LegacyRenderDeviceBackend : public IRenderDeviceBackend
{
public:
    virtual void Initialize(LPCSTR lpCmdLine)
    {
	if (strstr(lpCmdLine,"-gpu_sw")!=NULL)		HW.Caps.bForceGPU_SW		= TRUE;
	else										HW.Caps.bForceGPU_SW		= FALSE;
	if (strstr(lpCmdLine,"-gpu_nopure")!=NULL)	HW.Caps.bForceGPU_NonPure	= TRUE;
	else										HW.Caps.bForceGPU_NonPure	= FALSE;
	if (strstr(lpCmdLine,"-gpu_ref")!=NULL)		HW.Caps.bForceGPU_REF		= TRUE;
	else										HW.Caps.bForceGPU_REF		= FALSE;
    }

    virtual void CreateHardware(HWND window, u32& width, u32& height)
    {
        HW.CreateDevice(window);
        width = HW.DevPP.BackBufferWidth;
        height = HW.DevPP.BackBufferHeight;
    }

    virtual void ResetHardware(HWND window, u32& width, u32& height)
    {
        HW.Reset(window);
        width = HW.DevPP.BackBufferWidth;
        height = HW.DevPP.BackBufferHeight;
    }

    virtual void DestroyHardware()
    {
        HW.DestroyDevice();
    }

    virtual void Validate()
    {
        HW.Validate();
    }

    virtual void LogDeviceRef(LPCSTR label)
    {
#ifdef DEBUG
        _SHOW_REF(label, HW.pDevice);
#endif
    }

    virtual State GetState()
    {
        HW.Validate();
        HRESULT result = HW.pDevice->TestCooperativeLevel();
        if (FAILED(result))
        {
            if (D3DERR_DEVICELOST == result)
                return Lost;
            if (D3DERR_DEVICENOTRESET == result)
                return NeedsReset;
        }
        // Preserve the legacy path for other results: checked BeginScene follows.
        return Ready;
    }

    virtual BOOL IsReferenceDevice()
    {
        return HW.Caps.bForceGPU_REF;
    }

    virtual void SetupStates()
    {
	HW.Caps.Update			();
	for (u32 i=0; i<HW.Caps.raster.dwStages; i++)				{
		float fBias = -.5f	;
		CHK_DX(HW.pDevice->SetSamplerState	( i, D3DSAMP_MAXANISOTROPY, 4				));
		CHK_DX(HW.pDevice->SetSamplerState	( i, D3DSAMP_MIPMAPLODBIAS, *((LPDWORD) (&fBias))));
		CHK_DX(HW.pDevice->SetSamplerState	( i, D3DSAMP_MINFILTER,	D3DTEXF_LINEAR 		));
		CHK_DX(HW.pDevice->SetSamplerState	( i, D3DSAMP_MAGFILTER,	D3DTEXF_LINEAR 		));
		CHK_DX(HW.pDevice->SetSamplerState	( i, D3DSAMP_MIPFILTER,	D3DTEXF_LINEAR		));
	}
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_DITHERENABLE,		TRUE				));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_COLORVERTEX,		TRUE				));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_ZENABLE,			TRUE				));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_SHADEMODE,			D3DSHADE_GOURAUD	));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_CULLMODE,			D3DCULL_CCW			));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_ALPHAFUNC,			D3DCMP_GREATER		));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_LOCALVIEWER,		TRUE				));

	CHK_DX(HW.pDevice->SetRenderState( D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_MATERIAL	));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_SPECULARMATERIALSOURCE,D3DMCS_MATERIAL	));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_AMBIENTMATERIALSOURCE, D3DMCS_MATERIAL	));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_EMISSIVEMATERIALSOURCE,D3DMCS_COLOR1	));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_MULTISAMPLEANTIALIAS,	FALSE			));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_NORMALIZENORMALS,		TRUE			));

	if (psDeviceFlags.test(rsWireframe))	{ CHK_DX(HW.pDevice->SetRenderState( D3DRS_FILLMODE,			D3DFILL_WIREFRAME	)); }
	else									{ CHK_DX(HW.pDevice->SetRenderState( D3DRS_FILLMODE,			D3DFILL_SOLID		)); }

	// ******************** Fog parameters
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_FOGCOLOR,			0					));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_RANGEFOGENABLE,	FALSE				));
	if (HW.Caps.bTableFog)	{
		CHK_DX(HW.pDevice->SetRenderState( D3DRS_FOGTABLEMODE,	D3DFOG_LINEAR		));
		CHK_DX(HW.pDevice->SetRenderState( D3DRS_FOGVERTEXMODE,	D3DFOG_NONE			));
	} else {
		CHK_DX(HW.pDevice->SetRenderState( D3DRS_FOGTABLEMODE,	D3DFOG_NONE			));
		CHK_DX(HW.pDevice->SetRenderState( D3DRS_FOGVERTEXMODE,	D3DFOG_LINEAR		));
	}
    }

    virtual void CreateResources()
    {
        Device.Resources = xr_new<CResourceManager>();
    }

    virtual void DestroyResources()
    {
        xr_delete(Device.Resources);
    }

    virtual void OnDeviceCreate(LPCSTR shName)
    {
	RCache.OnDeviceCreate		();
	Device.Gamma.Update				();
	Device.Resources->OnDeviceCreate	(shName);
	::Render->create			();
	Device.Statistic->OnDeviceCreate	();

#ifndef DEDICATED_SERVER
	Device.m_WireShader.create			("editor\\wire");
	Device.m_SelectionShader.create	("editor\\selection");

	DU.OnDeviceCreate			();
#endif
    }

    virtual void DestroyDeviceHelpers()
    {
	DU.OnDeviceDestroy	();
	Device.m_WireShader.destroy		();
	Device.m_SelectionShader.destroy	();
    }

    virtual void OnDeviceDestroy(BOOL bKeepTextures)
    {
	Device.Statistic->OnDeviceDestroy	();
	::Render->destroy			();
	Device.Resources->OnDeviceDestroy	(bKeepTextures);
	RCache.OnDeviceDestroy		();
    }

    virtual void ResetBegin()
    {
        Device.Resources->reset_begin();
    }

    virtual void ResetEnd()
    {
        Device.Resources->reset_end();
    }

    virtual void UpdateGamma()
    {
        Device.Gamma.Update();
    }

    virtual void ApplyGamma(CGammaControl& gamma)
    {
        if (HW.pDevice) {
            GammaRamp G;
            gamma.GenLUT(G);
            D3DGAMMARAMP nativeRamp;
            CopyMemory(nativeRamp.red, G.red, sizeof(G.red));
            CopyMemory(nativeRamp.green, G.green, sizeof(G.green));
            CopyMemory(nativeRamp.blue, G.blue, sizeof(G.blue));
            HW.pDevice->SetGammaRamp(0,D3DSGR_NO_CALIBRATION,&nativeRamp);
        }
    }

    virtual IFontRender* CreateFontRender()
    {
        return xr_new<FontRenderLegacy>();
    }

    virtual void DestroyFontRender(IFontRender*& instance)
    {
        xr_delete(instance);
    }

    virtual ILoadingRender* CreateLoadingRender()
    {
        return xr_new<LoadingRenderLegacy>();
    }

    virtual void DestroyLoadingRender(ILoadingRender*& instance)
    {
        xr_delete(instance);
    }

    virtual void DrawConsoleBackground(u32 width, u32 height, BOOL halfScreen)
    {
        VERIFY(HW.pDevice);
        D3DRECT R = { 0,0,width,height};
        if (halfScreen) R.y2 /= 2;
        CHK_DX(HW.pDevice->Clear(1,&R,D3DCLEAR_TARGET,D3DCOLOR_XRGB(32,32,32),1,0));
    }

    virtual IUIRender& GetUIRender()
    {
        static UIRenderLegacy service;
        return service;
    }

    virtual IEnvironmentRender* CreateEnvironmentRender()
    {
        return xr_new<EnvironmentRenderLegacy>();
    }

    virtual void DestroyEnvironmentRender(IEnvironmentRender*& instance)
    {
        xr_delete(instance);
    }

    virtual IEnvDescriptorRender* CreateEnvDescriptorRender()
    {
        return xr_new<EnvDescriptorRenderLegacy>();
    }

    virtual void DestroyEnvDescriptorRender(IEnvDescriptorRender*& instance)
    {
        xr_delete(instance);
    }

    virtual IEnvDescriptorMixerRender* CreateEnvDescriptorMixerRender()
    {
        return xr_new<EnvDescriptorMixerRenderLegacy>();
    }

    virtual void DestroyEnvDescriptorMixerRender(IEnvDescriptorMixerRender*& instance)
    {
        xr_delete(instance);
    }

    virtual IRainRender* CreateRainRender()
    {
        return xr_new<RainRenderLegacy>();
    }

    virtual ILensFlareRender* CreateLensFlareRender()
    {
        return xr_new<LensFlareRenderLegacy>();
    }

    virtual IThunderboltRender* CreateThunderboltRender()
    {
        return xr_new<ThunderboltRenderLegacy>();
    }

    virtual IEffectShader* CreateEffectShader(LPCSTR shader, LPCSTR texture)
    {
        return xr_new<EffectShaderLegacy>(shader, texture);
    }

    virtual IEffectShader* CreateWorldEffectShader(LPCSTR shader,LPCSTR texture) {return CreateEffectShader(shader,texture);}
    virtual IWorldSpriteRender* CreateWorldSpriteRender() {return xr_new<WorldSpriteRenderLegacy>();}
    // Legacy shader.create already compiled all elements at the source call.
    virtual void PrepareWorldSpriteShader(const EffectShaderRef&) {}
    virtual void UploadDeferredTextures() {Device.Resources->DeferredUpload();}
    virtual void FinishLevelTextureLoading() {Device.Resources->DeferredLoad(FALSE);Device.Resources->DeferredUpload();}
    virtual void StoreNecessaryTextures() {Device.Resources->StoreNecessaryTextures();}

    virtual IThunderboltModel* CreateThunderboltModel(IReader* reader)
    {
        return xr_new<ThunderboltModelLegacy>(reader);
    }

    virtual void DestroyNecessaryTextures()
    {
        Device.Resources->DestroyNecessaryTextures();
    }

    virtual void AddStaticWallmark(EffectShaderRef& shader, const Fvector& position,
        float size, CDB::TRI* triangle, Fvector* vertices)
    {
        R_ASSERT(shader);
        EffectShaderLegacy& legacy = static_cast<EffectShaderLegacy&>(*shader.get());
        ::Render->add_StaticWallmark(legacy.shader, position, size, triangle, vertices);
    }

    virtual void AddSkeletonWallmark(const Fmatrix* transform, CKinematics* object,
        EffectShaderRef& shader, const Fvector& start, const Fvector& direction, float size)
    {
        R_ASSERT(shader);
        EffectShaderLegacy& legacy = static_cast<EffectShaderLegacy&>(*shader.get());
        ::Render->add_SkeletonWallmark(transform, object, legacy.shader, start, direction, size);
    }

    virtual void DumpMemoryUsage() { Device.Resources->_DumpMemoryUsage(); }
    virtual void DumpResources(bool brief) { Device.Resources->Dump(brief); }
    virtual void GetMemoryUsage(u32& baseBytes, u32& baseCount, u32& lightmapBytes, u32& lightmapCount)
    {
        if (Device.Resources) Device.Resources->_GetMemoryUsage(baseBytes,baseCount,lightmapBytes,lightmapCount);
    }
    virtual const RenderBackendStatistics& GetStatistics() const { return RCache.stat; }
    virtual bool SupportsWorldRendering() const { return true; }

    virtual BOOL BeginFrame()
    {
	CHK_DX					(HW.pDevice->BeginScene());
	RCache.OnFrameBegin		();
	RCache.set_CullMode		(CULL_CW);
	RCache.set_CullMode		(CULL_CCW);
	if (HW.Caps.SceneMode)	OverdrawBegin	();
        return TRUE;
    }

    virtual void PrepareFrameEnd()
    {
        VERIFY(HW.pDevice);
        if (HW.Caps.SceneMode)
            OverdrawEnd();
    }

    virtual void EndFrameCache()
    {
        RCache.OnFrameEnd();
    }

    virtual void EndFrame()
    {
    CHK_DX				(HW.pDevice->EndScene());

	HRESULT _hr		= HW.pDevice->Present( NULL, NULL, NULL, NULL );
	if				(D3DERR_DEVICELOST==_hr)	return;			// we will handle this later
	//R_ASSERT2		(SUCCEEDED(_hr),	"Presentation failed. Driver upgrade needed?");
    }

    virtual void Clear()
    {
	CHK_DX(HW.pDevice->Clear(0,0,
		D3DCLEAR_ZBUFFER|
		(psDeviceFlags.test(rsClearBB)?D3DCLEAR_TARGET:0)|
		(HW.Caps.bStencil?D3DCLEAR_STENCIL:0),
		D3DCOLOR_XRGB(0,0,0),1,0
		));
    }

    virtual void ClearTarget()
    {
        CHK_DX(HW.pDevice->Clear(0,0,D3DCLEAR_TARGET,D3DCOLOR_XRGB(0,0,0),1,0));
    }

    virtual void OverdrawBegin()
    {
	// Turn stenciling
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_STENCILENABLE,		TRUE			));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_STENCILFUNC,		D3DCMP_ALWAYS	));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_STENCILREF,		0				));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_STENCILMASK,		0x00000000		));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_STENCILWRITEMASK,	0xffffffff		));

	// Increment the stencil buffer for each pixel drawn
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_STENCILFAIL,		D3DSTENCILOP_KEEP		));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_STENCILPASS,		D3DSTENCILOP_INCRSAT	));

	if (1==HW.Caps.SceneMode)		
	{ CHK_DX(HW.pDevice->SetRenderState( D3DRS_STENCILZFAIL,	D3DSTENCILOP_KEEP		)); }	// Overdraw
	else 
	{ CHK_DX(HW.pDevice->SetRenderState( D3DRS_STENCILZFAIL,	D3DSTENCILOP_INCRSAT	)); }	// ZB access
    }

    virtual void OverdrawEnd()
    {
	// Set up the stencil states
	CHK_DX	(HW.pDevice->SetRenderState( D3DRS_STENCILZFAIL,		D3DSTENCILOP_KEEP	));
	CHK_DX	(HW.pDevice->SetRenderState( D3DRS_STENCILFAIL,		D3DSTENCILOP_KEEP	));
	CHK_DX	(HW.pDevice->SetRenderState( D3DRS_STENCILPASS,		D3DSTENCILOP_KEEP	));
	CHK_DX	(HW.pDevice->SetRenderState( D3DRS_STENCILFUNC,		D3DCMP_EQUAL		));
	CHK_DX	(HW.pDevice->SetRenderState( D3DRS_STENCILMASK,		0xff				));

	// Set the background to black
	CHK_DX	(HW.pDevice->Clear(0,0,D3DCLEAR_TARGET,D3DCOLOR_XRGB(255,0,0),0,0));

	// Draw a rectangle wherever the count equal I
	RCache.OnFrameEnd	();
	CHK_DX	(HW.pDevice->SetFVF( FVF::F_TL ));

	// Render gradients
	for (int I=0; I<12; I++ ) 
	{
		u32	_c	= I*256/13;
		u32	c	= D3DCOLOR_XRGB(_c,_c,_c);

		FVF::TL	pv[4];
		pv[0].set(float(0),			float(Device.dwHeight),	c,0,0);			
		pv[1].set(float(0),			float(0),			c,0,0);					
		pv[2].set(float(Device.dwWidth),	float(Device.dwHeight),	c,0,0);	
		pv[3].set(float(Device.dwWidth),	float(0),			c,0,0);

		CHK_DX(HW.pDevice->SetRenderState	( D3DRS_STENCILREF,		I	));
		CHK_DX(HW.pDevice->DrawPrimitiveUP	( D3DPT_TRIANGLESTRIP,	2,	pv, sizeof(FVF::TL) ));
	}
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_STENCILENABLE,		FALSE ));
    }

    virtual void SetMatrices(const Fmatrix& view, const Fmatrix& projection)
    {
        RCache.set_xform_view(view);
        RCache.set_xform_project(projection);
    }

    virtual void SetProjection(const Fmatrix& projection)
    {
        RCache.set_xform_project(projection);
    }
};
}

ENGINE_API IRenderDeviceBackend& GetLegacyRenderDeviceBackend()
{
    static LegacyRenderDeviceBackend backend;
    return backend;
}
