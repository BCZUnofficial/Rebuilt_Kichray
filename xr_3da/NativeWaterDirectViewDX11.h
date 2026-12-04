#pragma once
struct ID3D11ShaderResourceView;
struct ID3D11Buffer;
struct ID3D11SamplerState;

// Borrowed within one render frame; all resources belong to the shadow owner.
struct NativeWaterDirectViewDX11
{
    ID3D11ShaderResourceView* depth=nullptr;
    ID3D11Buffer* constants=nullptr;
    ID3D11SamplerState* sampler=nullptr;
};
