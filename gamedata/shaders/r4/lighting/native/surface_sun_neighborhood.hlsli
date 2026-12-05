// Verify isolated light in partial Near shadows against neighboring points
// on the same visible surface. Fully lit pixels and the clear umbra exit here.
float SurfaceSunNeighborhood(float3 center, float visibility)
{
    [branch] if (visibility <= 0.001 || visibility >= 0.995 || center.z <= 0.15 || center.z >= 12.0)
        return visibility;
    float4 projection = m_texgen_J[0];
    if (projection.x <= 0.0 || projection.y <= 0.0 || projection.w >= 0.0) return visibility;
    int2 pixel = int2(native_wet_surface_pixel);
    int2 size = int2(round(1.0 / native_screen.xy));
    int2 corner = min(pixel, size - 2);

    // On a triangle hardware depth is affine across the raster. Its two slopes
    // give a geometric normal independent of the authored bump and FP16 relief.
    // Gather order is bottom-left, bottom-right, top-right, top-left.
    float4 raw = native_scene_depth.GatherRed(sampler_s_position, (float2(corner) + 1.0) * native_screen.xy);
    if (any(raw <= 0.020001) || any(raw >= 1.0)) return visibility;
    float physicalZ = projection.w / (raw.w - projection.z);
    if (abs(physicalZ - center.z) > 0.08 + 0.0014 * center.z) return visibility;
    float2 scale = float2(2.0, -2.0) * native_screen.xy * projection.xy;
    float2 ray = float2(corner) * scale - float2(projection.x, -projection.y);
    float2 slope = (raw.zx - raw.ww) / scale;
    float3 plane = float3(slope, raw.w - projection.z - dot(slope,ray));
    float error = abs((raw.w - raw.x) - (raw.z - raw.y));
    // At a crease the four depths can belong to different faces. Keep the
    // shadow-map result unless these samples establish a single receiver plane.
    if (error > 6.0 / 16777215.0 || dot(plane,plane) <= 1e-14) return visibility;
    float facing = dot(normalize(plane), -Ldynamic_dir.xyz);
    float weight = (1.0 - smoothstep(9.0,12.0,center.z)) * (1.0 - smoothstep(0.0, 0.12, facing));
    [branch] if (weight <= 0.0) return visibility;

    int reach = (int)clamp(round(0.020 / (abs(scale.y) * center.z)), 2.0, 6.0);
    // Slide the small footprint inwards at the viewport edge; every witness
    // stays in bounds, including when the shaded pixel is the last in a row.
    int2 anchor = clamp(pixel, reach, size - reach - 1);
    static const int2 axes[4] = {int2(1,0),int2(-1,0),int2(0,1),int2(0,-1)};
    float largest = 0.0, second = 0.0;
    [unroll] for (int i=0; i<4; ++i) {
        float3 neighbor = native_s_position.Load(int3(anchor + reach * axes[i], 0)).xyz;
        if (abs(neighbor.z - center.z) > 0.09 + 0.006 * center.z) return visibility;
        float4 p = mul(m_shadow,float4(neighbor,1.0));
        float support = native_s_smap.SampleCmpLevelZero(sampler_shadow_compare,p.xy / p.w,p.z / p.w);
        // Two independent samples preserve a narrow, continuous light shaft.
        second = max(second,min(largest,support));
        largest = max(largest,support);
        if (second >= visibility) return visibility;
    }
    float neighbors = max(second,visibility * smoothstep(0.74,0.995,visibility));
    return lerp(visibility,min(visibility,neighbors),weight);
}
