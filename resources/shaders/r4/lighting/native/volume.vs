#include "native/lighting_prelude.hlsli"
#define main SourceVS
#ifdef NATIVE_MASK
#include "accum_mask.vs"
#else
#include "accum_volume.vs"
#endif
#undef main
NativeLightInterpolants main(float3 position:POSITION){NativeLightInterpolants o=(NativeLightInterpolants)0;
#ifdef NATIVE_MASK
o.position=SourceVS(float4(position,1));
#else
v2p v=SourceVS(float4(position,1));o.position=v.hpos;o.tc=v.tc;
#ifdef USE_SJITTER
o.jitter=v.tcJ;
#endif
#endif
o.position.xy+=o.position.w*native_raster.xy;return o;}
