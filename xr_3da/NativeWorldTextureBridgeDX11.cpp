#include "stdafx.h"
#include "NativeRenderResourcesDX11.h"

ID3D11ShaderResourceView* NativeWorldTextureViewDX11(NativeRenderResourcesDX11& resources,
    NativeTextureDX11* texture, std::uint32_t continual_time)
{
    if (!texture) return nullptr;
    resources.PrepareTexture(*texture, continual_time);
    return resources.TextureView(*texture);
}

void NativeWorldInvalidateCoreDX11(NativeRenderResourcesDX11& resources)
{
    resources.InvalidateBindings();
}

void NativeWorldRequireDetailMipsDX11(NativeRenderResourcesDX11& resources, NativeTextureDX11& texture)
{
    resources.RequireDetailMipmaps(texture);
}

void NativeWorldSetAnisotropyDX11(NativeRenderResourcesDX11& resources, std::uint32_t value)
{
    resources.ApplyAnisotropy(value);
}
