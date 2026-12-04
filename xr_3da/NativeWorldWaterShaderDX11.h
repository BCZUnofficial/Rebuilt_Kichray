#pragma once
namespace native_world_shader
{
inline std::string WaterPixel(const NativeWorldProgramDescDX11& d)
{
    const std::string name=d.pixel_shader;std::string code=PixelDefines(d);
    if (name == "waterd") {
        code += "#define NATIVE_WATER_DISTORT\n";
    } else {
        using Profile = native_water::Profile;
        switch (d.water_profile) {
        case Profile::Clear:    code += "#define NATIVE_WATER_CLEAR 1\n"; break;
        case Profile::Studen:   code += "#define NATIVE_WATER_STUDEN 1\n"; break;
        case Profile::Duckweed: code += "#define NATIVE_WATER_DUCKWEED 1\n"; break;
        case Profile::Generic:  break;
        }
    }
    return code+"#include \"programs/"+name+".ps\"\n";
}
}
