// Exact unpacking of the source vertex declarations. Only the declaration
// fields and their assignments are selected by the CPU input-layout adapter.
#define NATIVE_COLOR(v) v.bgra
#define NATIVE_UDEC3(v) float4(v&1023, (v>>10)&1023, (v>>20)&1023, 1)
#define NATIVE_DEC3N(v) float4(max(float3(int(v<<22)>>22,int(v<<12)>>22,int(v<<2)>>22)/511.0,-1.0),1)
#define NATIVE_FLOAT1(v) float4(v,0,0,1)
#define NATIVE_FLOAT2(v) float4(v,0,1)
#define NATIVE_FLOAT3(v) float4(v,1)
#define NATIVE_FLOAT4(v) float4(v)
