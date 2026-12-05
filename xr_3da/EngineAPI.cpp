// EngineAPI.cpp: implementation of the CEngineAPI class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "EngineAPI.h"
#include "xrXRC.h"
#include "RenderBackendSelection.h"
#include "NativeRenderStartup.h"
#include "NativeRenderModule.h"

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

#ifdef KR_STATIC_GAME
extern "C" {
    Factory_Create xrFactory_Create;
    Factory_Destroy xrFactory_Destroy;
    IRender_Light* __cdecl xrViewEntityTorch();
    void __cdecl xrGameAttach();
    void __cdecl xrGameDetach();
}
#endif

namespace
{
    using ViewTorchQuery = IRender_Light* (__cdecl*)();
    ViewTorchQuery view_torch_query = nullptr;
}

IRender_Light* ViewEntityTorchLight()
{
    return view_torch_query ? view_torch_query() : nullptr;
}

void __cdecl dummy		(void)	{
};
CEngineAPI::CEngineAPI	()
{
	hGame			= 0;
	hRender			= 0;
	hTuner			= 0;
	pCreate			= 0;
	pDestroy		= 0;
	tune_pause		= dummy	;
	tune_resume		= dummy	;
}

CEngineAPI::~CEngineAPI()
{
}
extern u32 renderer_value; //con cmd
extern bool renderer_r2_fallback;
extern ENGINE_API BOOL r2_sun_static;

void CEngineAPI::Initialize(void)
{
	renderer_r2_fallback = false;
	//////////////////////////////////////////////////////////////////////////
	// render
#ifdef KR_STATIC_GAME
    R_ASSERT2(IsNativeDX11Backend(), "The linked game requires the R4 backend.");
#else
	if (IsNativeDX11Backend())
#endif
	{
		InitializeNativeRenderInterface();
		NativeRenderInitializeConsole();
	}
#ifndef KR_STATIC_GAME
	else
	{
	LPCSTR			r1_name	= "xrRender_R1.dll";
	LPCSTR			r2_name	= "xrRender_R2.dll";

#ifndef DEDICATED_SERVER
	if (psDeviceFlags.test(rsR2) )	{
		// try to initialize R2
		Log				("Loading DLL:",	r2_name);
		hRender			= LoadLibrary		(r2_name);
		if (0==hRender)	{
			// try to load R1
			renderer_r2_fallback = true;
			Msg			("...Failed - incompatible hardware.");
		}
	}
#endif

	if (0==hRender)		{
		// try to load R1
		psDeviceFlags.set	(rsR2,FALSE);
		renderer_value		= 0; //con cmd
		SetActiveRendererFallbackToR1();
		r2_sun_static		= TRUE;

		Log				("Loading DLL:",	r1_name);
		hRender			= LoadLibrary		(r1_name);
		if (0==hRender)	R_CHK				(GetLastError());
		R_ASSERT		(hRender);
	}

	}
#endif
	// game	
	{
#ifdef KR_STATIC_GAME
        xrGameAttach();
        pCreate = xrFactory_Create;
        pDestroy = xrFactory_Destroy;
        view_torch_query = xrViewEntityTorch;
        Msg("* Game factory bound: linked xrGame");
#else
		LPCSTR			g_name	= "xrGame.dll";
		Log				("Loading DLL:",g_name);
		hGame			= LoadLibrary	(g_name);
		if (0==hGame)	R_CHK			(GetLastError());
		R_ASSERT2		(hGame,"Game DLL raised exception during loading or there is no game DLL at all");
		pCreate			= (Factory_Create*)		GetProcAddress(hGame,"xrFactory_Create"		);	R_ASSERT(pCreate);
		pDestroy		= (Factory_Destroy*)	GetProcAddress(hGame,"xrFactory_Destroy"	);	R_ASSERT(pDestroy);
        view_torch_query = reinterpret_cast<ViewTorchQuery>(GetProcAddress(hGame,"xrViewEntityTorch"));
#endif
	}

	//////////////////////////////////////////////////////////////////////////
	// vTune
	tune_enabled		= FALSE;
	if (strstr(Core.Params,"-tune"))	{
		LPCSTR			g_name	= "vTuneAPI.dll";
		Log				("Loading DLL:",g_name);
		hTuner			= LoadLibrary	(g_name);
		if (0==hTuner)	R_CHK			(GetLastError());
		R_ASSERT2		(hTuner,"Intel vTune is not installed");
		tune_enabled	= TRUE;
		tune_pause		= (VTPause*)	GetProcAddress(hTuner,"VTPause"		);	R_ASSERT(tune_pause);
		tune_resume		= (VTResume*)	GetProcAddress(hTuner,"VTResume"	);	R_ASSERT(tune_resume);
	}
}

void CEngineAPI::Destroy	(void)
{
    view_torch_query = nullptr;
#ifdef KR_STATIC_GAME
    if (pCreate) xrGameDetach();
#else
	if (hGame)				{ FreeLibrary(hGame);	hGame	= 0; }
#endif
	if (hRender)			{ FreeLibrary(hRender); hRender = 0; }
	if (IsNativeDX11Backend()) DestroyNativeRenderInterface();
	pCreate					= 0;
	pDestroy				= 0;
	Engine.Event._destroy	();
	XRC.r_clear_compact		();
	if (IsNativeDX11Backend()) UnloadNativeRenderModule();
	renderer_r2_fallback = false;
}
