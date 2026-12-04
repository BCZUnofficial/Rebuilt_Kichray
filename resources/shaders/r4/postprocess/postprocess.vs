#include "common.hlsli"
v2p VS(VertexIn v){v2p o;o.p=float4((v.p.x+.5)*raster.x-1,1-(v.p.y+.5)*raster.y,v.p.z,1);o.color=v.c.bgra;o.gray=v.g.bgra;o.tc0=v.t0;o.tc1=v.t1;o.tc2=v.t2;return o;}
