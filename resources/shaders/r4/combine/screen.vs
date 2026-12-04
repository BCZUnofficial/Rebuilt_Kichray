#include "common.hlsli"
v2p VS(Vertex I) {
 v2p O;
 // Literal source quad data. Only the D3D9 -> D3D11 pixel-center transport.
 O.hpos=float4((I.p.x+.5)*raster.x-1,1-(I.p.y+.5)*raster.y,I.p.z,1);
 O.tc0=I.tc0; O.tc1=I.tc1; O.tc2=I.tc2; O.tc3=I.tc3;
 O.tc4=I.tc4; O.tc5=I.tc5; O.tc6=I.tc6; O.tc7=I.tc7;
 if(raster.w==0) {
   O.hpos=float4(I.p.x+raster.x*.5,-I.p.y-raster.y*.5,0,1);
   O.tc0=float4(I.p.zw,0,0);
 }
#ifdef USE_VTF
 if(raster.z!=0) O.tc0.zw=s_tonemap.SampleLevel(point_clamp,float2(.5,.5),.5).xx;
#endif
 return O;
}
