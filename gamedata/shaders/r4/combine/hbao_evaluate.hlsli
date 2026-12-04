#include "hbao_common.hlsli"

// The half target stores visibility, positive eye depth and an octahedral
// surface normal. Invalid samples have zero guide depth and full visibility.
bool PositionAt(int2 pixel, float3 center, float2 pixel_scale, float2 center_ray, int2 offset, out float3 delta)
{
    int2 tap = pixel + offset;
    delta = 0.0;
    if (any(tap < 0) || any(tap >= int2(ao_raster.xy))) return false;
    float raw = ao_depth.Load(int3(tap,0));
    if (!WorldDepth(raw)) return false;
    float z = EyeZ(raw);
    delta = float3((center_ray + float2(offset) * pixel_scale) * z - center.xy, z - center.z);
    return true;
}

float3 SurfaceAxis(int2 pixel, float3 center, float2 scale, float2 ray, int2 axis)
{
    float3 previous, next;
    bool left = PositionAt(pixel,center,scale,ray,-axis,previous);
    bool right = PositionAt(pixel,center,scale,ray,axis,next);
    if (left && (!right || dot(previous,previous) < dot(next,next))) return -previous;
    return right ? next : 0.0;
}

// An unrelated foreground surface can hide a horizon tap even though it is
// outside the receiver's AO radius. Estimate the hidden *background* depth
// from nearby surfaces, projecting their tangent planes to this tap's ray.
bool RecoverHorizonTap(int2 pixel, float3 center, float2 scale, float2 ray,
                       int2 offset, float radius, out float3 delta)
{
    float nearest = 1e30;
    float2 tap_ray = ray + float2(offset) * scale;
    int2 tap = pixel + offset;
    int reach = max(2, max(abs(offset.x),abs(offset.y)));
    const int2 sides[4] = {int2(-1,0),int2(1,0),int2(0,-1),int2(0,1)};
    [loop] for(int i=0;i<4;++i)
    {
        int2 side = sides[i] * reach;
        int2 probe = tap + side;
        if(any(probe < 0) || any(probe >= int2(ao_raster.xy))) continue;
        float raw = ao_depth.Load(int3(probe,0));
        if(!WorldDepth(raw)) continue;
        float z = EyeZ(raw);
        if(abs(z-center.z) >= radius) continue;
        float3 neighbor_delta = float3(tap_ray*(z-center.z) + float2(offset)*scale*center.z
                                     + float2(side)*scale*z, z-center.z);
        if(dot(neighbor_delta,neighbor_delta) >= radius*radius) continue;
        // On a plane, projected device depth is linear along a screen-space line.
        // Estimate just the slope towards the hidden tap using actual depth. Bump
        // normals describe the shading detail and would bend a flat wall here.
        int2 next = probe + sides[i];
        int2 last = next + sides[i];
        if(any(last<0) || any(last>=int2(ao_raster.xy))) continue;
        float raw1 = ao_depth.Load(int3(next,0));
        float raw2 = ao_depth.Load(int3(last,0));
        if(!WorldDepth(raw1) || !WorldDepth(raw2)) continue;
        float slope = raw1 - raw;
        float predicted_raw = raw - slope*reach;
        if(!WorldDepth(predicted_raw)) continue;
        float predicted = EyeZ(predicted_raw);
        if(abs(predicted-z)>0.5*radius || abs(predicted-center.z)>=radius) continue;
        // A discontinuity or curvature in the observed samples makes a long
        // extrapolation unreliable. Bound the resulting eye-space uncertainty.
        float uncertainty = abs((raw2-raw1)-slope)*reach*predicted*predicted/abs(ao_params.y);
        if(uncertainty>0.025*radius) continue;
        nearest = min(nearest,predicted);
    }
    delta = 0;
    if(nearest == 1e30) return false;
    delta = float3(tap_ray*(nearest-center.z)+float2(offset)*scale*center.z,nearest-center.z);
    return true;
}

float4 EvaluateHbao(int2 pixel, float raw, float3 authored)
{
    float2 scale = PixelToEyeScale();
    float2 ray = pixel * scale - float2(ao_raster.z,-ao_raster.w);
    float3 center = float3(ray,1.0) * EyeZ(raw);
    float3 view = -normalize(center);
    float n2 = dot(authored,authored);
    authored = n2 > 1e-8 ? authored * rsqrt(n2) : view;
    float2 packed = PackGuideNormal(authored);
    float radius = ao_params.z;
    float2 projected = radius / (abs(scale) * center.z);
    if (min(projected.x,projected.y) < 1.25 || ao_params.w <= 0.0) return float4(1,center.z,packed);

    // Choose the shorter of the two depth differences on each axis. The
    // authored normal is only needed on silhouettes and isolated pixels.
    float3 dx = SurfaceAxis(pixel, center, scale, ray, int2(1,0));
    float3 dy = SurfaceAxis(pixel, center, scale, ray, int2(0,1));
    float3 geometric = cross(dx,dy);
    float area2 = dot(geometric,geometric);
    float3 n = authored;
    if (area2 > 1e-14 && max(dot(dx,dx),dot(dy,dy)) < 0.25 * radius * radius)
        n = geometric * rsqrt(area2);
    if (dot(n,view) < 0.0) n = -n;
    float facing = dot(n,view);

    // Four azimuths, three steps. Fixed directions avoid moving noise and
    // shimmer on the grass. Cap only the projected search near the eye.
    const float2 directions[4] = {
        float2(0.92388,0.38268),float2(-0.38268,0.92388),
        float2(-0.92388,-0.38268),float2(0.38268,-0.92388)
    };
    const float steps[3] = {0.14,0.42,0.82};
    projected *= min(1.0, max(24.0,0.06*ao_raster.y) / max(projected.x,projected.y));
    float integral = 0.0;
    [unroll] for (int i=0;i<4;++i)
    {
        float2 span = directions[i] * projected;
        float3 azimuth = float3(span * scale,0.0);
        azimuth = normalize(azimuth - view * dot(azimuth,view));
        float tilt = dot(n,azimuth);
        float horizon = -tilt * rsqrt(max(1e-6,tilt*tilt + facing*facing)) + 0.025;
        [unroll] for (int k=0;k<3;++k)
        {
            int2 offset = (int2)round(span * steps[k]);
            float3 d;
            if (!PositionAt(pixel,center,scale,ray,offset,d)) continue;
            [branch] if(d.z < -radius)
            {
                if(!RecoverHorizonTap(pixel,center,scale,ray,offset,radius,d)) continue;
            }
            float d2 = dot(d,d);
            if (d2 < 1e-9 || d2 >= radius*radius || dot(d,n) <= 0.008*radius) continue;
            float elevation = dot(view,d) * rsqrt(d2);
            // Only a higher horizon covers new sky. Multiple samples of the
            // same occluder do not count its solid angle more than once.
            integral += max(0.0,elevation-horizon) * (1.0 - d2/(radius*radius));
            horizon = max(horizon,elevation);
        }
    }
    float visibility = saturate(1.0 - 0.25 * ao_params.w * integral);
    return float4(visibility,center.z,packed);
}
