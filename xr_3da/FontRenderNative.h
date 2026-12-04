#pragma once
#include "IFontRender.h"

struct NativeMaterialDX11;
struct NativeUIGeometryDX11;

class FontRenderNative : public IFontRender
{
    FontRenderNative(const FontRenderNative&);
    FontRenderNative& operator=(const FontRenderNative&);
    NativeMaterialDX11* pShader;
    NativeUIGeometryDX11* pGeom;
public:
    FontRenderNative();
    virtual ~FontRenderNative();
    virtual void Initialize(LPCSTR shader, LPCSTR texture);
    virtual void OnRender(CGameFont& owner);
};
