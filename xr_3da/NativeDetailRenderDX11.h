#pragma once
#include "NativeDetailManager.h"
#include "NativeWorldDetailsDX11.h"

class INativeDetailFrameDX11
{
public:
    virtual ~INativeDetailFrameDX11() {}
    // Called once at the exact source hw_Render position. Caller provides
    // current target/view/project (including a sun pass), source time/knobs.
    virtual void Frame(NativeWorldDetailsDX11::Frame&,float& time,float& light_anisotropy,float& light_ambient)=0;
    virtual void ApplyMaterial(const NativeWorldMaterialSet::PassRecord&,float (&material)[4])=0;
};
class NativeDetailRenderDX11 final:public INativeDetailRender
{
public:
    NativeDetailRenderDX11(NativeWorldDetailsDX11&,NativeWorldMaterialSet&,INativeDetailFrameDX11&);
    ~NativeDetailRenderDX11();
    void CreateMaterial(NativeDetailModel&,const char*,const char*)override;
    void DestroyMaterial(NativeDetailModel&)override;
    void LoadModels(NativeDetailManager&)override;
    void UnloadModels(NativeDetailManager&)override;
    void Render(NativeDetailManager&)override;
private:
    struct Impl;Impl* impl_;
};
