#pragma once
#include <string>
namespace native_detail_shader
{
inline std::string Vertex(bool wave,bool static_sun)
{
    std::string code=static_sun?"#define USE_R2_STATIC_SUN\n":"";
    code+="#include \"programs/";
    code+=wave?"deffer_detail_w_flat.vs":"deffer_detail_s_flat.vs";
    return code+"\"\n";
}
inline std::string Pixel(bool static_sun)
{
    return std::string(static_sun?"#define USE_R2_STATIC_SUN\n":"")+"#include \"native/detail.ps\"\n";
}
}
