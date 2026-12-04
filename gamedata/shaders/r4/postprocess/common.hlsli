
cbuffer PostProcessConstants:register(b0){float4 raster;float4 c_brightness;};
Texture2D<float4> s_base0:register(t0);
Texture2D<float4> s_base1:register(t1);
Texture2D<float4> s_noise:register(t2);
SamplerState clamp_linear:register(s0);
SamplerState wrap_linear:register(s1);
struct VertexIn{float4 p:POSITION0;float4 c:COLOR0;float4 g:COLOR1;float2 t0:TEXCOORD0;float2 t1:TEXCOORD1;float2 t2:TEXCOORD2;};
struct v2p{float4 p:SV_Position;half4 color:COLOR0;half4 gray:COLOR1;half2 tc0:TEXCOORD0;half2 tc1:TEXCOORD1;half2 tc2:TEXCOORD2;};


