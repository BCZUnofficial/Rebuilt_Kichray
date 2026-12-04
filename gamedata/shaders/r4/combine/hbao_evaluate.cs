#include "hbao_full_common.hlsli"

Texture2DArray<float> slice_depth : register(t0);
Texture2D<float4> world_normal : register(t1);
RWTexture2D<float> visibility : register(u0);

float DepthAt(int2 pixel)
{
    if (!InsideRaster(pixel)) return 1.0;
    return slice_depth.Load(int4(pixel >> 2, DepthSlice(uint2(pixel)), 0));
}

// For an offset d, S-P = ray*(Sz-Pz) + (d*pixelScale*Sz,0).
// Expressing this in differences keeps flat, distant surfaces numerically stable.
float3 ToSample(float2 ray, float2 offset, float z, float sample_z)
{
    float dz = sample_z - z;
    return float3(ray * dz + offset * sample_z, dz);
}

float3 SurfaceAxis(int2 pixel, int2 axis, float2 ray, float2 scale, float z)
{
    float negative = DepthAt(pixel - axis);
    float positive = DepthAt(pixel + axis);
    float2 step_xy = float2(axis) * scale;
    if (negative >= 1.0 && positive >= 1.0) return 0.0;
    if (negative >= 1.0) return ToSample(ray, step_xy, z, ViewDepth(positive));
    if (positive >= 1.0) return -ToSample(ray, -step_xy, z, ViewDepth(negative));
    float3 left = -ToSample(ray,-step_xy,z,ViewDepth(negative));
    float3 right = ToSample(ray,step_xy,z,ViewDepth(positive));
    return dot(left,left) < dot(right,right) ? left : right;
}

// A near jamb can hide the horizon of a far wall even though it cannot shade
// the wall. Extend only depth profiles observed within the world-space radius.
// Device depth varies linearly over a projected plane.
bool RecoverHiddenDepth(int2 tap, int2 offset, float2 ray, float2 scale, float z,
                        float radius, out float recovered_z)
{
    const int2 sides[4] = {int2(-1,0),int2(1,0),int2(0,-1),int2(0,1)};
    int reach = max(2, max(abs(offset.x),abs(offset.y)));
    recovered_z = 1e30;
    [loop] for (int i=0; i<4; ++i)
    {
        int2 axis = sides[i];
        int2 side = axis * reach;
        int2 probe = tap + side;
        float raw = DepthAt(probe);
        if (raw >= 1.0) continue;
        float sample_z = ViewDepth(raw);
        float3 neighbor = ToSample(ray,float2(offset + side)*scale,z,sample_z);
        if (dot(neighbor,neighbor) >= radius*radius) continue;
        float next = DepthAt(probe+axis);
        float last = DepthAt(probe+2*axis);
        if (next >= 1.0 || last >= 1.0) continue;
        float slope = next - raw;
        float predicted_raw = raw - slope*reach;
        if (predicted_raw < 0.0 || predicted_raw >= 1.0) continue;
        float estimate = ViewDepth(predicted_raw);
        if (abs(estimate-sample_z) > 0.5*radius || abs(estimate-z) >= radius) continue;
        float error = abs((last-next)-slope)*reach*estimate*estimate/abs(ao_params.y);
        if (error <= 0.025*radius) recovered_z = min(recovered_z, estimate);
    }
    return recovered_z < 1e30;
}

// A rising horizon at the last ray step is poorly supported if an unrelated
// foreground wall cuts off its continuation. Estimate how much of that ray
// can actually be seen. Near contact samples keep their full weight.
float SurfaceSlope(int2 tap, int2 direction, float center_raw)
{
    float left = center_raw - DepthAt(tap-direction);
    float right = DepthAt(tap+direction) - center_raw;
    return abs(left) <= abs(right) ? left : right;
}

float VisibleContinuation(int2 tap, int2 step_xy, float z, float sample_z, float sample_raw, float radius)
{
    float limit = min(z-radius, sample_z-radius);
    if (limit <= 0.0) return 1.0;
    float limit_raw = ao_params.x + ao_params.y / limit;
    if (DepthAt(tap+step_xy) >= limit_raw) return 1.0;
    float2 slope = float2(SurfaceSlope(tap,int2(2,0),sample_raw),
                          SurfaceSlope(tap,int2(0,2),sample_raw));
    if (dot(slope,slope) < 1e-14) return 1.0;
    slope = normalize(slope);
    // The disappearing side of a corner faces into the depth discontinuity.
    // A broad wall or floor crossing the silhouette remains well supported.
    if (dot(slope,normalize(float2(step_xy))) > -0.65) return 1.0;
    float lo = 0.0, hi = 1.0;
    [unroll] for (int j=0; j<3; ++j)
    {
        float mid = (lo+hi)*0.5;
        if (DepthAt(tap+int2(round(float2(step_xy)*mid))) < limit_raw) hi = mid;
        else lo = mid;
    }
    float2 tangent = float2(-slope.y,slope.x);
    int2 side = int2(round(tangent*0.55*length(float2(step_xy))));
    int2 inside = tap + int2(round(float2(step_xy)*(hi+0.08)));
    if (DepthAt(inside+side) >= limit_raw || DepthAt(inside-side) >= limit_raw) return 1.0;
    return smoothstep(0.0,1.0,(lo+hi)*0.5);
}

float WorldVisibility(int2 pixel, float raw)
{
    float radius = ao_params.z;
    float z = ViewDepth(raw);
    float2 scale = EyePixelScale();
    float2 ray = float2(pixel)*scale - float2(ao_raster.z,-ao_raster.w);
    float2 projected = radius / (abs(scale)*z);
    if (min(projected.x,projected.y) < 1.25 || ao_params.w <= 0.0) return 1.0;

    float3 view = -normalize(float3(ray,1));
    float3 dx = SurfaceAxis(pixel,int2(1,0),ray,scale,z);
    float3 dy = SurfaceAxis(pixel,int2(0,1),ray,scale,z);
    float3 normal = cross(dx,dy);
    float n2 = dot(normal,normal);
    // At arm's length the projected pixel area can be very small at 4K.
    // A nondegenerate geometric normal there is still a valid guide.
    if (n2 <= 1e-24 || max(dot(dx,dx),dot(dy,dy)) >= 0.25*radius*radius)
    {
        normal = world_normal.Load(int3(pixel,0)).xyz;
        n2 = dot(normal,normal);
    }
    normal = n2 > 1e-24 ? normal * rsqrt(max(n2,1e-24)) : view;
    float facing = dot(normal,view);
    if (facing < 0.0) { normal = -normal; facing = -facing; }

    // Limit only the screen footprint. Every accepted hit and its falloff
    // still use the configured radius in metres, including in close-ups.
    projected *= min(1.0, max(24.0,0.06*ao_raster.y) / max(projected.x,projected.y));
    const float2 direction[4] = {float2(0.92388,0.38268),float2(-0.38268,0.92388),
                                 float2(-0.92388,-0.38268),float2(0.38268,-0.92388)};
    const float steps[4] = {0.045,0.14,0.42,0.82};
    float occlusion = 0.0;
    [unroll] for (int i=0; i<4; ++i)
    {
        float2 span = direction[i]*projected;
        float3 azimuth = float3(span*scale,0);
        azimuth = normalize(azimuth - view*dot(azimuth,view));
        float tilt = dot(normal,azimuth);
        float horizon = -tilt * rsqrt(max(1e-6,tilt*tilt + facing*facing)) + 0.025;
        [loop] for (int k=0; k<4; ++k)
        {
            int2 offset = int2(round(span*steps[k]));
            float sample_raw = DepthAt(pixel+offset);
            if (sample_raw >= 1.0) continue;
            float sample_z = ViewDepth(sample_raw);
            bool hidden = sample_z < z-radius;
            [branch] if (hidden)
            {
                if (!RecoverHiddenDepth(pixel+offset,offset,ray,scale,z,radius,sample_z)) continue;
            }
            float3 d = ToSample(ray,float2(offset)*scale,z,sample_z);
            float d2 = dot(d,d);
            if (d2 < 1e-9 || d2 >= radius*radius || dot(d,normal) <= 0.008*radius) continue;
            float rise = dot(view,d)*rsqrt(d2);
            float r2 = d2 / (radius*radius);
            // Tight contact and broad ambient shading share the same samples.
            float weight = 0.88*(1.0-r2) + 0.12*saturate(1.0-16.0*r2);
            [branch] if (!hidden && k == 3 && rise > horizon)
                weight *= VisibleContinuation(pixel+offset,offset,z,sample_z,sample_raw,radius);
            occlusion += max(0.0,rise-horizon)*weight;
            horizon = max(horizon,rise);
        }
    }
    return saturate(1.0 - 0.25*ao_params.w*occlusion);
}

[numthreads(8,8,1)]
void main(uint3 lane : SV_DispatchThreadID)
{
    uint2 pixel = FullPixel(lane);
    if (any(pixel >= uint2(ao_raster.xy))) return;
    float depth = slice_depth.Load(int4(lane.xy,lane.z,0));
    visibility[pixel] = depth < 1.0 ? WorldVisibility(int2(pixel),depth) : 1.0;
}
