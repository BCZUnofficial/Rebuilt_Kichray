// Isolated graphics-API translation unit: never include the engine DX9 PCH here.
#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <cstdint>
#include "NativeDeviceDX11.h"
#include "GammaRamp.h"

namespace
{
float InterpolateRamp(const std::uint16_t* ramp, float position)
{
    float at = position * 255.f;
    if (at <= 0.f) return float(ramp[0]) / 65535.f;
    if (at >= 255.f) return float(ramp[255]) / 65535.f;
    unsigned left = unsigned(at);
    return (float(ramp[left]) + (float(ramp[left + 1]) - float(ramp[left])) *
        (at - float(left))) / 65535.f;
}
}

HRESULT NativeApplyOutputGammaDX11(NativeDeviceDX11& native, const GammaRamp& ramp)
{
    IDXGIOutput* output = 0;
    HRESULT result = native.GetFullscreenOutput(&output);
    if (FAILED(result)) return result;
    DXGI_GAMMA_CONTROL_CAPABILITIES capabilities = {};
    result = output->GetGammaControlCapabilities(&capabilities);
    if (SUCCEEDED(result))
    {
        DXGI_GAMMA_CONTROL gamma = {};
        gamma.Scale.Red = gamma.Scale.Green = gamma.Scale.Blue = 1.f;
        for (UINT i = 0; i < capabilities.NumGammaControlPoints; ++i)
        {
            float position = capabilities.ControlPointPositions[i];
            gamma.GammaCurve[i].Red = InterpolateRamp(ramp.red, position);
            gamma.GammaCurve[i].Green = InterpolateRamp(ramp.green, position);
            gamma.GammaCurve[i].Blue = InterpolateRamp(ramp.blue, position);
        }
        result = output->SetGammaControl(&gamma);
    }
    output->Release();
    return result;
}
