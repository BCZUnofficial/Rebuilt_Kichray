#include "stdafx.h"
#include "FrameTaskBarrier.h"

#include "IRenderDeviceBackend.h"
#include "IGame_Persistent.h"

void CRenderDevice::_Destroy	(BOOL bKeepTextures)
{
	GetRenderDeviceBackend().DestroyDeviceHelpers();

	// before destroy
	b_is_Ready					= FALSE;
	GetRenderDeviceBackend().OnDeviceDestroy(bKeepTextures);

	Memory.mem_compact			();
}

void CRenderDevice::Destroy	(void) {
	if (!b_is_Ready)			return;

    WaitForFrameTasks();
	Log("Destroying Direct3D...");

	ShowCursor	(TRUE);
	GetRenderDeviceBackend().Validate();

	_Destroy					(FALSE);

	GetRenderDeviceBackend().DestroyResources();

	// real destroy
	GetRenderDeviceBackend().DestroyHardware();

	seqRender.R.clear			();
	seqAppActivate.R.clear		();
	seqAppDeactivate.R.clear	();
	seqAppStart.R.clear			();
	seqAppEnd.R.clear			();
	seqFrame. R.clear			();
	seqFrameMT.R.clear			();
	seqDeviceReset.R.clear		();
	seqParallel.clear			();

	xr_delete					(Statistic);
}

#include "IGame_Level.h"
#include "CustomHUD.h"
extern BOOL bNeed_re_create_env;
void CRenderDevice::Reset		(bool precache)
{
    WaitForFrameTasks();
#ifdef DEBUG
	GetRenderDeviceBackend().LogDeviceRef("*ref -CRenderDevice::ResetTotal: DeviceREF:");
#endif // DEBUG
	bool b_16_before	= (float)dwWidth/(float)dwHeight > (1024.0f/768.0f+0.01f);

	ShowCursor				(TRUE);
	u32 tm_start			= TimerAsync();
	if (g_pGamePersistent){

//.		g_pGamePersistent->Environment().OnDeviceDestroy();
	}

	GetRenderDeviceBackend().ResetBegin();
	Memory.mem_compact		();
	GetRenderDeviceBackend().ResetHardware(m_hWnd, dwWidth, dwHeight);
	fWidth_2				= float(dwWidth/2);
	fHeight_2				= float(dwHeight/2);
	GetRenderDeviceBackend().ResetEnd();

	if (g_pGamePersistent)
	{
//.		g_pGamePersistent->Environment().OnDeviceCreate();
		bNeed_re_create_env = TRUE;
	}
	_SetupStates			();
	if (precache)
		PreCache			(20);
	u32 tm_end				= TimerAsync();
	Msg						("*** RESET [%d ms]",tm_end-tm_start);

#ifndef DEDICATED_SERVER
	ShowCursor	(FALSE);
#endif
		
	seqDeviceReset.Process(rp_DeviceReset);

	bool b_16_after	= (float)dwWidth/(float)dwHeight > (1024.0f/768.0f+0.01f);
	if(b_16_after!=b_16_before && g_pGameLevel && g_pGameLevel->pHUD) 
		g_pGameLevel->pHUD->OnScreenRatioChanged();

#ifdef DEBUG
	GetRenderDeviceBackend().LogDeviceRef("*ref +CRenderDevice::ResetTotal: DeviceREF:");
#endif // DEBUG
}
