
cbuffer UI : register(b0) {float2 viewport;float alpha_ref;float alpha_test;uint mode;uint program;float alpha_reference_precision;float pad;};
Texture2D source_texture : register(t0);SamplerState source_sampler : register(s0);
struct Input {float4 p:POSITION;float4 color:COLOR;float2 uv:TEXCOORD0;};
struct InputColor {float4 p:POSITION;float4 color:COLOR;};
struct Varying {float4 p:SV_Position;float4 color:COLOR;float2 uv:TEXCOORD0;};



