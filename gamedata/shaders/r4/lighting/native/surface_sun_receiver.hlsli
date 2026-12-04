#ifndef NATIVE_SURFACE_SUN_RECEIVER_INCLUDED
#define NATIVE_SURFACE_SUN_RECEIVER_INCLUDED


// Material lighting uses the virtual relief stored in s_position. The shadow
// map rasterizes the physical surface, so query it with that same surface.
float4 SurfaceSunReceiver(float4 materialPosition, out bool physicalDepth, out float raw)
{
    physicalDepth = false;
    raw = 0.;
    float4 projection = m_texgen_J[0];
    if (projection.x <= 0.0) return materialPosition;
    raw = native_scene_depth.Load(int3(native_wet_surface_pixel, 0));
    // HUD draws into [0,.02], sometimes with a separate weapon FOV.
    if (raw <= 0.020001 || raw >= 1.0) return materialPosition;
    float z = projection.w / (raw - projection.z);
    // World and fullscreen vertex shaders include the same half-pixel offset.
    // At a D3D11 pixel centre it cancels, leaving integer pixel coordinates.
    float2 ndc = (float2(native_wet_surface_pixel) * native_screen.xy * 2.0 - 1.0) * float2(1,-1);
    float3 physical = float3(ndc * projection.xy, 1.0) * z;
    float3 delta = physical - materialPosition.xyz;
    // Reject a sample from another depth layer. Include up to 5 cm of authored
    // relief plus the quantization error in the original FP16 position.
    float matchDistance = 0.08 + 0.0014 * z;
    if (dot(delta,delta) > matchDistance * matchDistance) return materialPosition;
    // A very small camera near plane reduces D24 precision at the far end of
    // the level. Preserve the old receiver there instead of following Z steps.
    float depthStep = z * z / (abs(projection.w) * 16777215.0);
    float weight = 1.0 - smoothstep(0.012, 0.050, depthStep);
    physicalDepth = weight == 1.0;
    return float4(materialPosition.xyz + delta * weight, 1.0);
}

float4 SurfaceSunReceiver(float4 materialPosition)
{
    bool physicalDepth;
    float deviceDepth;
    return SurfaceSunReceiver(materialPosition, physicalDepth, deviceDepth);
}

Texture2D<float> sun_contact_map : register(t20);


#include "surface_sun_silhouette.hlsli"

// Reconstruct one straight shadow boundary from six short, parallel scanlines.
// The original four comparisons remain the fallback at corners and thin bars.
float4 SurfaceContactPairs(int2 cell, bool normalX, float2 texel, float raw, float2 gradient,
                           float depthRange)
{
    float4 depth = sun_contact_map.GatherRed(sampler_s_position, (float2(cell) + 1.) / float(SMAP_size));
    float plane = raw + dot(gradient, float2(cell) + 0.5 - texel);
    // Gather order is lower left, lower right, upper right, upper left.
    float4 gap = (plane + float4(gradient.y, gradient.x + gradient.y, gradient.x, 0) - depth) * depthRange;
    float4 hits = smoothstep(.002,.006,gap) * (1.-smoothstep(.35,.55,gap)) * (depth > 0) * (depth < 1);
    return normalX ? hits.wzxy : hits.wxzy;
}

void SurfaceContactColumn(float t, float2 a, float2 b, float2 c, float edgeSign,
                          inout float4 sums, inout float2 products)
{
    float4 changes = float4(a.y-a.x, b.x-a.y, b.y-b.x, c.x-b.y);
    if ((c.y-a.x)*edgeSign < .88 || (c.y-c.x)*edgeSign < -.12 || any(changes*edgeSign < -.12))
        return;
    float y = .5 + edgeSign * (3.-dot(a+b+c,float2(1,1)));
    sums += float4(1, t, t*t, y);
    products += float2(t*y, y*y);
}

float SurfaceContactEdge(int2 base, float2 f, float2 texel, float raw, float2 gradient,
                         float depthRange, float4 hits, float coverage)
{
    float2 g = float2(hits.y + hits.w - hits.x - hits.z, hits.z + hits.w - hits.x - hits.y);
    if (max(abs(g.x),abs(g.y)) < .35) return coverage;
    bool normalX = abs(g.x) > abs(g.y);
    int2 normal = normalX ? int2(1,0) : int2(0,1);
    int2 tangent = normal.yx;
    float edgeSign = (normalX ? g.x : g.y) > 0 ? 1 : -1;
    float4 sums = 0;
    float2 products = 0;
    [unroll] for (int t=-2; t<=2; t+=2) {
        int2 axis = base + t*tangent;
        float4 a = SurfaceContactPairs(axis-2*normal,normalX,texel,raw,gradient,depthRange);
        float4 c = SurfaceContactPairs(axis+2*normal,normalX,texel,raw,gradient,depthRange);
        if (all((c.yw-a.xz)*edgeSign < .88)) continue;
        float4 b = SurfaceContactPairs(axis,normalX,texel,raw,gradient,depthRange);
        SurfaceContactColumn(t,a.xy,b.xy,c.xy,edgeSign,sums,products);
        SurfaceContactColumn(t+1,a.zw,b.zw,c.zw,edgeSign,sums,products);
    }
    float n = sums.x;
    if (n < 4) return coverage;
    float slope = (n*products.x-sums.y*sums.w)/max(n*sums.z-sums.y*sums.y,.0001);
    float intercept = (sums.w-slope*sums.y)/n;
    float variance = max(0.,(products.y-intercept*sums.w-slope*products.x)/n);
    float confidence = (1.-smoothstep(.11,.29,variance))*(1.-smoothstep(1.,1.45,abs(slope)));
    float2 xy = normalX ? f.yx : f;
    float distance = edgeSign*(xy.y-intercept-slope*xy.x)*rsqrt(1.+slope*slope);
    float weight = smoothstep(0.,.065,coverage)*(1.-smoothstep(.935,1.,coverage));
    return lerp(coverage,smoothstep(-.55,.55,distance),weight*confidence);
}


// D24 is affine in screen coordinates on a projected triangle. Select the side
// whose two depths extrapolate back to this receiver, including at a silhouette.
bool SurfaceContactDepthStep(int2 pixel, int2 axis, int coordinate, int extent, float center, out float stepZ)
{
    int last = extent - 1;
    float left  = native_scene_depth.Load(int3(pixel - axis * min(1,coordinate),0));
    float left2 = native_scene_depth.Load(int3(pixel - axis * min(2,coordinate),0));
    float right = native_scene_depth.Load(int3(pixel + axis * min(1,last-coordinate),0));
    float right2= native_scene_depth.Load(int3(pixel + axis * min(2,last-coordinate),0));
    float dl = center-left, dr=right-center;
    float le = abs(dl-(left-left2));
    float re = abs(dr-(right2-right));
    if (coordinate<2 || min(left,left2)<=.020001 || max(left,left2)>=1.) le=1.;
    if (coordinate>last-2 || min(right,right2)<=.020001 || max(right,right2)>=1.) re=1.;
    stepZ = le<=re ? dl : dr;
    // Two rounded D24 samples and the centre tolerate a few quantization units.
    return min(le,re)<=6./16777215.;
}

bool SurfaceContactPlane(float3 eye, float4 clip, float3 shadow, float4 metric, float cropScale,
                         float depth, out float2 gradient)
{
    gradient=0.;
    int2 pixel=int2(native_wet_surface_pixel);
    int2 size=int2(round(1./native_screen.xy));
    float2 stepZ;
    bool validX=SurfaceContactDepthStep(pixel,int2(1,0),pixel.x,size.x,depth,stepZ.x);
    bool validY=SurfaceContactDepthStep(pixel,int2(0,1),pixel.y,size.y,depth,stepZ.y);
    if (!validX || !validY) return false;
    float4 projection=m_texgen_J[0];
    float2 dEyeZ=stepZ*(-eye.z*eye.z/projection.w);
    float3 ray=eye/eye.z;
    float2 span=2.*native_screen.xy*projection.xy*eye.z;
    float4 ex=mul(m_shadow,float4(ray*dEyeZ.x+float3(span.x,0,0),0));
    float4 ey=mul(m_shadow,float4(ray*dEyeZ.y-float3(0,span.y,0),0));
    float3 units=float3(cropScale,cropScale,1./metric.z)/clip.w;
    float3 dx=(ex.xyz-shadow*ex.w)*units;
    float3 dy=(ey.xyz-shadow*ey.w)*units;
    float det=dx.x*dy.y-dx.y*dy.x;
    if (abs(det)<=1e-7) return false;
    gradient=float2(dx.z*dy.y-dx.y*dy.z,dx.x*dy.z-dx.z*dy.x)/det;
    return true;
}

float SurfaceSunContact(float3 materialPosition, float visibility)
{
    bool physicalDepth;
    float deviceDepth;
    float4 eye = SurfaceSunReceiver(float4(materialPosition,1),physicalDepth,deviceDepth);
    float4 clip = mul(m_shadow,eye);
    float3 shadow = clip.xyz / clip.w;
    float4 metric = m_lmap[1];
    float4 crop = m_texgen_J[1];
    if (crop.w != -131071.0) crop = float4(1,0,0,0);
    float2 texel = shadow.xy * (float(SMAP_size)*crop.x) + crop.yz;
    float raw = (shadow.z-metric.w)/max(metric.z,.000001);
    float3 samplePoint=float3(texel,raw);
    float3 dx=ddx(samplePoint),dy=ddy(samplePoint);
    float det=dx.x*dy.y-dx.y*dy.x;
    float2 gradient=float2(dx.z*dy.y-dx.y*dy.z,dx.x*dy.z-dx.z*dy.x)/(abs(det)>1e-7 ? det : 1);
    float eyeStep=max(abs(ddx(eye.z)),abs(ddy(eye.z)));
    // Hardware coverage clips the Near pass at its normal cascade boundary.
    // The full-density tile itself is finite, so hand off to primary visibility
    // over one guard band measured on the shadow map, including the corner.
    bool worldTile = m_texgen_J[2].x == -131072.;
    if (!physicalDepth || (!worldTile && eye.z>=14.) || eye.z<=.15 || metric.x<=0 || metric.z<=0 || visibility<=.01 ||
        any(texel<=1) || any(texel>=float(SMAP_size)-1)) return visibility;
    [branch] if (eyeStep>max(.04,eye.z*.015) || abs(det)<=1e-7 ||
        any(abs(gradient)*crop.x*metric.x>12*metric.y)) {
        if (!SurfaceContactPlane(eye.xyz,clip,shadow,metric,float(SMAP_size)*crop.x,deviceDepth,gradient) ||
            any(abs(gradient)*crop.x*metric.x>12*metric.y)) return visibility;
    }

    // At a texel centre compare the unbiased nearest static surface with the
    // actual receiver plane at that centre. A coplanar sloping roof has zero gap.
    float2 index=texel-.5;
    int2 base=int2(floor(index));
    float2 f=frac(index);
    float4 hits = SurfaceContactPairs(base,true,texel,raw,gradient,metric.x);
    float occlusion = lerp(lerp(hits.x,hits.y,f.x),lerp(hits.z,hits.w,f.x),f.y);
    [branch] if (all(base >= 2) && all(base + 3 < SMAP_size)) {
        bool resolved = false;
        [branch] if (worldTile && m_texgen_J[2].y == 1.0) {
            float4 a = SurfaceContactPairs(base + int2(-1,-1),true,texel,raw,gradient,metric.x);
            float4 b = SurfaceContactPairs(base + int2( 1,-1),true,texel,raw,gradient,metric.x);
            float4 c = SurfaceContactPairs(base + int2(-1, 1),true,texel,raw,gradient,metric.x);
            float4 d = SurfaceContactPairs(base + int2( 1, 1),true,texel,raw,gradient,metric.x);
            float geometric;
            resolved = SurfaceCasterFootprint(base, f, a, b, c, d, geometric);
            if (resolved) occlusion = geometric;
        }
        [branch] if (!resolved && occlusion > 0.0 && occlusion < 1.0)
            occlusion = SurfaceContactEdge(base,f,texel,raw,gradient,metric.x,hits,occlusion);
    }
    float2 border=min(texel,float(SMAP_size)-texel);
    float weight=smoothstep(4.,36.,min(border.x,border.y));
    return worldTile ? lerp(visibility,min(visibility,1.-occlusion),weight) : min(visibility,1.-occlusion*(1.-smoothstep(9.,14.,eye.z)));
}

#endif
