////////////////////////////////////////////////////////////////////////////
//	Module 		: xrGame.cpp
//	Created 	: 07.01.2001
//  Modified 	: 27.05.2004
//	Author		: Aleksandr Maksimchuk and Oles' Shyshkovtsov
//	Description : Defines the entry point for the DLL application.
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "object_factory.h"
#include "ui/xrUIXmlParser.h"
#include "xr_level_controller.h"
#include "profiler.h"

#pragma comment(lib,"ode.lib")
#ifndef KR_STATIC_GAME
#pragma comment(lib,"xr_3da.lib")
#endif

#if defined(NDEBUG) && !defined(KR_STATIC_GAME)
namespace std {
	void _terminate()
	{
		abort();
	}
}
#endif // #ifdef NDEBUG

extern "C" {
	DLL_API DLL_Pure*	__cdecl xrFactory_Create		(CLASS_ID clsid)
	{
		DLL_Pure			*object = object_factory().client_object(clsid);
#ifdef DEBUG
		if (!object)
			return			(0);
#endif
		object->CLS_ID		= clsid;
		return				(object);
	}

	DLL_API void		__cdecl	xrFactory_Destroy		(DLL_Pure* O)
	{
		xr_delete			(O);
	}
};

extern void CCC_RegisterCommands();

static void RegisterGameCommands()
{
    CCC_RegisterCommands();
    CCC_RegisterInput();
#ifdef DEBUG
    g_profiler = xr_new<CProfiler>();
#endif
}

#ifdef KR_STATIC_GAME
extern void ClearGameWindowPool();
extern shared_str g_active_task_id;
extern float g_fTimeFactor;

extern "C" void __cdecl xrGameAttach()
{
    g_active_task_id = "";
    g_fTimeFactor = pSettings->r_float("alife", "time_factor");
    RegisterGameCommands();
}

extern "C" void __cdecl xrGameDetach()
{
    // GamePersistent has already released gameplay, Lua and UI owners.
    g_active_task_id = shared_str();
    ClearGameWindowPool();
}
#else
BOOL APIENTRY DllMain(HANDLE, u32 reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
        RegisterGameCommands();
    return TRUE;
}
#endif
