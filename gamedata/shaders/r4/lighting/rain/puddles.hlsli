#ifndef NATIVE_RAIN_PUDDLES
#define NATIVE_RAIN_PUDDLES

// Sample the actual static surface heights from the top-down rain depth. All
// probes for a site are tied to world coordinates, including when the view pans.
float PuddleBedDepth(float2 uv, float receiver_plane, float depth_per_metre)
{
    float top = rain_depth.Load(int3(int2(floor(uv / limits.w)), 0));
    // The top-down rain map can see an overhanging branch instead of the bed.
    // Extend the receiver plane across that missing sample. Keep real bumps
    // and hollows in the bed for the flatness tests below.
    return receiver_plane - top > 0.80 * depth_per_metre ? receiver_plane : top;
}

float RainPuddle(float3 position, float3 geometric, float exposure, float fade, float pixel_width, out float shore_distance)
{
    shore_distance = 0.0;
    if (dimensions.w <= 0.001 || exposure <= 0.0 || geometric.y <= 0.80) return 0.0;

    // Occasionally give one broad basin the space normally shared by four
    // smaller sites. A basin always owns its complete shore.
    const float block_size = 7.20;
    const float2 u = float2(0.93232735, 0.36161543), v = float2(-u.y, u.x);
    float2 block_uv = float2(dot(position.xz, u), dot(position.xz, v)) / block_size;
    block_uv.x += RainShelterCellNoise(int2(int(floor(block_uv.y)), 45239)).x;
    int2 block = int2(floor(block_uv));
    bool broad = RainShelterCellNoise(block + int2(7879, -2843)).x < 0.065;
    float2 grid = broad ? block_uv : block_uv * 2.0;
    int2 cell = int2(floor(grid)) + (broad ? int2(6179, -2819) : int2(0, 0));
    float spacing = broad ? block_size : 0.5 * block_size;
    float2 placement = RainShelterCellNoise(cell);
    if (!broad && placement.y < 0.32) return 0.0;
    float2 size = RainShelterCellNoise(cell + int2(2147, -987));
    float major = broad ? lerp(2.40, 2.85, size.x) : 0.28 + 0.56 * size.x + 0.39 * size.x * size.x * size.x;
    float minor = major * (broad ? lerp(0.65, 0.88, size.y) : lerp(0.45, 0.86, size.y));
    float2 shape = RainShelterCellNoise(cell + int2(-971, 1657));
    float sine, cosine;
    sincos(6.2831853 * shape.x, sine, cosine);
    float2 a = float2(cosine, sine), b = float2(-sine, cosine);
    // Exact projected ellipse extents plus the maximum bank warp and feather.
    // Even a large oblique pool has room for its complete shore inside its cell.
    float2 along_a = major * float2(dot(u, a), dot(v, a));
    float2 along_b = minor * float2(dot(u, b), dot(v, b));
    float2 margin = (1.22 * sqrt(along_a * along_a + along_b * along_b) + 0.08) / spacing;
    float2 centre_local = lerp(margin, 1.0 - margin, float2(placement.x, broad ? placement.y : (placement.y - 0.32) / 0.68));
    float2 local = (frac(grid) - centre_local) * spacing;
    float2 delta = local.x * u + local.y * v;
    float2 q = float2(dot(delta, a) / major, dot(delta, b) / minor);
    float fill = saturate(dimensions.w);
    float radius = sqrt(fill);
    float q_length = length(q);
    if (q_length > 1.22 * radius + 0.08 / minor) return 0.0;
    // Two to four asymmetrical lobes per basin. The bank remains continuous
    // and grows out from one point even when it bends towards a neighbouring lobe.
    float2 dir = q / max(0.00001, q_length);
    float2 harmonic2 = float2(dir.x * dir.x - dir.y * dir.y, 2.0 * dir.x * dir.y);
    float2 harmonic3 = float2(dot(harmonic2, float2(dir.x, -dir.y)), dot(harmonic2, dir.yx));
    float contour = 0.94 + (0.105 - 0.21 * size.y) * harmonic2.y
        + (0.11 * harmonic3.x + (0.09 - 0.18 * shape.y) * harmonic3.y)
        + 0.025 * (2.0 * harmonic2.x * harmonic2.y);
    // Near the centre the direction is undefined; the edge is still untouched.
    contour = lerp(0.94, contour, saturate(8.0 * q_length / max(radius, 0.001)));
    float to_edge = radius * contour - q_length;
    float radial_metres = max(minor, length(dir * float2(major, minor)));
    float feather = min(0.08, 0.018 + 0.75 * pixel_width);
    float bank = smoothstep(-feather, feather, to_edge * radial_metres);
    if (bank <= 0.0) return 0.0;

    float2 world_x_uv, world_z_uv;
    RainShelterWorldBasis(world_x_uv, world_z_uv);
    float3 world_y_eye = mul((float3x3)world_to_eye, float3(0, 1, 0));
    float depth_per_metre = -mul((float3x3)eye_to_rain, world_y_eye).z;
    if (depth_per_metre <= 0.0) return 0.0;
    float4 projected = mul(eye_to_rain, mul(world_to_eye, float4(position, 1.0)));
    float3 shadow = projected.xyz / projected.w;
    float2 centre = shadow.xy - delta.x * world_x_uv - delta.y * world_z_uv;
    float2 du = major * (a.x * world_x_uv + a.y * world_z_uv);
    float2 dv = minor * (b.x * world_x_uv + b.y * world_z_uv);
    float2 receiver_slope = -geometric.xz / geometric.y;
    float centre_depth = shadow.z + depth_per_metre * dot(receiver_slope, delta);
    float2 depth_step = -depth_per_metre * float2(major * dot(receiver_slope, a), minor * dot(receiver_slope, b));
    float base = PuddleBedDepth(centre, centre_depth, depth_per_metre);
    float2 height_u = (base - float2(PuddleBedDepth(centre + du, centre_depth + depth_step.x, depth_per_metre),
                                     PuddleBedDepth(centre - du, centre_depth - depth_step.x, depth_per_metre))) / depth_per_metre;
    float2 height_v = (base - float2(PuddleBedDepth(centre + dv, centre_depth + depth_step.y, depth_per_metre),
                                     PuddleBedDepth(centre - dv, centre_depth - depth_step.y, depth_per_metre))) / depth_per_metre;
    float2 slope = 0.5 * float2(height_u.x - height_u.y, height_v.x - height_v.y) / float2(major, minor);
    float support = 1.0 - smoothstep(0.11, 0.24, length(slope));
    // Measure departures from a single inclined plane. Rims, holes, stairs,
    // and floors on the far side of a roof cannot all support the same water.
    float2 bow = abs(0.5 * float2(height_u.x + height_u.y, height_v.x + height_v.y));
    float2 offset = float2(dot(delta, a), dot(delta, b));
    float error = max(max(bow.x, bow.y), abs((base - shadow.z) / depth_per_metre - dot(slope, offset)));
    [unroll] for (int j = -1; j <= 1; j += 2)
    {
        [unroll] for (int i = -1; i <= 1; i += 2)
        {
            float2 diagonal = 0.71 * float2(i,j);
            float expected = centre_depth + dot(depth_step, diagonal);
            float sampled = (base - PuddleBedDepth(centre + diagonal.x * du + diagonal.y * dv, expected, depth_per_metre)) / depth_per_metre;
            error = max(error, abs(sampled - dot(slope, diagonal * float2(major, minor))));
        }
    }
    // Check the bed near the centre too; perimeter samples can straddle a
    // narrow ditch without hitting its floor. Keep this smaller stencil in
    // world space so it still resolves a notch inside a five-metre basin.
    float2 world_slope = slope.x * a + slope.y * b;
    float near_span = min(0.14, 0.55 * minor);
    [unroll] for (int z = -1; z <= 1; z += 2)
    {
        [unroll] for (int x = -1; x <= 1; x += 2)
        {
            float2 near_offset = near_span * float2(x, z);
            float2 uv = centre + near_offset.x * world_x_uv + near_offset.y * world_z_uv;
            float expected = centre_depth - depth_per_metre * dot(receiver_slope, near_offset);
            float height = (base - PuddleBedDepth(uv, expected, depth_per_metre)) / depth_per_metre;
            error = max(error, abs(height - dot(world_slope, near_offset)));
        }
    }
    support *= 1.0 - smoothstep(0.035, 0.080, error);
    shore_distance = max(0.0, to_edge) * minor * 0.70 * support * exposure;
    // A sub-texel remnant fades out smoothly at the end of evaporation.
    return bank * support * smoothstep(0.80, 0.94, geometric.y) * exposure * fade * fade
         * smoothstep(0.001, 0.034, fill);
}

float RainPuddle(float3 position, float3 geometric, float exposure, float fade, float pixel_width)
{
    float shore_distance;
    return RainPuddle(position, geometric, exposure, fade, pixel_width, shore_distance);
}
#endif
