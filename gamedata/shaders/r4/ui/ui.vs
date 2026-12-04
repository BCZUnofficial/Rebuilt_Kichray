#include "common.hlsli"
Varying VS(Input i) {
    Varying o;float w=1.0/i.p.w;
    o.p=float4(((i.p.x+.5)*2/viewport.x-1)*w,(1-(i.p.y+.5)*2/viewport.y)*w,i.p.z*w,w);
    o.color=i.color.bgra;o.uv=i.uv;return o;
}
