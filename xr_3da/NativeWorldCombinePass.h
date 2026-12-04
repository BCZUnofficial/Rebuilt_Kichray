#pragma once
#include "NativeWorldCombineDX11.h"
class NativeWorldScene;
class NativeWorldLightPasses;
class NativeRenderResourcesDX11;
// Remaining source consumers are mandatory. Forward includes original portal
// fades/sorted/environment-last. UI and flares occupy their original positions.
class INativeWorldCombineConsumers
{
public:
    virtual ~INativeWorldCombineConsumers(){}
    virtual void Forward()=0;
    virtual void LowUI()=0;
    virtual bool DistortionEnabled()const=0;
    virtual bool DistortionEmpty()const=0;
    virtual void Distortion()=0;
    virtual void DistortionUI()=0;
    virtual bool ComplexPPRequested()const=0;
    virtual ID3D11RenderTargetView* FinalTarget(bool complex)=0;
    virtual void Flares()=0;
    virtual void ComplexPP()=0;
};
class NativeWorldCombinePass
{
public:
    NativeWorldCombinePass(NativeWorldScene&,NativeWorldLightPasses&,NativeDeviceDX11&,NativeRenderResourcesDX11&);
    ~NativeWorldCombinePass();
    void Create(const NativeWorldCombineDX11::Options&);
    void ResetBegin();void ResetEnd();
    void BeforeLevelUnload();
    ID3D11RenderTargetView* PrepareHbao();
    void PrepareLevelWater();
    void PrepareCameraRain();
    void Abort();
    void Render(INativeWorldCombineConsumers&,bool source_menu_postprocess);
    NativeWorldCombineDX11& GPU();
private:
    struct Impl;Impl* impl_;
    NativeWorldCombinePass(const NativeWorldCombinePass&)=delete;
    NativeWorldCombinePass& operator=(const NativeWorldCombinePass&)=delete;
};
