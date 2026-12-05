#pragma once
#include "NativeSceneLightVisibility.h"
#include "NativeSceneEngineHost.h"

class NativeWorldQueriesDX11;

class NativeShadowVisibility
{
public:
    struct Statistics {std::uint64_t total=0,culled=0;};
    NativeShadowVisibility(NativeSceneEngineHost&,NativeWorldQueriesDX11&);
    void Begin(NativeSceneLight&,u32 tile_size);
    void End(NativeSceneLight&);
    void PollAll();
    void Cancel(NativeSceneLight&);
    void CancelAll();
    void LocalFlushed(){if(metrics_)++counters_.local_flush;}
    void Report();
    const Statistics& Stats()const{return stats_;}
    void ResetStats(){stats_={};}
private:
    struct Pending
    {
        NativeSceneLight* light;
        u32 visual,tile,id,issued,last_seen,last_poll;
        bool delayed,zero_ready;
    };
    struct Counters
    {
        u64 issued=0,pending=0,kept=0,hide=0,visible=0,drop=0;
        u64 no_slot=0,errors=0,cancel=0,local_flush=0;
    } counters_;
    NativeSceneEngineHost& scene_;
    NativeWorldQueriesDX11& queries_;
    const bool metrics_,queries_enabled_;
    Statistics stats_;
    xr_vector<Pending> pending_;
    u32 selected_=~0u,tile_=0;
    static void Feedback(void*,native_scene::VisualId);
    void Remove(NativeSceneLight&);
    void Apply(NativeSceneLight&,u32 visual,u32 fragments);
    void Failed(HRESULT);
};
