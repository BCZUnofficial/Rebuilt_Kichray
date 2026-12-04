#include "stdafx.h"
#include "NativeShadowVisibility.h"
#include "fbasicvisual.h"
// The light state has stable lifetime. A callback resets feedback immediately;
// no temporary stack context may remain borrowed by the graph.
void NativeShadowVisibility::Feedback(void* context,IRender_Visual* visual)
{
    auto& owner=*static_cast<NativeShadowVisibility*>(context);R_ASSERT(owner.working_);
    owner.working_->query_visual=visual;owner.scene_.SetFeedback(nullptr,nullptr,0);
}
void NativeShadowVisibility::Mark(NativeSceneLight::ShadowState& state)
{stats_.culled+=state.invisible.size();const u32 marker=scene_.CurrentMarker()+1;for(auto* visual:state.invisible)visual->vis.marker=marker;}
void NativeShadowVisibility::Begin(NativeSceneLight& light)
{
    auto& state=light.shadow_state;scene_.ResetStaticCounter();
    switch(state.state){
    case NativeSceneLight::ShadowState::Counting:break;
    case NativeSceneLight::ShadowState::Working:
        state.query_visual=nullptr;state.query_id=0;Mark(state);
        working_=&state;scene_.SetFeedback(&Feedback,this,state.test_current);break;
    case NativeSceneLight::ShadowState::UsingCache:Mark(state);break;
    }
}
void NativeShadowVisibility::End(NativeSceneLight& light)
{
    auto& state=light.shadow_state;const u32 total=scene_.StaticCounter();stats_.total+=total;scene_.SetFeedback(nullptr,nullptr,0);working_=nullptr;
    switch(state.state){
    case NativeSceneLight::ShadowState::Counting:
        if(Device.dwFrame>state.frame_sleep){state.test_count=total;state.test_current=0;state.state=NativeSceneLight::ShadowState::Working;}break;
    case NativeSceneLight::ShadowState::Working:
        if(state.query_visual){queries_.Begin(state.query_id);scene_.AdvanceMarker();scene_.InsertStatic(state.query_visual);
            scene_.RenderGraph(0);queries_.End(state.query_id);state.query_frame=Device.dwFrame+1;}break;
    case NativeSceneLight::ShadowState::UsingCache:break;
    }
}
void NativeShadowVisibility::Flush(NativeSceneLight& light)
{
    auto& state=light.shadow_state;if(state.query_frame!=Device.dwFrame)return;
    const u32 fragments=queries_.GetCaster(state.query_id);
    if(fragments==0){state.invisible.push_back(state.query_visual);--state.test_count;state.query_visual=nullptr;}
    else ++state.test_current;
    if(state.test_current==state.test_count&&state.state==NativeSceneLight::ShadowState::Working)
        state.state=NativeSceneLight::ShadowState::UsingCache;
}
void NativeShadowVisibility::Reset(NativeSceneLight& light)
{auto& state=light.shadow_state;if(state.query_frame==Device.dwFrame+1)--state.query_frame;Flush(light);}
