Texture2D<uint> sun_previous_visibility : register(t19);
RWTexture2D<uint> sun_current_visibility : register(u3);
cbuffer SunHistoryConstants : register(b7) {
    row_major float4x4 sun_previous_clip_from_eye;
    float4 sun_history_params; // history weight, cascade ID, HUD depth limit, unused
};

float TemporalSunVisibility(float visibility, float3 eye)
{
    if (sun_history_params.y < .5) return visibility;
    uint2 pixel = native_wet_surface_pixel;
    if (native_scene_depth.Load(int3(pixel, 0)) <= sun_history_params.z || eye.z <= 0)
        return visibility;
    // History is useful inside a partially shadowed edge. Fully changed umbra
    // and light respond immediately to moving casters.
    uint cascade = (uint)sun_history_params.y;
    float weight = sun_history_params.x;
    if (weight > 0 && visibility > .002 && visibility < .998) {
        float4 prev = mul(sun_previous_clip_from_eye, float4(eye, 1));
        float2 uv = (prev.xy / max(.0001, prev.w)) * float2(.5, -.5) + .5;
        if (prev.w > 0 && all(uv > -native_screen.xy) && all(uv < 1)) {
            // R4's world VS adds the legacy half pixel to the raster position.
            // Reprojection with the unshifted camera matrix therefore yields
            // integer coordinates at the centres of matching cached pixels.
            float2 samplePosition = uv / native_screen.xy;
            int2 corner = int2(floor(samplePosition));
            float2 f = frac(samplePosition);
            float history = 0, coverage = 0;
            [unroll] for (int j=0; j<2; ++j) {
                [unroll] for (int i=0; i<2; ++i) {
                    uint packed = sun_previous_visibility.Load(int3(corner + int2(i,j), 0));
                    float z = f16tof32(packed >> 16);
                    if (((packed >> 12) & 3u) == cascade && abs(z-prev.w) < max(.015, prev.w*.002)) {
                        float w = (i ? f.x : 1-f.x) * (j ? f.y : 1-f.y);
                        coverage += w;
                        history += w * (packed & 4095u) / 4095.;
                    }
                }
            }
            if (coverage > .5) {
                history /= coverage;
                float difference = abs(history - visibility);
                // Large changes at disocclusions or moving silhouettes should
                // keep the current depth-map result even if the receiver is static.
                float trust = 1 - smoothstep(.3, .7, difference);
                visibility += weight * coverage * smoothstep(.5, .8, coverage) * trust * (history - visibility);
            }
        }
    }
    uint encoded = (f32tof16(eye.z) << 16) | (cascade << 12) | (uint)round(saturate(visibility)*4095.);
    sun_current_visibility[pixel] = encoded;
    return visibility;
}
