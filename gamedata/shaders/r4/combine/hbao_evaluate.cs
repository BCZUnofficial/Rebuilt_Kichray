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

float RayDepth(int2 pixel, float2 span, float t)
{
    return DepthAt(pixel + int2(round(span*t)));
}

// Keep the bracket on the visible foreground. A projected receiver plane has
// linear device depth, so the same test works on walls and sloping floors.
bool InFrontOfPlanes(float depth, float t, float2 receiver, float2 background, float near_limit)
{
    return depth > near_limit && depth < min(1.0,min(receiver.x+receiver.y*t,background.x+background.y*t));
}

float2 RayBoundary(int2 pixel, float2 span, float2 receiver, float2 background, float near_limit,
                   float outside, float inside)
{
    [unroll] for (int j=0; j<4; ++j)
    {
        float mid = 0.5*(outside+inside);
        float raw = RayDepth(pixel,span,mid);
        if (InFrontOfPlanes(raw,mid,receiver,background,near_limit)) inside = mid;
        else outside = mid;
    }
    return float2(outside,inside);
}

float Elevation(float2 direction)
{
    return direction.y*rsqrt(max(1.e-12,dot(direction,direction)));
}

// A depth step has finite angular thickness. Integrate the projected chord
// of the surface; a convex front that bows out of the chord also establishes
// a finite thickness. A planar face has zero sagitta.
bool FiniteOccluder(int2 pixel, float2 span, float lo, float hit, float first_raw, float3 last_hit, float2 receiver,
                    float2 ray, float2 scale, float z, float3 view, float3 azimuth,
                    float facing, float tilt, float radius, out float obscurance)
{
    obscurance = 0;
    float near_limit = z > radius ? ao_params.x+ao_params.y/(z-radius) : -1.0;
    float2 entry = RayBoundary(pixel,span,receiver,receiver,near_limit,lo,hit);
    float raw_a = RayDepth(pixel,span,entry.y);
    float z_a = ViewDepth(raw_a);
    float t_inner = min(1.0,entry.y+max(1.25/length(span),entry.y-entry.x));
    float raw_inner = RayDepth(pixel,span,t_inner);
    float delta = receiver.x+receiver.y*entry.y-raw_a;
    // At a continuous crease the apparent depth jump is fully explained by
    // the front slope across the last pixel. It stays on the solid horizon.
    float slope = max(0.0,raw_a-raw_inner+receiver.y*(t_inner-entry.y));
    if (delta-slope <= 0.018*radius*abs(ao_params.y)/(z*z_a) || z_a < z-radius) return false;
    float2 background = receiver;
    float solid_behind = 0.0;
    if (last_hit.x > hit)
    {
        // A visible corner beyond the prop can still set the solid horizon.
        // Its tangent extends behind the first hit. A convex front surface
        // extends in front of itself under the same test.
        float u = min(last_hit.x-hit,max(2.0/length(span),0.035));
        float left = last_hit.y-RayDepth(pixel,span,last_hit.x-u);
        float right = RayDepth(pixel,span,last_hit.x+u)-last_hit.y;
        float slope_at_tail = (abs(left)<abs(right)?left:right)/u;
        float2 tail_plane = float2(last_hit.y-slope_at_tail*last_hit.x,slope_at_tail);
        float tolerance = 0.035*radius*abs(ao_params.y)/(z*z_a);
        if (tail_plane.x+tail_plane.y*hit > first_raw+tolerance && tail_plane.x >= receiver.x-tolerance)
        {
            background = tail_plane-float2(0.25*tolerance,0);
            solid_behind = last_hit.z;
        }
    }
    float end = 1.0;
    float raw_b = RayDepth(pixel,span,end);
    if (!InFrontOfPlanes(raw_b,end,receiver,background,near_limit))
    {
        end = RayBoundary(pixel,span,receiver,background,near_limit,1.0,hit).y;
        raw_b = RayDepth(pixel,span,end);
    }
    float t_mid = 0.5*(entry.y+end);
    float3 a = ToSample(ray,span*scale*entry.y,z,z_a);
    float3 b = ToSample(ray,span*scale*end,z,ViewDepth(raw_b));
    float3 mid = ToSample(ray,span*scale*t_mid,z,ViewDepth(RayDepth(pixel,span,t_mid)));
    float3 c = (a+b)*0.5;
    float2 center = float2(dot(c,azimuth),dot(c,view));
    float2 axis = float2(dot(b-a,azimuth),dot(b-a,view))*0.5;
    float sag = clamp(dot(mid-c,view),0.0,length(axis));
    // Tangents from the receiver to the elliptical section. A flat section
    // reduces to the directions of its two measured endpoints.
    float A = max(center.x*center.x-axis.x*axis.x,0.0);
    float B = center.x*center.y-axis.x*axis.y;
    float C = center.y*center.y-axis.y*axis.y-sag*sag;
    float disc = sqrt(max(0.0,B*B-A*C));
    float2 upper = float2(A,B+disc), lower = float2(B+disc,C);
    float hi = max(Elevation(upper),max(Elevation(center-axis),Elevation(center+axis)));
    float low = min(Elevation(lower),min(Elevation(center-axis),Elevation(center+axis)));
    float tangent = -tilt*rsqrt(max(1.e-6,tilt*tilt+facing*facing));
    low = max(low,tangent);
    float mean_sine = 0.5*(hi+low);
    float cosine = saturate(facing*mean_sine+tilt*sqrt(saturate(1.0-mean_sine*mean_sine)));
    obscurance = max(solid_behind,max(0.0,hi-low)*2.0*cosine*saturate(1.0-dot(c,c)/(radius*radius)));
    return true;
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
    const float steps[4] = {0.045,0.14,0.42,1.0};
    float occlusion = 0.0;
    bool finite_found = false;
    [loop] for (int i=0; i<8; ++i)
    {
        if (i == 4)
        {
            if (!finite_found || ((pixel.x^pixel.y)&1) == 0) break;
            occlusion = 0;
        }
        float2 axis = direction[i&3];
        if (i >= 4) axis = 0.70710678*float2(axis.x-axis.y,axis.x+axis.y);
        float2 span = axis*projected;
        float3 azimuth = float3(span*scale,0);
        azimuth = normalize(azimuth - view*dot(azimuth,view));
        float tilt = dot(normal,azimuth);
        float horizon = -tilt * rsqrt(max(1e-6,tilt*tilt + facing*facing)) + 0.025;
        float base_horizon = horizon;
        float receiver_slope = ao_params.y*dot(normal.xy,span*scale)/(z*min(-1.e-4,dot(normal,float3(ray,1))));
        float2 receiver = float2(raw-0.007*radius*abs(ao_params.y)/(z*z),receiver_slope);
        float solid = 0, previous_raw = raw, solid_before = 0;
        float3 candidate = 0;
        float first_raw = 0;
        bool starts_on_receiver = false;
        float3 last_hit = 0;
        [loop] for (int k=0; k<4; ++k)
        {
            int2 offset = int2(round(span*steps[k]));
            float sample_raw = DepthAt(pixel+offset);
            float lo = k == 0 ? 0.0 : steps[max(k-1,0)];
            float previous_gap = max(0.0,receiver.x+receiver.y*lo-previous_raw);
            previous_raw = sample_raw;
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
            float gap = receiver.x+receiver.y*steps[k]-sample_raw;
            float jump = gap-previous_gap;
            // A rough receiver can drift slightly above its local plane before
            // the ray reaches the foreground. Bracket the measured depth step
            // between the two samples, including on an oblique receiving wall.
            if (!hidden && candidate.y == 0 && previous_gap < 0.5*gap && rise>horizon &&
                jump*z*sample_z > abs(ao_params.y)*0.035*radius)
            {
                candidate = float3(lo,steps[k],previous_gap+0.28*jump);
                first_raw = sample_raw;
                starts_on_receiver = previous_gap == 0;
                solid_before = solid;
            }
            float r2 = d2 / (radius*radius);
            // Tight contact and broad ambient shading share the same samples.
            float weight = 0.88*(1.0-r2) + 0.12*saturate(1.0-16.0*r2);
            [branch] if (!hidden && k == 3 && rise > horizon)
                weight *= VisibleContinuation(pixel+offset,offset,z,sample_z,sample_raw,radius);
            solid += max(0.0,rise-horizon)*weight;
            if (!hidden) last_hit = float3(steps[k],sample_raw,max(0.0,rise-base_horizon)*weight);
            horizon = max(horizon,rise);
        }
        [branch] if (candidate.y != 0)
        {
            float2 layer = receiver - float2(candidate.z,0);
            float sheet = 0;
            bool finite = FiniteOccluder(pixel,span,candidate.x,candidate.y,first_raw,last_hit,layer,
                                         ray,scale,z,view,azimuth,facing,tilt,radius,sheet);
            // If the original plane brackets the same blocker, its visible
            // angular thickness also limits the shadow from the shifted plane.
            [branch] if (starts_on_receiver)
            {
                float plane_sheet = 0;
                if (FiniteOccluder(pixel,span,candidate.x,candidate.y,first_raw,last_hit,receiver,
                                   ray,scale,z,view,azimuth,facing,tilt,radius,plane_sheet))
                {
                    sheet = finite ? min(sheet,plane_sheet) : plane_sheet;
                    finite = true;
                }
            }
            if (finite)
            {
                solid = max(solid_before,sheet);
                finite_found = true;
            }
        }
        occlusion += solid;
    }
    // Private CS -> PS target: seven bits of occlusion, one bit for a finite
    // blocker. White represents clear sky. R8 UNORM and R32F use the same code.
    uint amount = uint(round(saturate(0.25 * ao_params.w * occlusion) * 127.0));
    uint packed = (amount << 1) | (finite_found ? 1u : 0u);
    return 1.0 - float(packed) * (1.0 / 255.0);
}

[numthreads(8,8,1)]
void main(uint3 lane : SV_DispatchThreadID)
{
    uint2 pixel = FullPixel(lane);
    if (any(pixel >= uint2(ao_raster.xy))) return;
    float depth = slice_depth.Load(int4(lane.xy,lane.z,0));
    visibility[pixel] = depth < 1.0 ? WorldVisibility(int2(pixel),depth) : 1.0;
}
