#pragma once

class NativeWorldScene;
class NativeWallmarks;

// The scene and its shared vertex ring outlive this owner. Detach this view
// before DrawContext::ResetBegin; recreate it after DrawContext::ResetEnd.
// Reset preserves CPU wallmarks. Level teardown calls Clear before releasing
// collision, skeletons and the independent effect-material owner.
class NativeWorldWallmarksPass
{
public:
    explicit NativeWorldWallmarksPass(NativeWorldScene&);
    ~NativeWorldWallmarksPass();
    NativeWallmarks& Manager();
    void Clear();
    void ResetBegin();
    void ResetEnd();
    // Source frame order: phase_wallmarks, g_r=0, Wallmarks->Render.
    void BeginPhase();
    void Render(); // Completes the phase, including the level-wallmark queue.
private:
    struct Impl;Impl* impl_;
    NativeWorldWallmarksPass(const NativeWorldWallmarksPass&)=delete;
    NativeWorldWallmarksPass& operator=(const NativeWorldWallmarksPass&)=delete;
};
