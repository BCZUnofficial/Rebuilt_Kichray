#include "native/lighting_prelude.hlsli"
struct NativeScreenInput {float4 p:POSITION;float4 color:COLOR0;float2 tc:TEXCOORD0;
#ifndef NATIVE_ONE_UV
float2 jitter:TEXCOORD1;
#endif
};
NativeLightInterpolants main(NativeScreenInput i){NativeLightInterpolants o;
o.position=float4((i.p.x-native_screen.z)*native_screen.x*2-1,1-(i.p.y-native_screen.w)*native_screen.y*2,i.p.z,1);
o.position.xy+=native_raster.xy;o.tc=float4(i.tc,0,1);
#ifndef NATIVE_ONE_UV
o.jitter=float4(i.jitter,0,1);
#else
o.jitter=0;
#endif
return o;}
