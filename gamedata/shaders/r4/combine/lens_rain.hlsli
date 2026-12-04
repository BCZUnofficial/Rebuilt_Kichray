#ifndef NATIVE_LENS_RAIN
#define NATIVE_LENS_RAIN

cbuffer LensRainConstants : register(b1)
{
    float4 lens_drops[56];      // Center UV, radius in viewport heights, lifetime envelope.
    uint4 lens_tiles[24];       // Two 56-bit masks per uint4, one mask per screen tile.
    float4 lens_incident[56];   // Incident light at impact; W identifies a foot splash.
};

struct LensRainSurface
{
    float coverage;
    float2 shift_pixels;
    float blur_pixels;
    float haze;
    float2 fringe_pixels;
    float3 scattered_light;
    float lower_rim;
    float rim_tint;
};

LensRainSurface LensRainAt(float2 uv)
{
    LensRainSurface surface = (LensRainSurface)0;
    uint2 tile = min(uint2(saturate(uv) * float2(8, 6)), uint2(7, 5));
    uint address = tile.x + tile.y * 8u;
    uint4 packed = lens_tiles[address >> 1u];
    uint2 candidates = (address & 1u) != 0u ? packed.zw : packed.xy;
    float aspect = raster.y / raster.x;
    float weight_sum = 0.0;

    [loop] while ((candidates.x | candidates.y) != 0u)
    {
        uint index;
        if (candidates.x != 0u)
        {
            index = firstbitlow(candidates.x);
            candidates.x &= candidates.x - 1u;
        }
        else
        {
            index = 32u + firstbitlow(candidates.y);
            candidates.y &= candidates.y - 1u;
        }
        float4 drop = lens_drops[index];
        float life = saturate(drop.w);
        if (life <= 0.0) continue;

        float radius_uv = drop.z * lerp(0.80, 1.0, sqrt(life));
        float2 local = (uv - drop.xy) * float2(aspect, 1.0) / radius_uv;
        float distance2 = dot(local, local);
        if (distance2 >= 1.4 * 1.4) continue;

        // Derive shape from the fixed landing point, even after the CPU compacts its list.
        uint hash = asuint(drop.x) * 1597334677u ^ asuint(drop.y) * 3812015801u;
        hash = (hash ^ (hash >> 16u)) * 2246822519u;
        hash ^= hash >> 13u;
        float3 form = float3(hash & 255u, (hash >> 8u) & 255u, (hash >> 16u) & 255u) / 255.0;
        float2 aperture = local * float2(lerp(0.96, 1.04, form.y), lerp(0.91, 1.02, form.z));
        float apertureLength = length(aperture);
        float radius;
        bool splash = lens_incident[index].w > 0.5;
        if (splash)
        {
            // A few broad asymmetric lobes soften the outline of a splash.
            // Their orientation is fixed for this droplet's entire lifetime.
            float s, c;
            sincos(form.x * 6.2831853, s, c);
            float2 dir = aperture / max(apertureLength, 1e-5);
            float u = dot(dir, float2(c, s));
            float v = dot(dir, float2(-s, c));
            float outline = 1.0 + 0.08 * u + lerp(0.05, 0.13, form.y) * (u*u-v*v)
                            + lerp(0.05, 0.12, form.z) * v * (3.0*u*u-v*v);
            radius = apertureLength / outline;
        }
        else
        {
            uint sides = 6u + (((hash >> 16u) * 7u) >> 16u);
            float sector = 6.2831853 / float(sides);
            float angle = atan2(aperture.y, aperture.x + 1e-8) / sector + form.x;
            float face = cos((frac(angle + 0.5) - 0.5) * sector);
            radius = apertureLength * lerp(1.0, face, 0.85);
        }
        float weight = life * lerp(0.68, 0.96, form.z)
                     * (1.0 - smoothstep(splash ? 0.34 : 0.62, 1.02, radius));
        if (weight <= 0.0) continue;

        float radius_pixels = 2.0 * radius_uv / raster.y;
        float2 offset = (form.xy - 0.5) * 0.36;
        // Sample towards the optical axis. The radial change in magnification
        // curves lines across the spot and rejoins the scene at the rim.
        float2 from_axis = local - 0.65 * offset;
        float axis_distance2 = dot(from_axis, from_axis);
        float lens_power = (0.74 - 0.18 * saturate(axis_distance2))
                         * (1.0 - smoothstep(0.59, 1.03, radius));
        float shoulder = smoothstep(0.56, 0.84, radius);
        float2 outward = from_axis * rsqrt(max(axis_distance2, 1e-5));
        float thickness = 1.0 - smoothstep(0.12, 0.94, radius);

        surface.shift_pixels -= weight * from_axis * (radius_pixels * lens_power);
        surface.blur_pixels += weight * min(radius_pixels, 22.0) * lerp(0.22, 0.32, form.y)
                             * lerp(0.78, 1.12, thickness);
        surface.haze += weight * lerp(0.44, 0.80, thickness);
        float dispersion = smoothstep(0.05, 0.72, radius);
        surface.fringe_pixels += weight * outward * dispersion * min(0.15 * radius_pixels, 2.2);
        // A defocused wet spot also scatters the light captured at impact.
        // This contribution survives a turn towards a featureless wall or sky.
        float3 incident = saturate(lens_incident[index].rgb);
        float illumination = dot(incident, LUMINANCE_VECTOR);
        float response = lerp(0.50, 0.40, smoothstep(0.03, 0.20, illumination));
        float body = 1.0 - 0.22 * smoothstep(0.20, 0.88, radius);
        float lower = smoothstep(-0.28, 0.68, local.y + offset.x * local.x);
        surface.scattered_light += weight * incident * (response * body + 0.04 * thickness + 0.22 * shoulder * (1.0 - lower));
        surface.lower_rim += weight * shoulder * lower;
        // Opposite sides of the lit rim carry opposite tints, even over a smooth sky.
        float rim_band = shoulder * (1.0 - smoothstep(0.86, 1.02, radius));
        surface.rim_tint += weight * rim_band * dot(outward, float2(0.72, -0.69))
                          * (illumination / (illumination + 0.15));
        surface.coverage += (1.0 - surface.coverage) * weight;
        weight_sum += weight;
    }

    // Average the optics where drops overlap. Apply their combined coverage only in ShadeLensRain.
    if (weight_sum > 0.0)
    {
        float inverse_weight = rcp(weight_sum);
        surface.shift_pixels *= inverse_weight;
        surface.blur_pixels *= inverse_weight;
        surface.haze *= inverse_weight;
        surface.fringe_pixels *= inverse_weight;
        surface.scattered_light *= inverse_weight;
        surface.lower_rim *= inverse_weight;
        surface.rim_tint *= inverse_weight;
    }
    return surface;
}

half4 ShadeLensRain(half4 color, LensRainSurface drop, float2 scene_uv)
{
    [branch] if (drop.coverage > 0.0)
    {
        float2 pixel = 0.5 * raster.xy;
        float2 through_uv = scene_uv + drop.shift_pixels * pixel;
        float3 base = s_image.SampleLevel(linear_clamp, scene_uv, 0).rgb;
        float3 through = s_image.SampleLevel(linear_clamp, through_uv, 0).rgb;

        // The two three-tap rings have different radii and each has zero mean offset.
        // Fine detail diffuses into the thick centre; broad silhouettes still transmit.
        float3 blur_sum = through;
        float blur_weight = 1.0;
        [unroll] for (int i = 0; i < 6; ++i)
        {
            float s, c;
            sincos(float(i) * 1.04719755, s, c);
            float ring_radius = (i & 1) ? 1.0 : 0.52;
            float2 tap_uv = through_uv + float2(c, s) * ring_radius * drop.blur_pixels * pixel;
            float3 tap = s_image.SampleLevel(linear_clamp, tap_uv, 0).rgb;
            float w = 1.0 + 2.0 * smoothstep(0.30, 1.0, dot(tap, LUMINANCE_VECTOR));
            blur_sum += tap * w;
            blur_weight += w;
        }
        float3 wet = lerp(through, blur_sum / blur_weight, drop.haze);

        [branch] if (dot(drop.fringe_pixels, drop.fringe_pixels) > 1e-5)
        {
            float2 fringe = drop.fringe_pixels * pixel;
            float red = s_image.SampleLevel(linear_clamp, through_uv + fringe, 0).r;
            float blue = s_image.SampleLevel(linear_clamp, through_uv - fringe, 0).b;
            // Split real features inside the aperture, with a soft limit on high-contrast edges.
            float2 separation = float2(red, blue) - through.rb;
            wet.rb += 0.46 * separation / (1.0 + 3.8 * abs(separation));
        }

        // On pale backgrounds only the lower shoulder loses a little transmitted light.
        // The core keeps the existing bloom and picks up the captured outdoor light.
        float3 background = saturate(color.rgb);
        float highlight = smoothstep(0.48, 0.90, dot(background, LUMINANCE_VECTOR));
        float3 scatter = (1.0 - background) * drop.scattered_light;
        float3 rim_loss = background * (0.085 * highlight * drop.lower_rim);
        // This warm/cool axis has zero luminance under LUMINANCE_VECTOR.
        float3 rim_chroma = drop.rim_tint * float3(0.048, -0.008, -0.048);
        color.rgb += drop.coverage * ((wet - base) + scatter - rim_loss + rim_chroma);
    }
    return color;
}
#endif
