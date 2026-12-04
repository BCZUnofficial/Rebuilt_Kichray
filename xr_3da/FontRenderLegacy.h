#ifndef XR_FONT_RENDER_LEGACY_H
#define XR_FONT_RENDER_LEGACY_H
#pragma once

#include "IFontRender.h"
#include "shader.h"

class FontRenderLegacy : public IFontRender
{
public:
    virtual ~FontRenderLegacy();
    virtual void Initialize(LPCSTR shader, LPCSTR texture);
    virtual void OnRender(CGameFont& owner);

private:
    ref_shader pShader;
    ref_geom pGeom;
};

#endif
