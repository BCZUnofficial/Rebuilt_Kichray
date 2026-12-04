#pragma once
#include <cstdint>

namespace native_postprocess_source
{
constexpr float epsilon_small=0.0000001f;

// Source CRenderTarget controls. The engine target owns these and performs the
// literal setters (duality=abs(f), noise_fps=abs(f)+EPS_S; other values raw).
struct Parameters
{
    float blur=0,gray=0,duality_h=0,duality_v=0,noise=0,noise_scale=1,noise_fps=25;
    std::uint32_t color_base=0x007f7f7f,color_gray=0x00555555,color_add=0;
};
struct History
{
    // Literal source `im_noise_time=1/100`: integer division, hence zero.
    float noise_time=0;
    std::uint32_t shift_w=0,shift_h=0;
};
struct Callbacks
{
    void* owner=nullptr;
    int (*floor)(float)=nullptr; // Actual engine iFloor, not std::floor.
    int (*ceil)(float)=nullptr;  // Actual engine iCeil.
    int (*random)(void*,int)=nullptr; // Actual shared Random.randI(bound).
};
struct Frame
{
    std::uint32_t width=0,height=0; // Device dimensions; phase_pp u_setrt first.
    std::uint32_t noise_width=0,noise_height=0; // Active s_noise texture dimensions.
    float time_delta=0,offset_u=0,offset_v=0; // Device.fTimeDelta, ps_r1_pps_u/v.
};
struct Vertex
{
    float position[4];
    std::uint32_t color,gray; // Original D3DCOLOR memory bytes, BGRA8.
    float uv[3][2];
};
static_assert(sizeof(Vertex)==48,"Source TL_2c3uv stride");
struct Packed
{
    Vertex vertices[4];
    float brightness[4];
};
bool Needed(const Parameters&);
// This helper retains the source mutation even though phase_pp u_setrt makes
// target_height==device_height on the ordinary R2 path.
void Duality(Parameters&,std::uint32_t target_width,std::uint32_t target_height,
    std::uint32_t device_height,float (&right)[4],float (&left)[4]);
// Invoked ONLY for a selected complex PP pass, after flares. Even noise==0
// advances history/RNG when another control selected the pass. No hidden RNG.
// False means missing callbacks/dimensions or an invalid zero scaled texture.
bool Pack(Parameters&,History&,const Frame&,const Callbacks&,Packed&);
}
