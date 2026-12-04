#ifndef R4_WATER_CAUSTICS
#define R4_WATER_CAUSTICS
#ifndef WATER_ENABLE_CAUSTICS
#define WATER_ENABLE_CAUSTICS 1
#endif
#if WATER_ENABLE_CAUSTICS && !defined(USE_R2_STATIC_SUN) && !defined(USE_SUNFILTER)
#include "r4/shared/level_water_geometry.hlsli"
#define NATIVE_WATER_CAUSTIC_LIGHTING
#include "r4/shared/water_fine_field.hlsli"
#include "r4/shared/water_direct_visibility.hlsli"
cbuffer WaterCausticsConstants : register(b3)
{
    row_major float3x4 caustic_eye_to_world;
    float4 caustic_grid;       // XZ origin, inverse cell width, daylight/clear-sky gain
    float4 caustic_limits;     // XZ cell counts, min receiver Y, max water Y
    float4 caustic_sun_direction; // incoming world-space sunlight/moonlight, rain event epoch
    float4 caustic_projection; // inv scale XY and A,B for D24 = A+B/eyeZ
    float4 caustic_irradiance; // directional RGB and the surface normal-map animation time
    float4 caustic_weather;
    float4 caustic_ripple_animation; // wrapped vertical/horizontal travel in tiles, unused, seconds since rain stopped
};
StructuredBuffer<uint> caustic_cells : register(t14);
StructuredBuffer<LevelWaterTriangle> caustic_triangles : register(t15);
// The sun PS uses the otherwise free hemisphere slot for the vertical ridges.
Texture2D<float4> caustic_horizontal : register(t16);
Texture2D<float> caustic_shore_distance : register(t17);
cbuffer CausticShoreMap : register(b5)
{
    float4 caustic_shore_world_to_uv;
};
static const float MaxWaterDepth=4.5;
// Spacing is calibrated on the resolved, contrast-shaped caustic light.
static const float CausticTileMetres=1.60;

uint WaterCausticCellHash(int2 cell,uint seed)
{
    uint2 wrapped=uint2(cell)&255u;
    uint x=(wrapped.x|(wrapped.y<<8))^seed;
    x^=x>>16;
    x*=0x7feb352du;
    x^=x>>15;
    x*=0x846ca68bu;
    return x^(x>>16);
}

float WaterCausticNoise(float2 p,uint seed)
{
    int2 cell=int2(floor(p));
    float2 f=frac(p);
    f=f*f*(3-2*f);
    uint4 h=uint4(WaterCausticCellHash(cell,seed),WaterCausticCellHash(cell+int2(1,0),seed),
                  WaterCausticCellHash(cell+int2(0,1),seed),WaterCausticCellHash(cell+int2(1,1),seed));
    float4 values=float4(h>>16)*(2.0/65535.0)-1;
    return lerp(lerp(values.x,values.y,f.x),lerp(values.z,values.w,f.x),f.y);
}

float2 WaterCausticWarp(float2 worldXZ,float sceneTime,float lod)
{
    float2 warp=0;
    [branch] if(lod<5.0){
        // UV motion is continuous at the clock wrap: all four rates cover an
        // integer number of 256-cell periods in 4096 seconds.
        float clock=frac(sceneTime*(1.0/4096))*4096;
        float2 v=worldXZ*float2(1.3,2.1)+clock*float2(.1875,-.25);
        float2 h=float2(worldXZ.x+.25*worldXZ.y,worldXZ.y-.25*worldXZ.x)*float2(2.0,1.4)
            +clock*float2(-.125,.3125);
        float weight=1-smoothstep(3.0,5.0,lod);
        warp=(.046*weight)*float2(WaterCausticNoise(v,0xdedb2du),WaterCausticNoise(h,0x8a1df3u));
    }
    return warp;
}

float2 WaterCausticTwist(float2 worldXZ,float sceneTime,float lod)
{
    float2 offset=0;
    [branch] if(lod<5){
        // Sparse vortices live in world space; their support ends inside each
        // cell with zero displacement and zero slope at the rim.
        const float cellWidth=1.68, radius=.70;
        float2 grid=float2(dot(worldXZ,float2(.96,.28)),dot(worldXZ,float2(-.28,.96)))/cellWidth;
        uint seed=WaterCausticCellHash(int2(floor(grid)),0x618bf3u);
        float2 centre=(float2(uint2(seed,seed>>8)&255u)/255.0-.5)*.24;
        float2 d=(frac(grid)-.5)*cellWidth-centre;
        float envelope=saturate(1-dot(d,d)/(radius*radius));
        [branch] if(envelope>0){
            float2 r=float2(.96*d.x-.28*d.y,.28*d.x+.96*d.y);
            // Integer rates close exactly at the same clock wrap as the fine warp.
            float turns=frac(sceneTime*(1.0/4096))*(512u+((seed>>16)&255u))+float(seed>>24)/256;
            float spin=.22+.56*sin(6.2831853*frac(turns));
            float halfAngle=.5*spin*envelope*envelope*(1-smoothstep(3,5,lod));
            // Cayley's rotation has unit length and needs no second sin/cos.
            offset=(2*halfAngle/(1+halfAngle*halfAngle))*(float2(-r.y,r.x)-halfAngle*r);
        }
    }
    return offset;
}

bool CausticColumn(float3 receiver, out uint hit, out float waterDepth)
{
    hit=0;
    float transmission=0;
    waterDepth=MaxWaterDepth;
    int2 cell=int2(floor((receiver.xz-caustic_grid.xy)*caustic_grid.z));
    if(any(cell<0) || any(cell>=int2(caustic_limits.xy)))return false;
    uint slot=uint(cell.y)*uint(caustic_limits.x)+uint(cell.x);
    uint end=caustic_cells[slot+1];
    [loop] for(uint i=caustic_cells[slot];i<end;++i){
        uint candidate=caustic_cells[i];
        LevelWaterTriangle tri=caustic_triangles[candidate];
        float surfaceY;
        if(LevelWaterHeight(tri,receiver.xz,surfaceY)){
            float depth=surfaceY-receiver.y;
            if(depth>0 && depth<waterDepth){waterDepth=depth;hit=candidate;transmission=tri.transmission;}
        }
    }
    return transmission>0;
}

float CausticShoreFade(float2 worldXZ)
{
    // A missing level map leaves the geometric depth test in control.
    if(any(caustic_shore_world_to_uv.xy<=0))return 1;
    float2 uv=worldXZ*caustic_shore_world_to_uv.xy+caustic_shore_world_to_uv.zw;
    if(any(uv<0) || any(uv>1))return 0;
    float shoreMetres=16*caustic_shore_distance.SampleLevel(sampler_s_hemi,uv,0);
    return smoothstep(.35,1.80,shoreMetres);
}

float3 WaterCausticLight(float3 eye, float3 eyeNormal, float clouds, float receiverVisibility)
{
    [branch] if(caustic_grid.w==0 || clouds<=0 || receiverVisibility<=0)return 0;
    float3 receiver=mul(caustic_eye_to_world,float4(eye,1));
    [branch] if(receiver.y<caustic_limits.z-.1 || receiver.y>caustic_limits.w+.1 ||
        any(receiver.xz<caustic_grid.xy-.1) || any((receiver.xz-caustic_grid.xy)*caustic_grid.z>caustic_limits.xy+.1))return 0;
    float raw=native_scene_depth.Load(int3(native_wet_surface_pixel,0));
    if(raw<=0.020001 || raw>=1)return 0;
    // Ordinary projection: reconstruct the true pixel rather than animating
    // on the half-precision G-buffer grid as the camera moves across it.
    if(caustic_projection.x>0){
        float2 ndc=(float2(native_wet_surface_pixel)*native_screen.xy*2-1)*float2(1,-1);
        float z=caustic_projection.w/(raw-caustic_projection.z);
        eye=float3(ndc*caustic_projection.xy,1)*z;
        receiver=mul(caustic_eye_to_world,float4(eye,1));
    }
    uint entryTriangle;
    float depth;
    [branch] if(!CausticColumn(receiver,entryTriangle,depth))return 0;
    LevelWaterTriangle tri=caustic_triangles[entryTriangle];
    float transmission=tri.transmission;
    float3 n=normalize(cross(tri.b-tri.a,tri.c-tri.a));
    if(n.y<0)n=-n;
    float3 incident=caustic_sun_direction.xyz;
    float cosSun=-dot(n,incident);
    if(cosSun<=0)return 0;
    // Keep the carrier on the level water sheet. Short surface ripples bend
    // the image locally after the refracted entry and its visibility are known.
    const float eta=1.0/1.333;
    float normalDepth=depth*n.y;
    if(normalDepth<=.12)return 0;
    float waterFade=min(smoothstep(.12,.45,normalDepth),CausticShoreFade(receiver.xz));
    if(waterFade<=0)return 0;
    float3 ray=refract(incident,n,eta);
    float path=normalDepth/max(.01,-dot(n,ray));
    float3 entry=receiver-ray*path;
    float entryY;
    if(!LevelWaterHeight(tri,entry.xz,entryY)){
        // Crossing a triangle edge is common. Permit the adjacent sheet only
        // at the same height and never project a sunbeam through the dry bank.
        float adjacentDepth;
        if(!CausticColumn(float3(entry.x,receiver.y,entry.z),entryTriangle,adjacentDepth))return 0;
        if(abs(entry.y-receiver.y-adjacentDepth)>.09)return 0;
        transmission=min(transmission,caustic_triangles[entryTriangle].transmission);
    }
    float3 receiverNormal=normalize(mul((float3x3)caustic_eye_to_world,eyeNormal));
    float angle=saturate(dot(receiverNormal,-ray));
    float visibility=min(receiverVisibility,WaterDirectVisibility(entry+n*.012));
    visibility*=smoothstep(.06,.70,visibility);
    float gain=caustic_grid.w*visibility*clouds*transmission*angle*smoothstep(0,0.24,cosSun)*
        waterFade*(1-smoothstep(1.3,MaxWaterDepth,path));
    if(gain<=0)return 0;
    float2 q=ray.xz/max(.1,-ray.y);
    float bend=1-eta*cosSun/max(.01,-dot(n,ray));
    // Explicit world footprint keeps mip choice defined in divergent water
    // cells and filters the shoreline at grazing viewing angles.
    float viewCos=max(.08,abs(dot(normalize(eye),eyeNormal)));
    float footprint=2*max(native_screen.x*caustic_projection.x,native_screen.y*caustic_projection.y)*abs(eye.z)/viewCos;
    float lod=log2(max(1.0,footprint*(256/CausticTileMetres)));
    // The last mip is a uniform average. Its focused excess below is zero.
    [branch] if(lod>=8)return 0;
    float3 camera=float3(caustic_eye_to_world[0].w,caustic_eye_to_world[1].w,caustic_eye_to_world[2].w);
    float3 toEntry=entry-camera;
    float distanceToEntry=length(toEntry);
    float interfaceCos=max(.08,abs(dot(n,toEntry))/max(.01,distanceToEntry));
    // A ridge is about three centimetres wide: finer normal noise should not
    // fold its two edges independently. Larger screen footprints still win.
    float surfaceFootprint=max(.035,footprint*viewCos/interfaceCos);
    float2 fineSlope=WaterFineField(caustic_triangles[entryTriangle],entry,surfaceFootprint,distanceToEntry,
        caustic_irradiance.w,caustic_weather,caustic_ripple_animation,caustic_sun_direction.w,native_s_base,sampler_s_hemi);
    // Bend each ridge family across its own span using the local refracted slope.
    float2 localBend=(.48+min(1.0,normalDepth*bend))*(fineSlope+q*dot(q,fineSlope));
    const float maxBend=.032;
    localBend*=rsqrt(1+dot(localBend,localBend)/(maxBend*maxBend));
    float2 verticalOffset=float2(.96*localBend.x,.17*localBend.y);
    float2 horizontalOffset=float2(.17*localBend.x,.96*localBend.y);
    float2 warp=WaterCausticWarp(entry.xz,caustic_irradiance.w,lod);
    verticalOffset+=float2(1,.16)*warp.x;
    horizontalOffset+=float2(-.18,1)*warp.y;
    float2 twisted=entry.xz+WaterCausticTwist(entry.xz,caustic_irradiance.w,lod);
    float2 verticalUV=(twisted-verticalOffset)/CausticTileMetres;
    float2 horizontalUV=(twisted-horizontalOffset)/CausticTileMetres;
    // A small obliquity keeps the two strip families from forming a square lattice.
    horizontalUV.y+=.20*horizontalUV.x;
    // Transport after the shear, so a full cycle always wraps by one DDS tile.
    verticalUV.x-=caustic_ripple_animation.x;
    horizontalUV.y+=caustic_ripple_animation.y;
    float v=native_s_hemi.SampleLevel(sampler_s_hemi,verticalUV,lod).r;
    float h=caustic_horizontal.SampleLevel(sampler_s_hemi,horizontalUV,lod).r;
    // Add the two focused contributions: crossings brighten geometrically.
    // Each texture's unresolved average adds zero light.
    float2 ridge=max(0,float2(v,h)-34.0/255.0);
    float excess=.54*(ridge.x+ridge.y);
    float luminance=dot(caustic_irradiance.rgb,float3(.2126,.7152,.0722));
    float crestGain=1+smoothstep(.012,.30,excess)*2/(.54+2.4*luminance*luminance);
    return caustic_irradiance.rgb*(excess*gain*1.10*crestGain);
}
#else
float3 WaterCausticLight(float3 eye,float3 normal,float clouds,float receiverVisibility){return 0;}
#endif
#endif
