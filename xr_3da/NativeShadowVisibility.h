#pragma once
#include "NativeSceneLightVisibility.h"
#include "NativeSceneEngineHost.h"

// Source incremental shadow-caster tests, with explicit native graph/query
// recipients. State belongs to the light and survives target-only resets.
class NativeShadowVisibility
{
    NativeSceneEngineHost& scene_;INativeLightQueryBridge& queries_;
    NativeSceneLight::ShadowState* working_=nullptr;
    static void Feedback(void*,IRender_Visual*);
    void Mark(NativeSceneLight::ShadowState&);
public:
    struct Statistics {std::uint64_t total=0,culled=0;};
    NativeShadowVisibility(NativeSceneEngineHost& s,INativeLightQueryBridge& q):scene_(s),queries_(q){}
    void Begin(NativeSceneLight&);
    void End(NativeSceneLight&);
    void Flush(NativeSceneLight&);
    void Reset(NativeSceneLight&);
    const Statistics& Stats()const{return stats_;}
    void ResetStats(){stats_={};}
private:
    Statistics stats_;
};
