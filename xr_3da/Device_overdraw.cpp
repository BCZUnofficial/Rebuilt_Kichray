#include "stdafx.h"
#include "IRenderDeviceBackend.h"

void CRenderDevice::overdrawBegin	()
{
	GetRenderDeviceBackend().OverdrawBegin();
}

void CRenderDevice::overdrawEnd		()
{
	GetRenderDeviceBackend().OverdrawEnd();
}
