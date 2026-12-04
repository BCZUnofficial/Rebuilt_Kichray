#include "common.hlsli"
Varying VS(Input v) { Varying o; float2 pixel=v.p.xy+0.5;o.p=float4(pixel.x*screen.x-1,1-pixel.y*screen.y,v.p.z,1);o.tc=v.tc;return o;}
