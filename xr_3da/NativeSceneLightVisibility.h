#pragma once
#include "NativeSceneLights.h"

class INativeLightQueryBridge
{
public:
    virtual ~INativeLightQueryBridge(){}
    virtual void World(const Fmatrix&)=0;
    virtual u32 Begin(u32& source_id)=0;
    virtual void End(u32& source_id)=0;
    virtual u32 Get(u32& source_id)=0;
    virtual u32 GetCaster(u32& source_id){return Get(source_id);}
    // The rendering owner keeps these handles apart from the caster pool.
    virtual bool TryBeginLight(NativeSceneLight&)=0;
    virtual void EndLight(u32& source_id)=0;
    virtual bool TryReadLight(NativeSceneLight&,u32& fragments)=0;
    virtual void DiscardLight(NativeSceneLight&)=0;
    virtual void DrawVolume(NativeSceneLight&)=0;
};
void NativeLightVisibilityPrepare(NativeSceneLight&,INativeLightQueryBridge&);
void NativeLightVisibilityUpdate(NativeSceneLight&,INativeLightQueryBridge&);

void NativeLightVisibilityDiscard(NativeSceneLight&,INativeLightQueryBridge&);
class NativeLightQueryOwners
{
    xr_vector<NativeSceneLight*> lights_;
public:
    void Add(NativeSceneLight&);
    void Remove(NativeSceneLight&);
    void DiscardMissing(u32 frame,INativeLightQueryBridge&);
    void DiscardAll(INativeLightQueryBridge&);
    u32 Count()const{return u32(lights_.size());}
};
