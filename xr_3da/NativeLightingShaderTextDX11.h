#pragma once
#include "NativeWorldLightingDX11.h"
#include <string>
namespace native_lighting_shader
{
inline std::string Prelude(const NativeWorldLightingProfileDX11& profile)
{
    std::string code="#define SMAP_size "+std::to_string(profile.shadow_size)+"\n";
    if(profile.hardware_shadow)code+="#define USE_HWSMAP\n";
    if(profile.hardware_pcf)code+="#define USE_HWSMAP_PCF\n";
    if(profile.fp16_blend)code+="#define FP16_BLEND\n";
    if(profile.static_sun)code+="#define USE_R2_STATIC_SUN\n";
    if(profile.shadow_jitter)code+="#define USE_SJITTER\n";
    if(profile.sun_filter)code+="#define USE_SUNFILTER\n";
    return code;
}
inline std::string VolumeVertex(const NativeWorldLightingProfileDX11& profile,bool mask)
{
    return Prelude(profile)+(mask?"#define NATIVE_MASK\n":"")+"#include \"native/volume.vs\"\n";
}
inline std::string ScreenVertex(const NativeWorldLightingProfileDX11& profile,bool two_uv=true)
{
    return Prelude(profile)+(two_uv?"":"#define NATIVE_ONE_UV\n")+"#include \"native/screen.vs\"\n";
}
inline std::string Pixel(const NativeWorldLightingProfileDX11& profile,const std::string& name)
{
    auto selected=profile;
    if(name.find("accum_sun")==0)selected.shadow_size=profile.sun_shadow_size;
    std::string code=Prelude(selected);
    if (profile.sun_temporal && (name == "accum_sun_near_stable" || name == "accum_sun_far_blend"))
        code += "#define NATIVE_SUN_HISTORY\n";
    if (name == "accum_sun_near_stable" && profile.near_sun_pcss)
        code += "#define NATIVE_SUN_NEAR_PCSS\n";
    if (name == "accum_sun_far_blend") {
        using Filter = NativeWorldLightingProfileDX11::SunFarFilter;
        if (profile.sun_far_filter == Filter::Contact) code += "#define NATIVE_SUN_FAR_CONTACT\n";
        else if (profile.sun_far_filter == Filter::Wide) code += "#define NATIVE_SUN_FAR_PCF4\n";
    }
    if(name=="dumb")code+="#define NATIVE_DUMB\n";
    else if(name=="accum_sun_mask")code+="#define NATIVE_SUN_MASK\n";
    else if(name=="copy")code+="#define NATIVE_COPY\n";
    else if(name=="copy_p"||name=="accum_omni_unshadowed"||name=="accum_indirect")code+="#define NATIVE_SINGLE_COORD\n";
    else if(name.find("accum_sun_")==0)code+="#define NATIVE_SUN\n";
    return code+"#include \"programs/"+name+".ps\"\n";
}
}
