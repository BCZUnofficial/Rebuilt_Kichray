#ifndef R4_WATER_STEP_RIPPLES
#define R4_WATER_STEP_RIPPLES

// Slope of a compact crest with a trough on the inside. The two signs bend
// the reflected and refracted scene in opposite directions along each ring.
float WaterStepCrest(float q)
{
    float w=saturate(1.0f-q*q);
    return 3.45f*q*w*w;
}
float2 WaterStepSlope(float3 world,float2 heightSlope,float footprint,out float brokenCrest)
{
    brokenCrest=0;
    uint blastMask=water_step_count.y;
    [branch] if(!water_step_count.x || any(world.xz<water_step_bounds.xy) ||
        any(world.xz>water_step_bounds.zw) || footprint>=(blastMask ? 1.0f : 0.18f)) return 0;
    float fineWeight=1.0f-smoothstep(0.045f,0.18f,footprint);
    float2 slope=0;
    [loop] for(uint i=0;i<water_step_count.x;++i)
    {
        float4 center=water_step_center_radius[i];
        float4 profile=water_step_profile[i];
        float2 delta=world.xz-center.xz;
        float r2=dot(delta,delta);
        [branch] if(r2<profile.z)
        {
            // Allow the animated displacement and naturally sloped water meshes.
            float heightError=abs(world.y-center.y-dot(delta,heightSlope));
            float surfaceWeight=1.0f-smoothstep(0.018f,0.07f,heightError);
            float r=sqrt(max(r2,0.000001f));
            float q=(r-center.w)*profile.x;
            float primary=WaterStepCrest(q);
            float secondary=WaterStepCrest(q+profile.w*profile.x);
            // Broad blast crests remain resolved at shallower viewing angles.
            // profile.x is the inverse of the current crest width, in metres.
            float lodWeight=(blastMask & (1u<<i)) ?
                1.0f-smoothstep(0.8f,2.4f,footprint*profile.x) : fineWeight;
            if(blastMask & (1u<<i)) {
                // Aerated water rides the crest; the trailing trough stays transparent.
                float cap=saturate(1.0f-q*q);
                brokenCrest=max(brokenCrest,cap*cap*sqrt(profile.y)*surfaceWeight*lodWeight);
            }
            slope+=(delta/r)*(primary+0.43f*secondary)*profile.y*surfaceWeight*lodWeight;
        }
    }
    return slope;
}
float2 WaterStepSlope(float3 world,float2 heightSlope,float footprint)
{
    float unused;
    return WaterStepSlope(world,heightSlope,footprint,unused);
}
#endif
