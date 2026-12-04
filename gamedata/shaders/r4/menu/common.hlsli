cbuffer Screen : register(b0) { float4 screen; };
struct Input { float4 p:POSITION; float4 c:COLOR; float2 tc:TEXCOORD0; };
struct Varying { float4 p:SV_Position; float2 tc:TEXCOORD0; };

Texture2D base_image:register(t0);Texture2D distort_image:register(t1);SamplerState linear_clamp:register(s0);

