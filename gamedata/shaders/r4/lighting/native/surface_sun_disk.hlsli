// Receiver depth per shadow texel. Derivatives across silhouettes or nearly
// edge-on projections cannot describe the local plane; keep the normal test there.
float2 SurfaceSunGradient(float4 tc, float eyeZ)
{
    float3 shadow = tc.xyz / tc.w;
    shadow.xy *= float(SMAP_size);
    float3 dx = ddx(shadow), dy = ddy(shadow);
    float det = dx.x * dy.y - dx.y * dy.x;
    float zJump = max(abs(ddx(eyeZ)), abs(ddy(eyeZ)));
    if (abs(det) < 1e-6 || zJump > max(0.16, abs(eyeZ) * 0.012))
        return 0;
    float2 slope = float2(dx.z * dy.y - dy.z * dx.y, dx.x * dy.z - dy.x * dx.z) / det;
    float steepness = max(abs(slope.x), abs(slope.y));
    // The Near rasterizer converts 2.25 times the caster slope to a depth bias,
    // clamped at 0.0005. The ordinary PCF footprint is covered below this point.
    const float clampSlope = 0.0005 / 2.25;
    if (steepness <= clampSlope || steepness >= 0.002 ||
        any(shadow.xy < 1.0) || any(shadow.xy > float(SMAP_size) - 1.0))
        return 0;
    int2 cell = int2(shadow.xy);
    float centrePlane = shadow.z + dot(slope, float2(cell) + 0.5 - shadow.xy);
    float clearance = native_s_smap.Load(int3(cell, 0)) - centrePlane;
    // A coplanar sun-facing receiver writes depth slightly behind the receiver
    // test, owing to caster bias. Protect real foreground casters and empty cells.
    float sameSurface = smoothstep(0.0, 0.00016, clearance)
        * (1.0 - smoothstep(0.00066, 0.00096, clearance));
    return slope * (sameSurface * smoothstep(clampSlope, 0.00064, steepness));
}

// FP16 G-buffer positions can give alternating gradients on ridges. Only relax
// the comparison towards the near side of the plane. An already lit sample
// stays lit and the maximum correction stays within the caster bias clamp.
float SurfaceSunTapDepth(float depth, float2 slope, float2 offset)
{
    return depth + clamp(dot(slope, offset), -0.00012, 0.0);
}

float SurfaceSunDisk(float4 tc, float radius, bool outer_ring, float2 slope)
{
    float2 uv = tc.xy / tc.w;
    float depth = tc.z / tc.w;
    float total = 0.0;
    [unroll] for (int i = 0; i < 12; ++i) {
        float r = sqrt((float(i) + 0.5) / 12.0);
        if (outer_ring) r = lerp(0.35, 1.0, r);
        float sn, cs;
        sincos(float(i) * 2.39996323, sn, cs);
        float2 offset = float2(cs,sn) * (r * radius);
        total += native_s_smap.SampleCmpLevelZero(sampler_shadow_compare,
            uv + offset / float(SMAP_size), SurfaceSunTapDepth(depth, slope, offset));
    }
    return total * (1.0 / 12.0);
}

float SurfaceSunAdaptive(float4 tc, float2 slope)
{
    float2 uv = tc.xy / tc.w;
    float depth = tc.z / tc.w;
    float inner = 0.0;
    [unroll] for (int i = 0; i < 4; ++i) {
        float sn, cs;
        sincos(float(i) * 1.5707963 + 0.392699, sn, cs);
        float2 offset = float2(cs,sn) * 0.85;
        inner += native_s_smap.SampleCmpLevelZero(sampler_shadow_compare,
            uv + offset / float(SMAP_size), SurfaceSunTapDepth(depth, slope, offset));
    }
    inner *= 0.25;
    float outer = SurfaceSunDisk(tc, 3.4, true, slope);
    float edge = 1.0 - abs(inner * 2.0 - 1.0);
    return lerp(inner, outer, 0.35 + 0.55 * edge);
}
