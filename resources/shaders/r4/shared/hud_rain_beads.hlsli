#ifndef NATIVE_HUD_RAIN_BEADS
#define NATIVE_HUD_RAIN_BEADS

// World wetness uses 0 or. For the HUD, half codes 0x4400..0x7bff
// store two masks exactly. A negative sign requests shelter-based wetness.
static const float HudRainTag = 4.0;

float EncodeHudRain(float2 layers, bool tracked)
{
    uint2 levels = (uint2)round(saturate(layers) * float2(255, 55));
    float encoded = f16tof32(0x4400u + (levels.y << 8) + levels.x);
    return tracked ? encoded : -encoded;
}

float2 DecodeHudRain(float encoded)
{
    if (abs(encoded) < HudRainTag) return 0.0;
    uint bits = f32tof16(abs(encoded)) - 0x4400u;
    return float2(bits & 255u, bits >> 8) / float2(255, 55);
}

#ifdef HUD_RAIN_GEOMETRY
bool HudRainAtBirth(float seconds, out uint tick, out uint mask)
{
    tick = (uint)ceil(max(seconds, 0.0) * 24.0);
    mask = 0u;
    if (seconds < 0.0 || tick < hud_rain_time.z || tick > hud_rain_time.x)
        return false;
    uint block = (tick >> 5u) & 15u;
    mask = hud_rain_mask[block >> 2u][block & 3u];
    return ((mask >> (tick & 31u)) & 1u) != 0u;
}

uint HudOutdoorAge(uint birth_tick, uint birth_mask)
{
    uint block = (birth_tick >> 5u) & 15u;
    uint through_birth = 0xffffffffu >> (31u - (birth_tick & 31u));
    uint previous = hud_rain_prefix[block >> 2u][block & 3u] + countbits(birth_mask & through_birth);
    return hud_rain_time.y - previous;
}

uint HudBeadHash(uint x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}

struct HudRainMetric
{
    float2 u;
    float2 v;
    float2 cell_altitudes;
    float2 downhill;
    float cell_scale;
    float pixel_size;
};

float2 HudImpactHeightAndTrail(float2 radial, float2 downhill, float pixel_radius, uint event_seed,
                               float age, float start, float period)
{
    float hits = float(4u + event_seed % 3u);
    float clock = age * hits;
    float phase = frac(clock);
    if (phase >= 0.98) return 0.0;

    uint birth_tick, birth_mask;
    if (!HudRainAtBirth(start + floor(clock) * (period / hits), birth_tick, birth_mask)) return 0.0;

    uint hit = HudBeadHash(event_seed ^ ((1u + (uint)floor(clock)) * 747796405u));
    float2 jitter = float2(hit & 255u, (hit >> 8) & 255u) / 127.5 - 1.0;
    float radius_scale = lerp(0.85, 1.15, float((hit >> 16) & 255u) / 255.0);
    float end_phase = lerp(0.62, 0.72, float(hit >> 24) / 255.0);
    float trail_end = 0.98;

    float2 start_pos = 0.45 * jitter;
    float downhill_len = length(downhill);
    float2 slide_dir = downhill_len > 1e-4 ? (downhill / downhill_len) : float2(0.0, 1.0);
    float slope_factor = saturate(downhill_len * 1.4);

    float slide_t = smoothstep(0.10, end_phase, min(phase, end_phase));
    float max_slide = (2.25 * radius_scale) * lerp(0.45, 1.15, slope_factor);
    float slide = max_slide * slide_t;
    float2 end_pos = start_pos + slide_dir * slide;

    float aa = 1.0 - smoothstep(0.35, 1.25, pixel_radius / radius_scale);

    // 1. Выпуклая капля в текущей точке end_pos с вытягиванием при стекании
    float bead = 0.0;
    if (phase < end_phase)
    {
        float2 rel = radial - end_pos;
        float along = dot(rel, slide_dir);
        float across = rel.x * slide_dir.y - rel.y * slide_dir.x;

        float stretch_len = 1.0 + 0.65 * slide_t;
        float squeeze_wid = 1.0 - 0.22 * slide_t;
        float tail_factor = along < 0.0 ? stretch_len : lerp(1.0, 1.18, slide_t);

        float2 deformed = float2(along / (radius_scale * tail_factor), across / (radius_scale * squeeze_wid));
        float cap = saturate(1.0 - dot(deformed, deformed));
        float fade = smoothstep(0.0, 0.05, phase) * (1.0 - smoothstep(0.36, end_phase, phase));
        bead = (sqrt(0.25 + 2.2 * cap) - 0.5) * fade * aa;
    }

    // 2. Плоский мокрый след за каплей
    float trail = 0.0;
    if (slide > 0.02)
    {
        float2 seg = end_pos - start_pos;
        float seg_len2 = max(dot(seg, seg), 1e-6);
        float t = saturate(dot(radial - start_pos, seg) / seg_len2);
        float2 closest = start_pos + seg * t;

        float trail_width = radius_scale * lerp(0.58, 0.85, t);
        float dist_sq = dot(radial - closest, radial - closest) / (trail_width * trail_width);

        float shape = 1.0 - smoothstep(0.25, 1.0, dist_sq);
        float trail_fade = smoothstep(0.10, 0.20, phase) * (1.0 - smoothstep(end_phase * 0.90, trail_end, phase));
        trail = saturate(shape * trail_fade * 1.10) * aa;
    }

    return float2(bead, trail);
}

float HudWetSpot(float2 radial, float4 random, float pixel_radius)
{
    float2 axis = random.xw * 2.0 - 1.0;
    axis *= rsqrt(dot(axis, axis));
    float2 p = float2(dot(radial, axis), radial.x * axis.y - radial.y * axis.x);
    float side = random.y < 0.5 ? -1.0 : 1.0;
    p.y *= side;

    float body = length((p + float2(0.38, 0.0)) * float2(0.94, lerp(1.03, 1.22, random.w))) - 2.30;
    float2 lobe_center = float2(1.22, lerp(0.34, 0.82, random.z));
    float lobe = length((p - lobe_center) * float2(0.99, 1.09)) - 1.34;
    float lobe_blend = saturate(0.5 + 0.5 * (lobe - body) / 0.42);
    float outline = lerp(lobe, body, lobe_blend) - 0.42 * lobe_blend * (1.0 - lobe_blend);
    float2 inlet_center = float2(lerp(-0.95, 0.40, random.x), -2.23);
    float inlet = lerp(0.64, 1.02, random.z) - length(p - inlet_center);
    float cut = saturate(0.5 + 0.5 * (inlet - outline) / 0.28);
    outline = lerp(outline, inlet, cut) + 0.28 * cut * (1.0 - cut);
    return 1.0 - smoothstep(-clamp(pixel_radius, 0.33, 1.0), 0.0, outline);
}

float2 HudRainEvent(HudRainMetric metric, float2 local, uint seed, uint event_id,
                    float age, float start, float period)
{
    uint event_seed = HudBeadHash(seed ^ (event_id * 2246822519u));
    float4 random = float4(event_seed & 255u, (event_seed >> 8) & 255u,
                           (event_seed >> 16) & 255u, event_seed >> 24) / 255.0;
    float2 center = lerp(0.20, 0.80, random.xy);
    float2 edge_distance = min(center, 1.0 - center) * metric.cell_altitudes;

    float size_curve = lerp(random.z, sqrt(random.z), 0.45);
    float radius = min(lerp(0.11, 0.30, size_curve) * metric.cell_scale,
                       min(edge_distance.x, edge_distance.y) * 1.15);

    float2 offset = local - center;
    float2 radial = (metric.u * offset.x + metric.v * offset.y) / radius;
    float distance_sq = dot(radial, radial);
    if (distance_sq >= 16.0) return 0.0;

    float pixel_radius = metric.pixel_size / radius;
    float2 impact = 0.0;
    if (age < 1.0 && distance_sq < 14.0)
        impact = HudImpactHeightAndTrail(radial, metric.downhill, pixel_radius, event_seed, age, start, period);

    uint birth_tick, birth_mask;
    if (!HudRainAtBirth(start, birth_tick, birth_mask)) return impact;

    uint open_ticks = HudOutdoorAge(birth_tick, birth_mask);
    uint covered_ticks = hud_rain_time.x - birth_tick - open_ticks;
    float ticks_per_period = 24.0 * period;
    float spot = HudWetSpot(radial, random, pixel_radius);
    float soak = smoothstep(0.0, 0.52, open_ticks / ticks_per_period) *
                 (1.0 - smoothstep(0.0, 0.9, covered_ticks / ticks_per_period)) *
                 (1.0 - smoothstep(0.75, 1.64, age));

    float base_spot = spot * soak * (1.0 - smoothstep(1.2, 3.4, pixel_radius)) * 0.45;
    float flat_wet = max(base_spot, impact.y);
    return float2(impact.x, flat_wet);
}

float2 HudRainLayers(float2 grid, float2 grid_dx, float2 grid_dy,
                     float3 position_dx, float3 position_dy, float3 gravity_eye, float seconds)
{
    float det = grid_dx.x * grid_dy.y - grid_dx.y * grid_dy.x;
    if (abs(det) <= 1e-6 * length(grid_dx) * length(grid_dy)) return 0.0;
    float3 cell_u = (position_dx * grid_dy.y - position_dy * grid_dx.y) / det;
    float3 cell_v = (position_dy * grid_dx.x - position_dx * grid_dy.x) / det;
    float2 side_length = float2(length(cell_u), length(cell_v));
    float3 screen_normal = cross(position_dx, position_dy);
    float area = length(screen_normal) / abs(det);
    if (!(area > 1e-6 * side_length.x * side_length.y)) return 0.0;

    HudRainMetric metric;
    metric.u = float2(side_length.x, 0.0);
    metric.v = float2(dot(cell_u, cell_v), area) / side_length.x;
    metric.cell_altitudes = area / side_length.yx;
    float3 tangent_u = cell_u / side_length.x;
    float3 tangent_v = cross(screen_normal / (det * area), tangent_u);
    metric.downhill = float2(dot(gravity_eye, tangent_u), dot(gravity_eye, tangent_v));
    metric.cell_scale = sqrt(area);
    metric.pixel_size = max(length(position_dx), length(position_dy));
    float2 local = frac(grid);
    int2 origin = int2(floor(grid));

    float2 reach = 0.85 * metric.cell_scale / metric.cell_altitudes;
    int2 first = (int2)max(-1.0, ceil(local - 0.80 - reach));
    int2 last = (int2)min(1.0, floor(local - 0.20 + reach));
    float2 layers = 0.0;
    [loop] for (int y = first.y; y <= last.y; ++y)
    {
        [loop] for (int x = first.x; x <= last.x; ++x)
        {
            int2 neighbour = int2(x, y);
            int2 cell = origin + neighbour;
            uint seed = HudBeadHash(asuint(cell.x) * 1597334677u ^ asuint(cell.y) * 3812015801u);
            float period = lerp(7.0, 12.0, float(seed & 255u) / 255.0);
            float phase_offset = float((seed >> 8) & 1023u) / 1024.0;
            float clock = seconds / period + phase_offset;
            uint event_id = (uint)floor(clock);
            float age = frac(clock);
            float start = (floor(clock) - phase_offset) * period;
            float2 at_cell = local - float2(neighbour);
            layers = max(layers, HudRainEvent(metric, at_cell, seed, event_id, age, start, period));
            if (age < 0.64)
                layers.y = max(layers.y, HudRainEvent(metric, at_cell, seed, event_id - 1u,
                                                       age + 1.0, (floor(clock) - 1.0 - phase_offset) * period, period).y);
        }
    }
    return layers;
}
#endif // HUD_RAIN_GEOMETRY
float4 HudBeadSurface(float3 normal, float3 dx, float3 dy, float2 height_delta, float2 layers, float film)
{
float coverage = smoothstep(0.0, 0.48, layers.x * film);
float3 tangent_x = cross(dy, normal);
float3 tangent_y = cross(normal, dx);
float det = dot(dx, tangent_x);
if (abs(det) > 1e-12 && max(dot(dx, dx), dot(dy, dy)) < 0.0025)
{
// Выпуклая нормаль только для самой капли (layers.x), без cross(dy, dx)
float3 slope = (height_delta.x * tangent_x + height_delta.y * tangent_y) * (0.0024 * film / det);
slope *= min(1.0, 1.45 * rsqrt(max(dot(slope, slope), 1e-12)));
float bead_mask = smoothstep(0.04, 0.22, layers.x * film);
normal = normalize(normal - bead_mask * slope);
}
// Мокрый след (layers.y) остаётся плоским с высоким зеркальным глянцем (0.94)
float flat_film = saturate(layers.y * film * 1.10) * 0.94;
return float4(normal, lerp(flat_film, 1.0, coverage));
}
#endif