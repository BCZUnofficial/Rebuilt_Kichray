#ifndef R4_WATER_PLANAR_HLSLI
#define R4_WATER_PLANAR_HLSLI

// Alpha is linear capture-view depth. A zero texel contains no geometry.
Texture2D<float4> water_planar_scene : register(t16);
cbuffer WaterPlanarHistory : register(b7)
{
    row_major float4x4 water_planar_world_to_clip;
    float4 water_planar_params; // water height, capture valid
};

bool WaterPlanarUV(float4 clip, out float2 uv)
{
    uv = clip.xy / max(clip.w, 0.01f) * float2(0.5f, -0.5f) + 0.5f;
    return clip.w > 0.01f && all(uv >= 0.0f) && all(uv < 1.0f);
}

// Intersect today's reflected ray with the depth seen by the capture.
// Using only the projection of the water vertex would glue geometry to the
// water as the player moves. Reject newly exposed or inconsistent texels.
float4 WaterPlanarTrace(float4 origin, float4 ray, float2 size, float seed,
                        float eyeDistance)
{
    float2 uv;
    if (!WaterPlanarUV(origin + ray * seed, uv)) return 0;
    [loop] for (int i = 0; i < 4; ++i)
    {
        int2 cell = int2(uv * size);
        float4 tap = water_planar_scene.Load(int3(cell, 0));
        if (tap.a <= 0.0f) break;
        float distance = (tap.a - origin.w) / ray.w;
        if (distance < -0.035f) break;
        float2 hit;
        if (!WaterPlanarUV(origin + ray * max(distance, 0.0f), hit)) break;
        if (all(int2(hit * size) == cell))
        {
            // Depth-aware bilinear colour keeps sky, thin bars and far scenery
            // from bleeding across a discontinuity in the mirrored capture.
            float2 position = hit * size - 0.5f;
            int2 corner = int2(floor(position));
            float2 f = frac(position);
            float4 sum = 0;
            float tolerance = max(0.12f, tap.a * 0.012f);
            [unroll] for (int k = 0; k < 4; ++k)
            {
                int2 off = int2(k & 1, k >> 1);
                int2 coord = clamp(corner + off, int2(0, 0), int2(size) - 1);
                float4 sample = water_planar_scene.Load(int3(coord, 0));
                float2 w = lerp(1.0f - f, f, float2(off));
                float weight = w.x * w.y * saturate(1.0f - abs(sample.a - tap.a) / tolerance);
                sum += float4(sample.rgb, 1) * (sample.a > 0 ? weight : 0);
            }
            float3 radiance = sum.rgb / max(sum.a, 1e-5f);
            float fogSurface = WaterSceneFog(eyeDistance, fog_params);
            float fogHit = WaterSceneFog(eyeDistance + max(distance, 0.0f), fog_params);
            float extraFog = saturate((fogHit - fogSurface) / max(1.0f - fogSurface, 1e-4f));
            radiance = lerp(radiance, fog_color.rgb, extraFog);
            float2 edge = min(hit, 1.0f - hit) * size;
            return float4(WATER_SSR_DECODE(radiance), smoothstep(0.5f, 2.0f, min(edge.x, edge.y)));
        }
        uv = hit;
    }
    return 0;
}

float4 WaterPlanarReflection(float3 worldPosition, float3 rayDirection, float eyeDistance)
{
    float heightError = abs(worldPosition.y - water_planar_params.x);
    if (water_planar_params.y < 0.5f || heightError >= 0.08f) return 0;
    float4 origin = mul(water_planar_world_to_clip, float4(worldPosition, 1));
    float4 ray = mul(water_planar_world_to_clip, float4(rayDirection, 0));
    if (ray.w <= 0.015f) return 0;
    uint width, height;
    water_planar_scene.GetDimensions(width, height);
    if (width == 0 || height == 0) return 0;
    float2 size = float2(width, height);
    float4 hit = WaterPlanarTrace(origin, ray, size, 0.0f, eyeDistance);
    // With strong wave slopes or lateral parallax the projected receiver can
    // land on sky although the ray crosses a reflected distant building.
    [branch] if (hit.a == 0.0f)
        hit = WaterPlanarTrace(origin, ray, size, 64.0f, eyeDistance);
    // The level's lake triangles can be slightly sloped. Ease back into SSR
    // as they depart the shared plane. Vertex waves move only 6.25 mm.
    hit.a *= 1.0f - smoothstep(0.025f, 0.08f, heightError);
    return hit;
}
#endif
