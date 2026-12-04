#pragma once
namespace native_world_shader
{
inline std::string ParticlePixel(const NativeWorldProgramDescDX11& d)
{
    const std::string name=d.pixel_shader;std::string code=PixelDefines(d);
    if(std::string(d.vertex_shader)=="model_distort2t")code+="#define NATIVE_TWO_UV\n";
    if(name=="base_lplanes")code+="#define NATIVE_LPLANES\n";
    if(name=="particle2t")code+="#define NATIVE_PARTICLE2T\n";
    return code+"#include \"programs/"+name+".ps\"\n";
}
}
