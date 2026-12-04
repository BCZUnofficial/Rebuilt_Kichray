#include "native/world_prelude.hlsli"
#include "native/input_values.hlsli"
struct NativeInput{NATIVE_INPUT_FIELDS};
#include "native/screen.hlsli"
NativeScreenPixel main(NativeInput input){
 NativeScreenPixel o=(NativeScreenPixel)0;float4 p=float4(0,0,0,1);o.c=1;
 NATIVE_INPUT_ASSIGNMENTS
#ifdef NATIVE_TRANSFORMED
 o.hpos=float4((p.x+.5)*native_raster.x*2-1,(p.y+.5)*native_raster.y*2+1,p.z,1)/p.w;
#else
 o.hpos=mul(m_WVP,p);o.hpos.xy+=o.hpos.w*native_raster.xy;o.fog=saturate(1-(mul(m_WV,p).z*fog_params.y+fog_params.x));
#endif
 return o;
}
