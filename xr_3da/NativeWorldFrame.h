#pragma once
class NativeWorldScene;
class INativeWorldLightConsumers;
class INativeWorldCombineConsumers;

// The source main-frame scheduler bound to native scene services. Remaining
// effects are mandatory consumers; constructing this does not unlock gameplay.
class NativeWorldFrame
{
public:
    NativeWorldFrame(NativeWorldScene&,INativeWorldLightConsumers&,INativeWorldCombineConsumers&);
    ~NativeWorldFrame();
    // Caller samples the original menu query and level+HUD predicates once.
    void Render(bool source_menu_requested,bool source_level_and_hud_ready);
private:
    struct Impl;Impl* impl_;
    NativeWorldFrame(const NativeWorldFrame&)=delete;
    NativeWorldFrame& operator=(const NativeWorldFrame&)=delete;
};
