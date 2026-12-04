#ifndef R4_WATER_VERTEX_DISPLACEMENT
#define R4_WATER_VERTEX_DISPLACEMENT

#define W20_WAVE_HEIGHT       0.00625f
#define W20_WAVE_FREQUENCY    4.5f
#define W20_WAVE_TIME_SPEED   0.50f

float3 KichWaterWaveVector()
{
    return float3(0.11f, 0.13f, 0.07f) * W20_WAVE_FREQUENCY;
}

float KichWaterWavePhase(float3 p, float seconds)
{
    return seconds * W20_WAVE_TIME_SPEED + dot(p, KichWaterWaveVector());
}

float KichWaterWaveHeight(float3 p, float seconds)
{
    return sin(KichWaterWavePhase(p, seconds)) * W20_WAVE_HEIGHT;
}

#endif
