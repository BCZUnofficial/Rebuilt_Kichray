// xrCPU_Pipe.cpp : Defines the entry point for the DLL application.
//

#include "stdafx.h"
#pragma hdrstop

#ifndef _M_X64
#pragma comment(lib,"xr_3DA")
#endif

#ifndef KR_STATIC_CPU
BOOL APIENTRY DllMain( HANDLE hModule, 
                       DWORD  ul_reason_for_call, 
                       LPVOID lpReserved
					 )
{
    return TRUE;
}
#endif

extern xrSkin1W			xrSkin1W_x86;
extern xrSkin1W			xrSkin1W_3DNow;
// extern xrSkin1W		xrSkin1W_SSE;
extern xrSkin2W			xrSkin2W_x86;
extern xrSkin2W			xrSkin2W_SSE;
extern xrSkin2W			xrSkin2W_3DNow;
//extern xrBoneLerp		xrBoneLerp_x86;
//extern xrBoneLerp		xrBoneLerp_3DNow;
extern xrM44_Mul		xrM44_Mul_x86;
extern xrM44_Mul		xrM44_Mul_3DNow;
extern xrM44_Mul		xrM44_Mul_SSE;
extern xrTransfer		xrTransfer_x86;
extern xrMemCopy_8b		xrMemCopy_MMXSSE3DNow;
extern xrMemCopy_8b		xrMemCopy_x86;
#ifdef _M_X64
static void __stdcall fill32(void* dest, u32 count, u32 value)
{
    std::fill_n(static_cast<u32*>(dest), count, value);
}
#else
extern xrMemFill_32b	xrMemFill32_MMX;
#endif


extern "C" {
#ifndef KR_STATIC_CPU
	__declspec(dllexport)
#endif
	void __cdecl xrBind_PSGP(xrDispatchTable* T, u32 dwFeatures)
	{
		// analyze features
		// DWORD dwFeatures = CPU::ID.feature & CPU::ID.os_support;

		#ifndef _M_X64
		if(strstr(strlwr(GetCommandLine()),"-x86"))	dwFeatures &= ~(_CPU_FEATURE_SSE+_CPU_FEATURE_3DNOW);

		#endif
		// generic
		T->skin1W	= xrSkin1W_x86;
		T->skin2W	= xrSkin2W_x86;
		// T->blerp	= xrBoneLerp_x86;
		T->m44_mul	= xrM44_Mul_x86;
		T->transfer = xrTransfer_x86;
		T->memCopy	= xrMemCopy_x86;
		T->memFill	= NULL;
		#ifdef _M_X64
		T->memFill32 = fill32;
#else
		T->memFill32= xrMemFill32_MMX;
		
		// SSE
		if (dwFeatures & _CPU_FEATURE_SSE) {
			T->memCopy	= xrMemCopy_MMXSSE3DNow;
			//T->skin2W	= xrSkin2W_SSE;
		}
 
		// 3dnow!
		if (dwFeatures & _CPU_FEATURE_3DNOW) {
 			//T->skin1W	= xrSkin1W_3DNow;
			// T->blerp	= xrBoneLerp_3DNow;
			T->memCopy	= xrMemCopy_MMXSSE3DNow;
			//T->skin2W	= xrSkin2W_3DNow;
		}
#endif
	}
};
