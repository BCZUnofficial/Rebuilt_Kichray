#ifndef KICH_WATER20_MOVE_H
#define KICH_WATER20_MOVE_H

float3 KichWaterWaveVector()
{
    return float3(0.11f, 0.13f, 0.07f) * W20_WAVE_FREQUENCY;
}

float KichWaterWavePhase(float3 p)
{
    return timers.x * W20_WAVE_TIME_SPEED + dot(p, KichWaterWaveVector());
}

float4 KichWaterMove(float4 p)
{
    p.y += sin(KichWaterWavePhase(p.xyz)) * W20_WAVE_HEIGHT;
    return p;
}

// J = I + (0,1,0) * grad(h)^T. Apply J to tangents and J^-T to normals.
// This matches the same vertical displacement in both vertex shaders.
void KichWaterDeformBasis(float3 p, inout float3 n, inout float3 t, inout float3 b)
{
    float3 g = KichWaterWaveVector() * (W20_WAVE_HEIGHT * cos(KichWaterWavePhase(p)));
    n -= g * (n.y / max(1.0f + g.y, 0.1f));
    t.y += dot(g, t);
    b.y += dot(g, b);
}

float2 KichWaterUV(float2 base, float2 p, float amp, float phaseSpeed, float flow)
{
    float2 k = float2(0.2111f, 0.2333f) * amp;
    float angle = timers.z * phaseSpeed + dot(p, k);
    float s, c;
    sincos(angle, s, c);
    return base + amp * float2(s,c) + W20_FLOW_DIRECTION * (timers.x * flow);
}

float2 KichWaterMidUV(float2 base, float2 p)
{
    return KichWaterUV(base * W20_TILE_MID, p, W20_UV_AMP_MID,
                      W20_UV_SPEED_MID, W20_FLOW_MID);
}

float2 KichWaterFineUV(float2 base, float2 p)
{
    return KichWaterUV(base * W20_TILE_FINE, p, W20_UV_AMP_FINE,
                      W20_UV_SPEED_FINE, W20_FLOW_FINE);
}

#endif
