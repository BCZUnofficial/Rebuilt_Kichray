#include "native/world_prelude.hlsli"
#define native_s_nmap native_s_bump
#define sampler_s_nmap sampler_s_bump
#define native_s_distort native_s_bump
#define sampler_s_distort sampler_s_bump
#ifndef NATIVE_WATER_DISTORT
#include "native/water_cube.hlsli"
#endif
