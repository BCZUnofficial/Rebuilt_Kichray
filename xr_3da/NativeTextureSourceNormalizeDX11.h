#pragma once
#include <cstddef>
#include <string>
#include <windows.h>

struct ID3D11Device;
struct ID3D11DeviceContext;
namespace native_resource_data { struct Image; struct LoadMetrics; }
namespace native_texture_source { struct Plan; }

// The parsed image is the complete file image, before texture LOD is applied.
// Encoded bytes are retained for the native initial image resampler only.
// No legacy device, surface, texture, or translated graphics call is used.
// Consumes source (also on failure); encoded bytes must remain alive until return.
// On failure result is unchanged. The caller owns the returned CPU image.
// encode_lanes includes the caller; extra lanes only encode large resampled BC mips on x64.
HRESULT NativeNormalizeSourceDDSDX11(ID3D11Device* device,
    ID3D11DeviceContext* context, const void* encoded, std::size_t bytes,
    native_resource_data::Image&& source,
    const native_texture_source::Plan& plan,
    native_resource_data::Image& result, std::string& error,
    native_resource_data::LoadMetrics* metrics=nullptr, unsigned encode_lanes=1);

// Extend a static Details atlas from its last authored mip. The upper levels
// and the original GPU format are preserved, including on allocation failure.
HRESULT NativeCompleteDetailMipsDX11(native_resource_data::Image& atlas,
    native_resource_data::LoadMetrics* metrics=nullptr);
