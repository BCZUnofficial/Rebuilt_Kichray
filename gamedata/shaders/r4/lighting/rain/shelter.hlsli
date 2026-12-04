#ifndef NATIVE_RAIN_SHELTER
#define NATIVE_RAIN_SHELTER

// Included after constants.hlsli. The native rain map is an orthographic,
// top-down world projection; offsets below are metres, never screen pixels.
static const float RainFilmSpacing = 0.68;
// A ground sample can lie two lattice steps, .52 m of contour displacement
// and .16 m of cell coverage away from its receiver.
static const float RainFilmReach = 2.0 * RainFilmSpacing + 0.52 + 0.16;

struct RainShelterResult
{
    float direct; // Fresh rain: original roof test, including narrow blockers.
    float film;   // Retained static film: limited spreading near an exposed edge.
};

float2 RainShelterCellNoise(int2 cell)
{
    uint hash = asuint(cell.x) * 1597334677u ^ asuint(cell.y) * 3812015801u;
    hash ^= hash >> 16u;
    hash *= 2246822519u;
    hash ^= hash >> 13u;
    hash *= 3266489917u;
    hash ^= hash >> 16u;
    return float2(hash & 65535u, hash >> 16u) * (1.0 / 65535.0);
}

float2 RainShelterNoise(float2 world_xz)
{
    // Smooth 1.25m features stay attached to the world.
    float2 cell_position = world_xz * 0.8;
    int2 cell = int2(floor(cell_position));
    float2 weight = frac(cell_position);
    weight = weight * weight * weight * (weight * (weight * 6.0 - 15.0) + 10.0);
    return lerp(lerp(RainShelterCellNoise(cell), RainShelterCellNoise(cell + int2(1, 0)), weight.x),
        lerp(RainShelterCellNoise(cell + int2(0, 1)), RainShelterCellNoise(cell + int2(1, 1)), weight.x), weight.y);
}

void RainShelterWorldBasis(out float2 world_x_uv, out float2 world_z_uv)
{
    // The eye rotations cancel. Derive UV/metre from the existing matrices so
    // changing rain-map resolution or coverage does not change the spread size.
    float3 eye_x = mul((float3x3)world_to_eye, float3(1.0, 0.0, 0.0));
    float3 eye_z = mul((float3x3)world_to_eye, float3(0.0, 0.0, 1.0));
    world_x_uv = mul((float3x3)eye_to_rain, eye_x).xy;
    world_z_uv = mul((float3x3)eye_to_rain, eye_z).xy;
}

float2 RainShelterMapGuard()
{
    float2 world_x_uv, world_z_uv;
    RainShelterWorldBasis(world_x_uv, world_z_uv);
    float2 uv_per_metre = sqrt(world_x_uv * world_x_uv + world_z_uv * world_z_uv);
    // Include bilinear support and preserve the original five-tap guard.
    return max(float2(2.5, 2.5) * limits.w, RainFilmReach * uv_per_metre + limits.w);
}

float RainWallFilm(float3 shadow, float compare_depth, float direct, float2 noise,
    float2 world_x_uv, float2 world_z_uv)
{
    float radius = lerp(0.25, 0.35, noise.x);
    float sine, cosine;
    sincos((noise.y - 0.5) * 1.1, sine, cosine);
    // A disk of fixed irregular offsets avoids reproducing the square PCF
    // footprint. Smooth world noise varies its radius and angle only slightly.
    static const float2 offsets[8] = {
        float2( 0.25000000,  0.00000000), float2(-0.31929009,  0.29249588),
        float2( 0.04887247, -0.55687654), float2( 0.40244448,  0.52491756),
        float2(-0.73853511, -0.13063646), float2( 0.69960493, -0.44503139),
        float2(-0.23400416,  0.87048380), float2(-0.44627131, -0.85926825)
    };
    float spread = 0.0;
    [unroll] for (uint tap = 0u; tap < 8u; ++tap)
    {
        float2 offset = offsets[tap];
        float2 world_offset = radius * float2(cosine * offset.x - sine * offset.y,
            sine * offset.x + cosine * offset.y);
        float2 uv_offset = world_x_uv * world_offset.x + world_z_uv * world_offset.y;
        spread += rain_depth.SampleCmpLevelZero(rain_compare, shadow.xy + uv_offset, compare_depth);
    }
    return max(direct, 0.7 * (spread * 0.125));
}

// A sub-cell leak may fall between all the broad film's water sources.
// Reconstruct its local coverage on the native rain texels. Four bilinear
// comparisons integrate the 4x4 cubic B-spline footprint without hard edges.
float RainSeepCoverage(float3 shadow, float compare_depth, float2 depth_per_uv)
{
    float2 texel_coord = shadow.xy / limits.w - 0.5;
    float2 f = frac(texel_coord);
    float2 u = 1.0 - f;
    float2 w0 = u * u * u / 6.0;
    float2 w3 = f * f * f / 6.0;
    float2 right = (1.0 + 3.0 * f + 3.0 * f * f - 2.0 * f * f * f) / 6.0;
    float2 duv0 = (-w0 / (1.0 - right) - f) * limits.w;
    float2 duv1 = (1.0 + w3 / right - f) * limits.w;
    float2 duv01 = float2(duv0.x, duv1.y), duv10 = float2(duv1.x, duv0.y);
    float a = rain_depth.SampleCmpLevelZero(rain_compare, shadow.xy + duv0, compare_depth + dot(duv0, depth_per_uv));
    float b = rain_depth.SampleCmpLevelZero(rain_compare, shadow.xy + duv10, compare_depth + dot(duv10, depth_per_uv));
    float c = rain_depth.SampleCmpLevelZero(rain_compare, shadow.xy + duv01, compare_depth + dot(duv01, depth_per_uv));
    float d = rain_depth.SampleCmpLevelZero(rain_compare, shadow.xy + duv1, compare_depth + dot(duv1, depth_per_uv));
    return lerp(lerp(a, b, right.x), lerp(c, d, right.x), right.y);
}

float RainGroundFilm(float3 shadow, float compare_depth, float2 world_xz,
    float3 normal, float2 noise, float2 world_x_uv, float2 world_z_uv)
{
    // Each site measures incoming water at a fixed world location. Moving a
    // receiver changes the weights continuously instead of dragging PCF taps
    // across the roof edge. Rotating this grid avoids alignment with buildings.
    const float2 axis_u = float2(0.92387953, 0.38268343);
    const float2 axis_v = float2(-axis_u.y, axis_u.x);
    float2 bend = (noise - 0.5) * 0.72;
    float2 center = world_xz + bend;
    float2 grid = float2(dot(center, axis_u), dot(center, axis_v)) / RainFilmSpacing;
    int2 cell = int2(floor(grid));
    float2 local = frac(grid);

    // Compare each site at its own receiver-plane elevation, otherwise the
    // uphill side of uncovered asphalt would look like a rain blocker.
    float3 world_y_eye = mul((float3x3)world_to_eye, float3(0, 1, 0));
    float depth_per_metre_y = mul((float3x3)eye_to_rain, world_y_eye).z;
    float2 depth_gradient = (-normal.xz / max(normal.y, 0.45)) * depth_per_metre_y;
    // Linear comparison filtering straddles the receiver plane on a slope.
    // Allow the depth difference over a rain texel at either end of the pair.
    float2 uv_per_metre = max(float2(length(world_x_uv), length(world_z_uv)), 1e-6);
    float slope_bias = dot(abs(depth_gradient), limits.w / uv_per_metre);

    // Where a low overhang runs parallel to a slope, widening the
    // comparison may otherwise reclassify its downhill side as ground.
    // Limit the extra height to a fraction of the local clearance there.
    float roof_depth = rain_depth.Load(int3(int2(shadow.xy / limits.w), 0));
    float clearance = max(0.0, (roof_depth - shadow.z) / depth_per_metre_y);
    float extra_height = lerp(0.21, max(0.0, 0.45 * clearance),
        smoothstep(0.015, 0.045, clearance));
    extra_height = min(extra_height, 0.21);

    float incoming = 0.0;
    float total_weight = 0.0;
    [unroll] for (int j = -1; j <= 2; ++j)
    {
        [unroll] for (int i = -1; i <= 2; ++i)
        {
            float2 delta = float2(i, j) - local;
            float radial = saturate(0.25 * dot(delta, delta));
            float weight = (1.0 - radial) * (1.0 - radial) * (1.0 + 2.0 * radial);
            float2 site = bend + RainFilmSpacing * (axis_u * delta.x + axis_v * delta.y);
            // Sample both sides of a site so narrow roof openings can feed
            // the film. The pair direction alternates between adjacent sites.
            bool odd = ((cell.x + i + cell.y + j) & 1) != 0;
            float2 pair = odd ? 0.15 * axis_u : 0.15 * axis_v;
            float2 site_uv = shadow.xy + world_x_uv * site.x + world_z_uv * site.y;
            float2 pair_uv = world_x_uv * pair.x + world_z_uv * pair.y;
            // A connected floor can bend across a triangle edge. Extending
            // just this triangle's plane into the next one mistakes low
            // rises in the asphalt for roofs and clips the spreading film.
            float2 along_plane = dot(depth_gradient, site) +
                float2(-1.0, 1.0) * dot(depth_gradient, pair);
            float2 span = float2(length(site - pair), length(site + pair));
            float2 floor_rise = min(0.105, 0.095 * span) * depth_per_metre_y;
            floor_rise = max(floor_rise, along_plane + extra_height * depth_per_metre_y);
            float2 depth = (compare_depth - slope_bias) + min(along_plane, floor_rise);
            float a = rain_depth.SampleCmpLevelZero(rain_compare, site_uv - pair_uv, depth.x);
            float b = rain_depth.SampleCmpLevelZero(rain_compare, site_uv + pair_uv, depth.y);
            incoming += weight * (a + b);
            total_weight += weight;
        }
    }
    // Adjacent sources overlap: the center of an opening keeps its full
    // gloss and the same film drives both darkening and specular falloff.
    float coverage = saturate(incoming / (2.0 * total_weight * 0.74));
    float film = coverage * sqrt(3.0 - 2.0 * coverage);
    [branch] if (film < 0.30)
    {
        float2 depth_per_axis = depth_gradient / (uv_per_metre * uv_per_metre);
        float2 depth_per_uv = world_x_uv * depth_per_axis.x + world_z_uv * depth_per_axis.y;
        float seep = RainSeepCoverage(shadow, compare_depth - slope_bias, depth_per_uv);
        film += 0.16 * seep * (1.0 - smoothstep(0.0, 0.30, film));
    }
    return film;
}

float RainDirectExposure(float3 shadow)
{
    float compare_depth = shadow.z - weather.w;
    float2 pcf_offset = float2(1.5 * limits.w, 1.5 * limits.w);
    float visibility = rain_depth.SampleCmpLevelZero(rain_compare, shadow.xy + pcf_offset, compare_depth);
    visibility += rain_depth.SampleCmpLevelZero(rain_compare, shadow.xy - pcf_offset, compare_depth);
    visibility += rain_depth.SampleCmpLevelZero(rain_compare, shadow.xy + float2(pcf_offset.x, -pcf_offset.y), compare_depth);
    visibility += rain_depth.SampleCmpLevelZero(rain_compare, shadow.xy + float2(-pcf_offset.x, pcf_offset.y), compare_depth);
    return visibility * 0.15 + 0.4 * rain_depth.SampleCmpLevelZero(rain_compare, shadow.xy, compare_depth);
}

RainShelterResult RainSampleShelter(float3 shadow, float2 precise_world_xz, float3 receiver_world_normal)
{
    RainShelterResult result;
    result.direct = RainDirectExposure(shadow);
    float compare_depth = shadow.z - weather.w;
    float2 noise = RainShelterNoise(precise_world_xz);
    float2 world_x_uv, world_z_uv;
    RainShelterWorldBasis(world_x_uv, world_z_uv);
    float ground = smoothstep(0.45, 0.72, receiver_world_normal.y);
    float wall_film = 0.0, ground_film = 0.0;
    [branch] if (ground < 1.0)
        wall_film = RainWallFilm(shadow, compare_depth, result.direct, noise, world_x_uv, world_z_uv);
    [branch] if (ground > 0.0)
        ground_film = RainGroundFilm(shadow, compare_depth, precise_world_xz, receiver_world_normal, noise, world_x_uv, world_z_uv);
    result.film = lerp(wall_film, ground_film, ground);
    return result;
}

#endif
