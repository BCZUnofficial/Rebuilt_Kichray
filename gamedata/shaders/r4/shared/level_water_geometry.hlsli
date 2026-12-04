#ifndef R4_LEVEL_WATER_GEOMETRY
#define R4_LEVEL_WATER_GEOMETRY
struct LevelWaterTriangle {
    float3 a, b, c; float transmission;
    float2 uv[3]; uint2 basis[3]; float detail;
};
float LevelWaterCrossXZ(float2 a, float2 b) { return a.x*b.y - a.y*b.x; }

float3 LevelWaterWeights(LevelWaterTriangle tri,float2 xz)
{
    float2 ab=tri.b.xz-tri.a.xz, ac=tri.c.xz-tri.a.xz, offset=xz-tri.a.xz;
    float2 bc=float2(LevelWaterCrossXZ(offset, ac),LevelWaterCrossXZ(ab, offset))/LevelWaterCrossXZ(ab, ac);
    return float3(1.0-bc.x-bc.y,bc);
}
bool LevelWaterHeight(LevelWaterTriangle tri, float2 xz, out float height)
{
    float3 weights=LevelWaterWeights(tri,xz);
    height=dot(weights,float3(tri.a.y,tri.b.y,tri.c.y));
    return min(weights.x,min(weights.y,weights.z)) >= -0.000002;
}
#endif
