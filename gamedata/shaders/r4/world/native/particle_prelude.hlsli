#include "native/world_prelude.hlsli"
// Fixed 16-slot ABI: these particle programs do not use bump/environment slots.
#define native_s_distort native_s_bump
#define sampler_s_distort sampler_s_bump
#define native_s_another native_s_bump
#define sampler_s_another sampler_s_bump
