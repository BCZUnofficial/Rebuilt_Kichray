#pragma once
#include <cstdio>

// The donor records duplicate class registrations in the engine log.
#ifndef KR_STATIC_SERVICES
__declspec(dllimport)
#endif
void __cdecl Msg(const char* format, ...);
using string512 = char[512];
#define xr_sprintf sprintf_s
