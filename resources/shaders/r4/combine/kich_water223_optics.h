#ifndef KICH_WATER223_OPTICS_H
#define KICH_WATER223_OPTICS_H
#include "kich_water223_config.h"
#ifdef USE_DISTORT
struct KichWater223Depth
{
    float candidate;
    float tagged;
    float valid;
    float waterZ;
    float errorZ;
    float path;
    float sceneZ;
    float rawPath;
    float recovered;
};
float KichWater226Near(float z)
{
    return 1.0f-smoothstep(W226_NEAR_START,W226_NEAR_END,z);
}
float KichWater226Error(float z)
{
    return (z+1.0f)*(exp2(W223_LOG_RANGE/(2.0f*(W223_CODE_MAX-W223_CODE_MIN)))-1.0f)+0.015f;
}
float KichWater226Shore(float z,float path)
{
    float nearWeight=KichWater226Near(z);
    return smoothstep(lerp(W223_SHORE_START,W226_NEAR_SHORE_START,nearWeight),
                      lerp(W223_SHORE_END,W226_NEAR_SHORE_END,nearWeight),path);
}
float KichWater223Path(float3 p, float waterZ, float errorZ)
{
    float rayScale = length(p)/max(p.z,1e-4f);
    // A full-bin lower bound erased shallow contact refraction near the eye.
    // Keep the full uncertainty for validity tests, but use a smaller bias
    // for shading close to the camera; preserve the previous far response.
    float bias=errorZ*lerp(1.0f,W226_NEAR_ERROR_WEIGHT,KichWater226Near(waterZ));
    return min(max(p.z-waterZ-bias,0.0f)*rayScale,W223_MAX_PATH);
}
KichWater223Depth KichWater223Read(float4 mask, float3 p)
{
    KichWater223Depth d;
    d.candidate=0.0f; d.tagged=0.0f; d.valid=0.0f;
    d.waterZ=0.0f; d.errorZ=0.0f; d.path=0.0f;
    d.sceneZ=p.z; d.rawPath=0.0f; d.recovered=0.0f;
    float code=mask.b*255.0f;
    if (!(code>=W223_CODE_MIN-0.5f && code<=W223_CODE_MAX+0.5f)) return d;
    d.candidate=1.0f;
    if (!(mask.a>=W223_ALPHA_MIN) || any(abs(mask.rg-W223_NEUTRAL)>W223_MAX_RG)) return d;
    d.tagged=1.0f;
    float u=saturate((round(code)-W223_CODE_MIN)/(W223_CODE_MAX-W223_CODE_MIN));
    d.waterZ=max(exp2(u*W223_LOG_RANGE)-1.0f,0.001f);
    // Half-code quantization uncertainty, with a small absolute tolerance.
    d.errorZ=KichWater226Error(d.waterZ);
    if (!(d.waterZ>0.0f && d.waterZ<=W223_MAX_WATER_Z+0.01f &&
          p.z>1e-4f && p.z>=d.waterZ-d.errorZ)) return d;
    d.valid=1.0f;
    d.path=KichWater223Path(p,d.waterZ,d.errorZ);
    // Diagnostic only: pre-refraction, without shore tolerance or 6 m cap.
    d.rawPath=max(p.z-d.waterZ,0.0f)*length(p)/max(p.z,1e-4f);
    return d;
}
// Refine ONLY surface depth; the opaque scene position remains per-pixel.
// For a plane in perspective, reciprocal view-Z varies linearly in screen space.
// A symmetric pair estimates the central depth without blurring scene geometry.
float KichWater225NeighborInvZ(float2 uv, float centerZ)
{
    if (any(uv<0.0f) || any(uv>1.0f)) return 0.0f;
    float4 mask=tex2D(s_distort,uv);
    float code=round(mask.b*255.0f);
    if (code<W223_CODE_MIN || code>W223_CODE_MAX || mask.a<W223_ALPHA_MIN ||
        any(abs(mask.rg-W223_NEUTRAL)>W223_MAX_RG)) return 0.0f;
    float z=exp2((code-W223_CODE_MIN)*W223_LOG_RANGE/(W223_CODE_MAX-W223_CODE_MIN))-1.0f;
    if (z<=0.0f || abs(z-centerZ)>max(0.30f,centerZ*0.32f)) return 0.0f;
    return rcp(z);
}
float KichWater225Pair(float a,float b,float centerZ,float errorZ)
{
    if (a<=0.0f || b<=0.0f) return 0.0f;
    float z=2.0f/(a+b);
    // Reject edges and different planes; never move outside the original bin
    // plus its conservative tolerance. Do not smooth the bottom/objects.
    if (abs(z-centerZ)>errorZ*1.25f) return 0.0f;
    return 0.5f*(a+b);
}
// A clean water code is independent of the opaque position at the tap.
float KichWater226StrongZ(float2 uv)
{
    if (any(uv<0.0f)||any(uv>1.0f)) return 0.0f;
    float4 mask=tex2D(s_distort,uv);
    float code=round(mask.b*255.0f);
    if (code<W223_CODE_MIN || code>W223_CODE_MAX || mask.a<W223_ALPHA_MIN ||
        any(abs(mask.rg-W223_NEUTRAL)>W223_MAX_RG)) return 0.0f;
    return max(exp2((code-W223_CODE_MIN)*W223_LOG_RANGE/(W223_CODE_MAX-W223_CODE_MIN))-1.0f,0.001f);
}
bool KichWater226Active(float4 mask)
{
    return mask.b>2.0f/255.0f || any(abs(mask.rg-W223_NEUTRAL)>2.0f/255.0f) ||
           abs(mask.a-W223_NEUTRAL)>2.0f/255.0f;
}
float KichWater226Bracket(float2 uv,float2 offset)
{
    float a=KichWater226StrongZ(uv-offset), b=KichWater226StrongZ(uv+offset);
    if (a<=0.0f || b<=0.0f) return 0.0f;
    // A planar surface is linear in reciprocal eye-Z in screen space.
    // Reject wildly different surfaces rather than bridge across a bank.
    if (abs(a-b)>max(0.25f,0.40f*min(a,b))) return 0.0f;
    return 2.0f*a*b/(a+b);
}
float KichWater226Plane(float2 uv,float2 dx,float2 dy,float radius)
{
    float x=KichWater226Bracket(uv,dx*radius);
    float y=KichWater226Bracket(uv,dy*radius);
    if (x>0.0f && y>0.0f)
    {
        if (abs(x-y)>max(0.12f,0.08f*min(x,y))) return 0.0f;
        return 0.5f*(x+y);
    }
    return max(x,y);
}
float KichWater226RepairZ(float2 uv,float2 dx,float2 dy,float sceneZ)
{
#if W226_REPAIR
    float z=KichWater226Plane(uv,dx,dy,4.0f);
    if(z<=0.0f) z=KichWater226Plane(uv,dx,dy,12.0f);
    if(z<=0.0f) z=KichWater226Plane(uv,dx,dy,32.0f);
    if(z<=0.0f) z=KichWater226Plane(uv,dx,dy,64.0f);
    if(z>0.0f && z<=W226_REPAIR_WATER_MAX && sceneZ>=z-KichWater226Error(z)) return z;
#endif
    return 0.0f;
}
KichWater223Depth KichWater225ReadAt(float2 uv,float4 mask,float3 p)
{
    float2 px=ddx(uv),py=ddy(uv);
    float2 dx=px*3.0f,dy=py*4.0f;
    // Gradients must be evaluated outside pixel-dependent branches.
    float edgeCode=max(abs(ddx(mask.b)),abs(ddy(mask.b)))*255.0f;
    KichWater223Depth d=KichWater223Read(mask,p);
#if W226_REPAIR
    if (p.z>1e-4f && p.z<W226_REPAIR_SCENE_MAX && KichWater226Active(mask))
    {
        // Recover when a splash destroys the alpha signature, or changes B
        // while alpha happens to remain one. Do not alter coherent water.
        if (d.valid<0.5f || (d.waterZ<W226_REPAIR_WATER_MAX && edgeCode>3.0f))
        {
            float z=KichWater226RepairZ(uv,px,py,p.z);
            if (z>0.0f && (d.valid<0.5f || abs(z-d.waterZ)>max(0.06f,2.5f*KichWater226Error(z))))
            {
                d.candidate=1.0f; d.tagged=1.0f; d.valid=1.0f; d.recovered=1.0f;
                d.waterZ=z; d.errorZ=KichWater226Error(z);
                d.path=KichWater223Path(p,z,d.errorZ);
                d.rawPath=max(p.z-z,0.0f)*length(p)/max(p.z,1e-4f);
            }
        }
    }
#endif
#if W225_DEPTH_SMOOTH
    if (d.valid>0.5f && d.recovered<0.5f)
    {
        float ix=KichWater225Pair(KichWater225NeighborInvZ(uv-dx,d.waterZ),
            KichWater225NeighborInvZ(uv+dx,d.waterZ),d.waterZ,d.errorZ);
        float iy=KichWater225Pair(KichWater225NeighborInvZ(uv-dy,d.waterZ),
            KichWater225NeighborInvZ(uv+dy,d.waterZ),d.waterZ,d.errorZ);
        float invZ=rcp(d.waterZ);
        float sum=invZ;
        float count=1.0f;
        if(ix>0.0f){sum+=ix;count+=1.0f;}
        if(iy>0.0f){sum+=iy;count+=1.0f;}
        float z=count/sum;
        // Do not reinterpret a foreground surface as submerged.
        d.waterZ=clamp(z,max(1e-4f,d.waterZ-d.errorZ),d.waterZ+d.errorZ);
        d.path=KichWater223Path(p,d.waterZ,d.errorZ);
        d.rawPath=max(p.z-d.waterZ,0.0f)*length(p)/max(p.z,1e-4f);
    }
#endif
    return d;
}
float KichWater225DistanceFade(float z)
{
    return 1.0f-smoothstep(W225_OPTICS_FADE_START,W223_MAX_WATER_Z,z);
}
bool KichWater225Candidate(float2 candidate,KichWater223Depth d,out float path)
{
    path=d.path;
    if (any(candidate<0.0f)||any(candidate>1.0f)) return false;
    float3 p=tex2D(s_position,candidate).xyz;
    float4 mask=tex2D(s_distort,candidate);
    KichWater223Depth neighbor=KichWater223Read(mask,p);
    if (neighbor.valid>0.5f && p.z>=neighbor.waterZ-neighbor.errorZ &&
        abs(neighbor.waterZ-d.waterZ)<=max(0.30f,d.waterZ*0.07f)+d.errorZ+neighbor.errorZ)
    {
        path=neighbor.path;
        return true;
    }
    // A damaged nearby tag must not force all displacement to zero. Keep
    // the centre depth estimate only if this pixel still contains distortion
    // and the opaque sample is unambiguously behind the local surface.
    if (d.waterZ<W226_NEAR_END && KichWater226Active(mask) &&
        p.z>d.waterZ+max(0.035f,2.0f*d.errorZ) &&
        (neighbor.tagged<0.5f || d.recovered>0.5f))
    {
        path=KichWater223Path(p,d.waterZ,d.errorZ);
        return true;
    }
    return false;
}
float2 KichWater223Refract(float2 uv, float2 shift, inout KichWater223Depth d)
{
    float shore=KichWater226Shore(d.waterZ,d.path);
    float fade=KichWater225DistanceFade(d.waterZ);
    // Avoid a hard stop at the 63 m metadata limit. Near the camera, the
    // real contact distance, not base texture alpha, gates the displacement.
    float2 delta=shift*lerp(1.0f,W225_REFRACTION_GAIN*shore,fade);
    delta*=min(1.0f,W225_MAX_OFFSET/max(length(delta),1e-6f));
    float path=d.path;
    float2 candidate=uv+delta;
    if (!KichWater225Candidate(candidate,d,path))
    {
        candidate=uv+delta*0.5f;
        if (!KichWater225Candidate(candidate,d,path))
        {
            candidate=uv+delta*0.25f;
            if (!KichWater225Candidate(candidate,d,path)) return uv;
        }
    }
    d.path=lerp(d.path,path,shore*0.65f*fade);
    return candidate;
}
float KichWater223Focus(float2 uv,float2 shift,float b)
{
    // Evaluate derivatives before non-uniform branches.
    float2 ux=ddx(uv),uy=ddy(uv);
    float2 dx=ux+ddx(shift),dy=uy+ddy(shift);
    float baseDet=abs(ux.x*uy.y-ux.y*uy.x);
    float det=abs(dx.x*dy.y-dx.y*dy.x);
    float focus=smoothstep(0.015f,0.55f,saturate(1.0f-det/max(baseDet,1e-12f)));
    float edge=max(abs(ddx(b)),abs(ddy(b)));
    return focus*(1.0f-smoothstep(0.018f,0.075f,edge));
}
float3 KichWater223Apply(float3 color,KichWater223Depth d,float focus)
{
    if (d.valid<0.5f) return color;
    float opticalPath=max(d.path-lerp(W223_SHORE_START,W226_NEAR_SHORE_START,KichWater226Near(d.waterZ)),0.0f);
    float3 T=exp(-W223_ABSORPTION*opticalPath);
    float lum=dot(max(color,0.0f),float3(0.2126f,0.7152f,0.0722f));
    float3 scatter=lum*W223_SCATTER_TINT*W223_SCATTER_GAIN;
    float fade=KichWater225DistanceFade(d.waterZ);
    float3 result=lerp(color,color*T+scatter*(1.0f-T),saturate(W223_OPTICAL_BLEND)*fade);
    // Do not generate light in darkness; use existing scene color as a proxy.
    float window=smoothstep(lerp(0.035f,0.010f,KichWater226Near(d.waterZ)),lerp(0.16f,0.075f,KichWater226Near(d.waterZ)),d.path)*(1.0f-smoothstep(1.0f,2.8f,d.path));
    float lightMask=smoothstep(0.05f,0.35f,lum);
    return result*(1.0f+W223_CAUSTIC_GAIN*focus*window*lightMask*fade*(1.0f-d.recovered));
}
float3 KichWater223Debug(float3 color,KichWater223Depth d,float focus)
{
#if W223_DEBUG == 1
    if (d.candidate>0.5f)
    {
        if (d.tagged<0.5f) return float3(1.0f,0.0f,0.8f);
        if (d.valid<0.5f) return float3(1.0f,0.35f,0.0f);
        return float3(0.0f,0.85f,0.85f);
    }
#elif W223_DEBUG == 2
    if (d.valid>0.5f) return saturate(d.path/3.0f).xxx;
#elif W223_DEBUG == 3
    if (d.valid>0.5f)
    {
        return saturate(log2(1.0f+max(float3(d.waterZ,d.sceneZ,d.rawPath),0.0f))/8.0f);
    }
#elif W223_DEBUG == 4
    if (d.valid>0.5f) return saturate(d.rawPath/16.0f).xxx;
#elif W223_DEBUG == 5
    if (d.valid>0.5f)
    {
        float window=smoothstep(lerp(0.035f,0.010f,KichWater226Near(d.waterZ)),lerp(0.16f,0.075f,KichWater226Near(d.waterZ)),d.path)*(1.0f-smoothstep(1.0f,2.8f,d.path));
        return saturate(focus*window*KichWater225DistanceFade(d.waterZ)).xxx;
    }
#elif W223_DEBUG == 6
    if (d.valid>0.5f) return d.recovered>0.5f ? float3(1.0f,0.8f,0.0f) : float3(0.0f,0.8f,0.1f);
    if (d.tagged>0.5f) return float3(1.0f,0.35f,0.0f);
    if (d.candidate>0.5f) return float3(0.9f,0.0f,0.8f);
    return color*0.35f;
#endif
    return color;
}
#endif
#endif
