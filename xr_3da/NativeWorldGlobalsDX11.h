#pragma once
#include "NativeWorldGeometryDX11.h"

// The source binders have zero-initialized markers but never advance them.
// Keep their frame-zero/rollover behavior, including retained cached results.
// This owner must survive level changes and target resets.
class NativeWorldGlobalsDX11
{
public:
    NativeWorldGlobalsDX11();
    void Apply(NativeWorldConstantsDX11&);
    static void Detail(NativeWorldConstantsDX11&,float source_scale);
    static void Material(NativeWorldConstantsDX11&,float source_hemi,float source_sun,float authored_material);
private:
    float fog_plane_[4],fog_params_[4],fog_color_[4],sun_color_[4],sun_world_[4],sun_eye_[4],ambient_[4],hemi_[4];
};
