#ifndef WATER_MOTION_H
#define WATER_MOTION_H

float3 WaterWaveVector()
{
    return float3(0.11f, 0.13f, 0.07f) * WATER_WAVE_FREQUENCY;
}

float WaterWavePhase(float3 p)
{
    return timers.x * WATER_WAVE_TIME_SPEED + dot(p, WaterWaveVector());
}

float4 WaterMove(float4 p)
{
    p.y += sin(WaterWavePhase(p.xyz)) * WATER_WAVE_HEIGHT;
    return p;
}

// J = I + (0,1,0) * grad(h)^T. Apply J to tangents and J^-T to normals.
// This matches the same vertical displacement in both vertex shaders.
void WaterDeformBasis(float3 p, inout float3 n, inout float3 t, inout float3 b)
{
    float3 g = WaterWaveVector() * (WATER_WAVE_HEIGHT * cos(WaterWavePhase(p)));
    n -= g * (n.y / max(1.0f + g.y, 0.1f));
    t.y += dot(g, t);
    b.y += dot(g, b);
}

float2 WaterUV(float2 base, float2 p, float amp, float phaseSpeed,
               float2 flowDirection, float flow)
{
    float2 k = float2(0.2111f, 0.2333f) * amp;
    float angle = timers.z * phaseSpeed + dot(p, k);
    float s, c;
    sincos(angle, s, c);
    flowDirection *= rsqrt(max(dot(flowDirection, flowDirection), 1e-10f));
    return base + amp * float2(s,c) + flowDirection * (timers.x * flow);
}

float2 WaterMidUV(float2 base, float2 p)
{
    return WaterUV(base * WATER_TILE_MID, p, WATER_UV_AMP_MID,
                      WATER_UV_SPEED_MID, WATER_FLOW_MID_DIRECTION, WATER_FLOW_MID);
}

float2 WaterFineUV(float2 base, float2 p)
{
    return WaterUV(base * WATER_TILE_FINE, p, WATER_UV_AMP_FINE,
                      WATER_UV_SPEED_FINE, WATER_FLOW_FINE_DIRECTION, WATER_FLOW_FINE);
}

#endif
