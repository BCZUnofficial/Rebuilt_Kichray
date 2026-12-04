#ifndef XR_IFONT_RENDER_H
#define XR_IFONT_RENDER_H
#pragma once

class CGameFont;

// The font owns this instance; its device backend creates and destroys it.
class IFontRender
{
public:
    virtual ~IFontRender() {}
    virtual void Initialize(LPCSTR shader, LPCSTR texture) = 0;
    virtual void OnRender(CGameFont& owner) = 0;
};

#endif
