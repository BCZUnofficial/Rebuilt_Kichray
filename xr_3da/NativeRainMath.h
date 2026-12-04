#pragma once
// Rain footprint math and renderer-independent accumulated surface wetness.
#include <cmath>

namespace native_rain
{
constexpr unsigned ShadowSize = 2048;
constexpr float HalfExtent = 64.f;
constexpr float FadeStart = 40.f, FadeEnd = 55.f;
constexpr float HudDepth = .020001f;
constexpr float DepthBiasMetres = .01f;

inline bool Finite(float value) { return std::isfinite(value) != 0; }
inline float Density(float value)
{
    return !Finite(value) || value <= 0 ? 0 : (value >= 1 ? 1 : value);
}

// Environment heading is already radians. Literal SoC Fvector::setHP(h,0)
// horizontal direction; particle gust/tilt and shader drift limits are separate.
inline void WorldWind(float heading, float speed, float (&xz)[2])
{
    xz[0]=xz[1]=0;
    if(!Finite(heading)||!Finite(speed)||speed<=0)return;
    xz[0]=-::sinf(heading)*speed;xz[1]=::cosf(heading)*speed;
}

// Zero disables reconstruction for special camera projections. Nonzero values
// are inverse projection XY scale and the ordinary D3D perspective Z pair.
inline bool ValidProjection(const float (&p)[4])
{
    for(unsigned i=0;i<4;++i)if(!Finite(p[i]))return false;
    if(p[0]==0&&p[1]==0&&p[2]==0&&p[3]==0)return true;
    return p[0]>0&&p[1]>0&&p[2]>=1&&p[3]<0;
}
inline bool CameraProjection(const float (&matrix)[4][4],float (&output)[4])
{
    for(unsigned i=0;i<4;++i)output[i]=0;
    for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c){
        if(!Finite(matrix[r][c]))return false;
        if((r==0&&c==0)||(r==1&&c==1)||(r==2&&c==2)||(r==3&&c==2))continue;
        if(matrix[r][c]!=(r==2&&c==3?1.f:0.f))return false;
    }
    if(matrix[0][0]<=0||matrix[1][1]<=0||matrix[2][2]<1||matrix[3][2]>=0)return false;
    output[0]=1.f/matrix[0][0];output[1]=1.f/matrix[1][1];output[2]=matrix[2][2];output[3]=matrix[3][2];
    if(ValidProjection(output))return true;
    for(unsigned j=0;j<4;++j)output[j]=0;
    return false;
}

// Match the ordinary SoC rain renderer: any visible rain has at least half
// visual intensity. Drizzle must accumulate water instead of staying almost dry.
inline float EffectiveRain(float density)
{
    const float rain = Density(density);
    return rain < .001f ? 0.f : .5f + .5f * rain; // xrCore EPS_L
}

struct Wetness
{
    bool initialized = false;
    float value = 0;
    void Reset() { initialized = false; value = 0; }
    float Update(float density, float delta)
    {
        const float rain = EffectiveRain(density);
        // Old saves have no history. Seed them only from the first current
        // weather, never from the previous level/save's descriptor.
        if (!initialized) { initialized = true; value = rain; return value; }
        // Simulation frame seconds: loading, pause and accelerated game-clock
        // changes are excluded by the environment owner, not by the renderer.
        const float dt = !Finite(delta) || delta <= 0 ? 0 : (delta > .25f ? .25f : delta);
        if (rain > 0)
            value += (1.f - value) * (1.f - ::expf(-dt * rain / 6.f));
        else
            value *= ::expf(-dt / 60.f);
        value = Density(value);
        if (rain == 0 && value < .0001f) value = 0;
        return value;
    }
};
struct Map
{
    // Engine Fmatrix storage: row-vector convention, transposed for HLSL.
    float world_to_clip[16] = {};
    float centre_x = 0, centre_z = 0, top = 0, bottom = 0;
    float depth_bias = 0;
};

inline bool BuildMap(float camera_x, float camera_y, float camera_z,
    float level_min_y, float level_max_y, Map& output)
{
    output = Map{};
    if (!Finite(camera_x) || !Finite(camera_y) || !Finite(camera_z) ||
        !Finite(level_min_y) || !Finite(level_max_y) || level_min_y > level_max_y)
        return false;
    const float texel = 2.f * HalfExtent / ShadowSize;
    output.centre_x = ::floorf(camera_x / texel) * texel;
    output.centre_z = ::floorf(camera_z / texel) * texel;
    // Include a camera outside static level bounds without clipping its receiver.
    output.top = (camera_y > level_max_y ? camera_y : level_max_y) + 4.f;
    output.bottom = (camera_y < level_min_y ? camera_y : level_min_y) - 4.f;
    const float depth = output.top - output.bottom;
    if (!Finite(output.centre_x) || !Finite(output.centre_z) ||
        !Finite(depth) || depth <= 0) { output = Map{}; return false; }
    float* m = output.world_to_clip;
    m[0] = 1.f / HalfExtent; m[9] = 1.f / HalfExtent;
    m[6] = -1.f / depth;
    m[12] = -output.centre_x / HalfExtent;
    m[13] = -output.centre_z / HalfExtent;
    m[14] = output.top / depth; m[15] = 1;
    output.depth_bias = DepthBiasMetres / depth;
    return true;
}
}
