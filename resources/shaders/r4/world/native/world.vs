#include "native/input_values.hlsli"
struct NativeInput { NATIVE_INPUT_FIELDS };
NATIVE_OUTPUT_TYPE main(NativeInput input) {
 NATIVE_INPUT_TYPE v=(NATIVE_INPUT_TYPE)0;
 NATIVE_INPUT_ASSIGNMENTS
 NATIVE_OUTPUT_TYPE o=SourceVS(v);
#ifdef NATIVE_WATER_COLOR
 o.c0=saturate(o.c0); // Source VS2 COLOR output range.
#endif
#ifdef NATIVE_DEFERRED_PARTICLE
 o.base.hpos.xy+=o.base.hpos.w*native_raster.xy;
#else
 o.hpos.xy+=o.hpos.w*native_raster.xy;
#endif
 return o;
}
