#include "stdafx.h"
#include "NativeShadowVisibility.h"
#include "NativeWorldQueriesDX11.h"
#include "fbasicvisual.h"

NativeShadowVisibility::NativeShadowVisibility(NativeSceneEngineHost& scene,NativeWorldQueriesDX11& queries)
    :scene_(scene),queries_(queries),
     metrics_(strstr(Core.Params,"-r4_light_metrics")||strstr(Core.Params,"-cpu_task_metrics")),
     queries_enabled_(!strstr(Core.Params,"-no_occq"))
{}

void NativeShadowVisibility::Feedback(void* context,native_scene::VisualId visual)
{
    auto& owner=*static_cast<NativeShadowVisibility*>(context);
    owner.selected_=visual;
    owner.scene_.SetFeedback(nullptr,nullptr,0);
}

void NativeShadowVisibility::Remove(NativeSceneLight& light)
{
    auto& slot=light.shadow_state.pending_slot;
    pending_[slot]=pending_.back();
    pending_[slot].light->shadow_state.pending_slot=slot;
    pending_.pop_back();
    slot=~0u;
}

void NativeShadowVisibility::Failed(HRESULT hr)
{
    if(metrics_)++counters_.errors;
    R_ASSERT2(SUCCEEDED(hr),queries_.LastDiagnostic());
}

void NativeShadowVisibility::Cancel(NativeSceneLight& light)
{
    const u32 slot=light.shadow_state.pending_slot;
    if(slot==~0u)return;
    auto& sample=pending_[slot];
    HRESULT hr=S_OK;
    if(sample.id!=~0u)hr=queries_.DiscardCaster(sample.id);
    Remove(light);
    if(metrics_)++counters_.cancel;
    if(FAILED(hr))Failed(hr);
}

void NativeShadowVisibility::CancelAll()
{
    scene_.SetFeedback(nullptr,nullptr,0);
    selected_=~0u;
    while(!pending_.empty())Cancel(*pending_.back().light);
}

void NativeShadowVisibility::Apply(NativeSceneLight& light,u32 visual,u32 fragments)
{
    auto& state=light.shadow_state;
    if(state.test_current>=state.test_count){
        light.InvalidateShadow();
        return;
    }
    if(fragments){
        ++state.test_current;
        if(metrics_)++counters_.visible;
    }else{
        state.invisible.push_back(visual);
        --state.test_count;
        if(metrics_)++counters_.hide;
    }
    if(state.test_current==state.test_count)state.state=NativeSceneLight::ShadowState::UsingCache;
}

void NativeShadowVisibility::PollAll()
{
    const u32 frame=Device.dwFrame;
    for(size_t i=pending_.size();i>0;){
        auto& sample=pending_[--i];
        auto& light=*sample.light;
        const auto& state=light.shadow_state;
        if(state.state!=NativeSceneLight::ShadowState::Working ||
            state.scene_generation!=scene_.VisualGeneration() ||
            !scene_.FindVisual(sample.visual) || frame-sample.last_seen>2){
            Cancel(light);
            continue;
        }
        if(sample.zero_ready || sample.issued==frame || sample.last_poll==frame)continue;
        sample.last_poll=frame;
        u32 fragments=~0u;
        const HRESULT hr=queries_.TryGetCaster(sample.id,fragments);
        if(hr==S_FALSE){
            sample.delayed=true;
            if(metrics_)++counters_.pending;
            continue;
        }
        if(FAILED(hr)){
            Cancel(light);
            Failed(hr);
            continue;
        }
        // A late zero is useful only when the next real shadow pass confirms
        // that its tile is no larger than the one on which we tested.
        if(!fragments && sample.delayed){sample.zero_ready=true;continue;}
        const u32 visual=sample.visual;
        Remove(light);
        Apply(light,visual,fragments);
    }
}

void NativeShadowVisibility::Begin(NativeSceneLight& light,u32 tile_size)
{
    using State=NativeSceneLight::ShadowState;
    auto& state=light.shadow_state;
    selected_=~0u;
    tile_=tile_size;
    scene_.ResetStaticCounter();
    if(state.scene_generation!=scene_.VisualGeneration()){
        Cancel(light);
        if(state.state!=State::Counting)light.InvalidateShadow();
        state.scene_generation=scene_.VisualGeneration();
    }
    // IDs are never reassigned between ClearGraphs calls. Forgotten visuals
    // leave tombstones, so the allocator can safely reuse their addresses.
    for(const u32 visual:state.invisible){
        if(!scene_.FindVisual(visual)){light.InvalidateShadow();break;}
    }
    if(state.pending_slot!=~0u){
        auto& sample=pending_[state.pending_slot];
        if(state.state!=State::Working || !scene_.FindVisual(sample.visual))Cancel(light);
        else if(sample.zero_ready){
            const u32 visual=sample.visual,tested_size=sample.tile;
            Remove(light);
            if(tile_size<=tested_size)Apply(light,visual,0);
            else if(metrics_)++counters_.drop;
        }else{
            sample.last_seen=Device.dwFrame;
            if(metrics_ && sample.delayed)++counters_.kept;
        }
    }
    if(state.state==State::Counting)return;
    const u32 marker=scene_.CurrentMarker()+1;
    for(const u32 visual:state.invisible)scene_.FindVisual(visual)->vis.marker=marker;
    stats_.culled+=state.invisible.size();
    if(state.state==State::Working && state.pending_slot==~0u)
        scene_.SetFeedback(&Feedback,this,state.test_current);
}

void NativeShadowVisibility::End(NativeSceneLight& light)
{
    using State=NativeSceneLight::ShadowState;
    auto& state=light.shadow_state;
    const u32 total=scene_.StaticCounter(),frame=Device.dwFrame;
    stats_.total+=total;
    scene_.SetFeedback(nullptr,nullptr,0);
    if(state.state==State::Counting){
        if(frame>state.frame_sleep){
            state.test_count=total;
            state.test_current=0;
            state.state=State::Working;
        }
        return;
    }
    if(state.state!=State::Working || state.pending_slot!=~0u || selected_==~0u)return;
    auto* visual=scene_.FindVisual(selected_);
    if(!visual)return;
    if(!queries_enabled_){
        // Disabled queries always passed in the source path.
        Apply(light,selected_,~0u);
        return;
    }
    // Allocate the owner record before issuing a DX11 query. Completed late
    // zeros can keep a record even after the GPU pool has reclaimed its slot.
    pending_.push_back({&light,selected_,tile_,~0u,frame,frame,~0u,false,false});
    state.pending_slot=u32(pending_.size()-1);
    auto& sample=pending_.back();
    const HRESULT begin=queries_.TryBeginCaster(sample.id);
    if(begin!=S_OK){
        Remove(light);
        if(begin==S_FALSE){if(metrics_)++counters_.no_slot;}
        else Failed(begin);
        return;
    }
    try{
        scene_.AdvanceMarker();
        scene_.InsertStatic(visual);
        scene_.RenderGraph(0);
    }catch(...){
        const HRESULT end=queries_.End(sample.id);
        Cancel(light);
        if(FAILED(end))Failed(end);
        throw;
    }
    const HRESULT end=queries_.End(sample.id);
    if(FAILED(end)){
        Cancel(light);
        Failed(end);
        return;
    }
    if(metrics_)++counters_.issued;
}

void NativeShadowVisibility::Report()
{
    if(!metrics_ || !(counters_.issued||counters_.no_slot||counters_.errors||counters_.local_flush))return;
    Msg("* [r4_shadow_caster] issued=%I64u pending=%I64u kept=%I64u hide=%I64u visible=%I64u "
        "drop=%I64u no_slot=%I64u errors=%I64u cancel=%I64u live=%u local_flush=%I64u",
        counters_.issued,counters_.pending,counters_.kept,counters_.hide,counters_.visible,
        counters_.drop,counters_.no_slot,counters_.errors,counters_.cancel,u32(pending_.size()),counters_.local_flush);
    counters_={};
}
