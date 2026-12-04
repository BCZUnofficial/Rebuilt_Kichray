#pragma once
#include "ILoadingRender.h"

struct NativeMaterialDX11;
struct NativeUIGeometryDX11;

class LoadingRenderNative : public ILoadingRender
{
    LoadingRenderNative(const LoadingRenderNative&);
    LoadingRenderNative& operator=(const LoadingRenderNative&);
    // Keep source field order; destructor explicitly releases in reverse order.
    NativeMaterialDX11* hLevelLogo;
    NativeUIGeometryDX11* ll_hGeom;
    NativeUIGeometryDX11* ll_hGeom2;
    NativeMaterialDX11* sh_progress;
public:
    LoadingRenderNative();
    virtual ~LoadingRenderNative();
    virtual void LoadBegin();
    virtual void DestroyLoadingShaders();
    virtual void SetLevelLogo(LPCSTR texture);
    virtual void Draw(CGameFont* font, LPCSTR title, const int& stage, const int& maxStage);
};
