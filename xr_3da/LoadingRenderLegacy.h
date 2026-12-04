#ifndef XR_LOADING_RENDER_LEGACY_H
#define XR_LOADING_RENDER_LEGACY_H
#pragma once

#include "ILoadingRender.h"
#include "Shader.h"

class LoadingRenderLegacy : public ILoadingRender
{
public:
    virtual void LoadBegin();
    virtual void DestroyLoadingShaders();
    virtual void SetLevelLogo(LPCSTR texture);
    virtual void Draw(CGameFont* pFontSystem, LPCSTR app_title,
        const int& load_stage, const int& max_load_stage);

private:
    // Match the old CApplication member order and reverse release order.
    ref_shader hLevelLogo;
    ref_geom ll_hGeom;
    ref_geom ll_hGeom2;
    ref_shader sh_progress;
};

#endif
