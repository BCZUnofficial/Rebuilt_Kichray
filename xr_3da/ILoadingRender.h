#ifndef XR_LOADING_RENDER_H
#define XR_LOADING_RENDER_H
#pragma once

class ENGINE_API CGameFont;

// Native loading-screen service. No graphics API or resource handles cross it.
// Construction must not create GPU resources; LoadBegin retains that boundary.
class ILoadingRender
{
public:
    virtual ~ILoadingRender() {}
    virtual void LoadBegin() = 0;
    virtual void DestroyLoadingShaders() = 0;
    virtual void SetLevelLogo(LPCSTR texture) = 0;
    // Keep stage arguments as references: before LoadBegin the old clear-only
    // path never reads the as-yet-uninitialized application load_stage.
    virtual void Draw(CGameFont* font, LPCSTR title, const int& stage, const int& maxStage) = 0;
};

#endif
