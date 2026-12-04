// Directional sun: separation and penumbra both use world metres.
float SurfaceSunPcss(float4 tc, float3 eyePosition)
{
    const float4 metrics = m_lmap[1]; // depth range in metres, metres per texel, receiver depth scale and bias
    float2 uv = tc.xy / tc.w;
    float2 texel = uv * float(SMAP_size);
    float compareZ = tc.z / tc.w;
    float rawZ = (compareZ - metrics.w) / max(metrics.z, 1e-8);
    float2 dx = ddx(texel), dy = ddy(texel);
    float zx = ddx(rawZ), zy = ddy(rawZ);
    float zJump = max(abs(ddx(eyePosition.z)), abs(ddy(eyePosition.z)));
    float det = dx.x * dy.y - dx.y * dy.x;
    float2 gradient = float2(zx * dy.y - zy * dx.y, dx.x * zy - dy.x * zx)
        / (abs(det) > 1e-7 ? det : 1.0);
    float2 fallbackSlope = SurfaceSunGradient(tc, eyePosition.z);
    // The projected depth of a receiver shifts across an inclined face. Reject mixed
    // G-buffer quads and near-degenerate projections rather than biasing across silhouettes.
    bool reliable = metrics.x > 0 && metrics.y > 0 && abs(det) > 1e-7
        && zJump < max(0.16, abs(eyePosition.z) * 0.012)
        && all(abs(gradient) * metrics.x < 3.0 * metrics.y)
        && all(texel >= 5.0) && all(texel <= float(SMAP_size) - 5.0)
        && rawZ > 0 && rawZ < 1;
    float visibility = 0.0;
    bool resolved = false;
    if (reliable) {
        // Eight point loads stay inside the six-texel guard of the stable Near clear.
        static const float2 probes[8] = {
            float2(0,0), float2(1.3,0.3), float2(-1.0,1.3), float2(-0.4,-1.7),
            float2(3.1,-1.4), float2(1.4,3.1), float2(-3.1,1.4), float2(-1.4,-3.1)
        };
        float separation = 0.0, blockers = 0.0;
        [unroll] for (int i=0; i<8; ++i) {
            int2 cell = int2(floor(texel + probes[i]));
            float probeDepth = native_s_smap.Load(int3(cell, 0));
            float plane = dot(gradient, float2(cell) + 0.5 - texel);
            float gap = (rawZ + plane - probeDepth) * metrics.x;
            if (probeDepth < compareZ + metrics.z * plane && gap > 0.015) {
                separation += gap;
                blockers += 1.0;
            }
        }
        if (blockers > 0) {
            // tan(0.27 degrees). Minimum is sub-texel contact filtering; the maximum
            // leaves room for the hardware comparison footprint and near-clear guard.
            float radius = clamp((separation / blockers) * 0.00471242 / metrics.y, 0.65, 4.0);
            float total = 0.0;
            [unroll] for (int j=0; j<12; ++j) {
                float sn, cs;
                sincos(float(j)*2.39996323, sn, cs);
                float2 offset = float2(cs,sn) * (radius * sqrt((float(j)+0.5)/12.0));
                float plane = metrics.z * dot(gradient, offset);
                total += native_s_smap.SampleCmpLevelZero(sampler_shadow_compare,
                    uv + offset / float(SMAP_size), compareZ + plane);
            }
            visibility = total / 12.0;
            resolved = true;
        }
    }
    if (!resolved) {
#ifdef USE_SJITTER
        visibility = SurfaceSunAdaptive(tc, fallbackSlope);
#else
        visibility = SurfaceSunDisk(tc, 1.25, false, fallbackSlope);
#endif
    }
    return visibility;
}
