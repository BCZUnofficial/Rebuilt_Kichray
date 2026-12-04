#ifndef NATIVE_RAIN_FLOW
#define NATIVE_RAIN_FLOW

// A draw-stable stencil tag supplies the rate. No per-pixel speed field can
// stretch UV gradients with uptime or make neighboring pixels drift apart.
float RainFlowSpeed(uint code)
{
    code &= 7u;
    if (code == 0u) return 1.0;
    if (code <= 3u) return 0.84 + 0.04 * float(code);
    return 0.88 + 0.04 * float(code);
}

uint RainFlowHash(int3 cell)
{
    // Periodic lattice: translating world-noise Y by768 translates its skewed
    // integer cell by(256,1024,256), so wrapping the animation is seamless.
    uint3 p = asuint(cell) & 255u;
    uint value = p.x * 1597334677u ^ p.y * 3812015801u ^ p.z * 2246822519u;
    value = (value ^ (value >> 16u)) * 2246822519u;
    value = (value ^ (value >> 13u)) * 3266489917u;
    return value ^ (value >> 16u);
}

float3 RainFlowCorner(int3 cell, float3 offset)
{
    uint h = RainFlowHash(cell) & 15u;
    float3 a = h < 8u ? float3(1, 0, 0) : float3(0, 1, 0);
    float3 b = h < 4u ? float3(0, 1, 0) :
        (h == 12u || h == 14u ? float3(1, 0, 0) : float3(0, 0, 1));
    float3 gradient = (a * ((h & 1u) == 0u ? 1.0 : -1.0) +
        b * ((h & 2u) == 0u ? 1.0 : -1.0)) * 0.70710678118;
    // Radius^2=.5 makes an omitted neighboring simplex corner vanish with
    // its derivatives at the chart boundary; .6 causes normal-field seams.
    float support = max(0.5 - dot(offset, offset), 0.0);
    float support2 = support * support;
    // Analytic derivative of support^4 * dot(gradient,offset).
    return support2 * support2 * gradient -
        8.0 * support2 * support * dot(gradient, offset) * offset;
}

float3 RainFlowNoiseGradient(float3 position)
{
    float3 cell = floor(position + dot(position, float3(1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0)));
    float3 offset = position - cell + dot(cell, float3(1.0 / 6.0, 1.0 / 6.0, 1.0 / 6.0));
    // Total ordering X>Y>Z on ties. A cyclic three-way step would duplicate
    // invalid corners at x=y=z instead of choosing one valid tetrahedron.
    float xy = step(offset.y, offset.x);
    float xz = step(offset.z, offset.x);
    float yz = step(offset.z, offset.y);
    int3 first = int3(xy * xz, (1.0 - xy) * yz, (1.0 - xz) * (1.0 - yz));
    int3 second = int3(max(xy, xz), max(1.0 - xy, yz), max(1.0 - xz, 1.0 - yz));
    int3 origin = int3(cell);
    // Restore the gradient scale after compacting the kernel support.
    return 76.0 * (RainFlowCorner(origin, offset) +
        RainFlowCorner(origin + first, offset - float3(first) + 1.0 / 6.0) +
        RainFlowCorner(origin + second, offset - float3(second) + 1.0 / 3.0) +
        RainFlowCorner(origin + int3(1, 1, 1), offset - 0.5));
}

float3 RainFlowGradient(float3 world_position, float time, uint speed_code,
    float3 world_dx, float3 world_dy)
{
    if (!all(isfinite(world_position)) || !isfinite(time) ||
        !all(isfinite(world_dx)) || !all(isfinite(world_dy))) return float3(0, 0, 0);
    // Match the fine spatial density of the original flowing texture.
    // Scale the phase and height with it: keep physical speed and slope.
    const float pattern_scale = 6.0;
    const float3 frequency = float3(5.0, 1.2, 5.0) * pattern_scale;
    float footprint = max(length(world_dx * frequency), length(world_dy * frequency));
    float resolved = 1.0 - smoothstep(0.2, 0.65, footprint);
    if (!(resolved > 0.0)) return float3(0, 0, 0);
    float3 position = world_position * frequency;
    // A single elongated 3D field moves downwards at2.6m/s times the draw rate.
    // There is no normal-dependent coordinate, axis switch or second flow layer.
    position.y += frac(time * RainFlowSpeed(speed_code) * (3.12 * pattern_scale / 768.0)) * 768.0;
    float3 gradient = -(0.020 / pattern_scale) * frequency * RainFlowNoiseGradient(position);
    float length2 = dot(gradient, gradient);
    return gradient * min(1.0, 0.65 * rsqrt(max(length2, 1e-12))) * resolved;
}

float RainDropAxisFade(float3 geometric)
{
    float horizontal = length(geometric.xz);
    float dominance = abs(abs(geometric.x) - abs(geometric.z)) / max(horizontal, 1e-6);
    // Only isolated drops use a planar chart. Around the45-degree chart seam
    // fade them to zero before the selection changes: zero within0.81degrees,
    // full by3.24degrees away from the tie on a vertical wall. The flowing film
    // above stays continuous and fully present throughout this narrow band.
    return smoothstep(0.02, 0.08, dominance);
}

#endif
