#pragma once
#include "NativeWorldCombinePass.h"
class NativeWorldScene;
class NativeDeviceDX11;

// Real source forward/anomaly/postprocess consumers, shared by the complete
// frame and diagnostic frame. No substitute clears or synthetic UI callbacks.
class NativeWorldEffects final:public INativeWorldCombineConsumers
{
public:
    NativeWorldEffects(NativeWorldScene&,NativeDeviceDX11&);
    void Forward()override;
    void LowUI()override;
    bool DistortionEnabled()const override;
    bool DistortionEmpty()const override;
    void Distortion()override;
    void DistortionUI()override;
    bool ComplexPPRequested()const override;
    ID3D11RenderTargetView* FinalTarget(bool complex)override;
    void Flares()override;
    void ComplexPP()override;
private:
    NativeWorldScene& scene_;NativeDeviceDX11& device_;
};
