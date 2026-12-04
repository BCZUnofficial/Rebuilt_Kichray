#pragma once
#include <windows.h>
#include <cstdint>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;

// SoC save-thumbnail contract: gamma-correct BGRA -> 128x128, one BC1 mip,
// legacy DDS header. WIC resizes the packed CPU image, then the native BC1 codec encodes it.
// Codec failure leaves encoded empty; ordinary screenshot encoding is separate.
HRESULT NativeSavePreviewDX11(ID3D11Device* device, ID3D11DeviceContext* context,
    const std::vector<unsigned char>& bgra, std::uint32_t width,
    std::uint32_t height, std::vector<unsigned char>& encoded);
