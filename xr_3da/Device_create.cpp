#include "stdafx.h"

#include "IRenderDeviceBackend.h"

void CRenderDevice::_SetupStates	()
{
	// General Render States
	mView.identity			();
	mProject.identity		();
	mFullTransform.identity	();
	vCameraPosition.set		(0,0,0);
	vCameraDirection.set	(0,0,1);
	vCameraTop.set			(0,1,0);
	vCameraRight.set		(1,0,0);

	GetRenderDeviceBackend().SetupStates();
}

void CRenderDevice::_Create	(LPCSTR shName)
{
	Memory.mem_compact			();

	// after creation
	b_is_Ready					= TRUE;
	_SetupStates				();

	// Signal everyone - device created
	GetRenderDeviceBackend().OnDeviceCreate(shName);

	dwFrame						= 0;
}


void CRenderDevice::Create	() 
{
	if (b_is_Ready)		return;		// prevent double call
	Statistic			= xr_new<CStats>();
	Log					("Starting RENDER device...");

#ifdef _EDITOR
	psCurrentVidMode[0]	= dwWidth;
	psCurrentVidMode[1] = dwHeight;
#endif

	GetRenderDeviceBackend().CreateHardware(m_hWnd, dwWidth, dwHeight);
	fWidth_2			= float(dwWidth/2)			;
	fHeight_2			= float(dwHeight/2)			;
	fFOV				= 90.f;
	fASPECT				= 1.f;

	string_path			fname; 
	FS.update_path		(fname,"$game_data$","shaders.xr");

	//////////////////////////////////////////////////////////////////////////
	GetRenderDeviceBackend().CreateResources();
	_Create				(fname);

	PreCache			(0);
}
