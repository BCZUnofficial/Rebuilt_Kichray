#include "native/world_prelude.hlsli"
cbuffer DetailConstants:register(b2){float4 detail_consts,detail_wave,dir2D;};
#define consts detail_consts
#define wave detail_wave
