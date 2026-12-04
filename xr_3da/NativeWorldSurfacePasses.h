#pragma once
#include "NativeWorldGeometryDX11.h"
class NativeWorldScene;
class NativeWorldLightPasses;
class NativeWorldCombinePass;
class NativeWorldSurfacePasses
{
public:
    NativeWorldSurfacePasses(NativeWorldScene&,NativeWorldLightPasses&,NativeWorldCombinePass&);
    ~NativeWorldSurfacePasses();
    void Create();void ResetBegin();void ResetEnd();
    void Emissive();
    void Forward(bool distortion_configured);
    void Distortion();
private:
    struct Impl;Impl* impl_;
};
