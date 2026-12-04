#pragma once
#include "NativeWaterDirectViewDX11.h"
#include <d3d11.h>

// Unlike the reused local/surface-sun atlas, this original-light map remains
// readable through deferred lighting and the sorted water draw.
struct NativeWaterDirectMapDX11
{
    ID3D11DepthStencilView* target=nullptr;
    NativeWaterDirectViewDX11 view;
    unsigned size=0;

    NativeWaterDirectMapDX11()=default;
    NativeWaterDirectMapDX11(const NativeWaterDirectMapDX11&)=delete;
    NativeWaterDirectMapDX11& operator=(const NativeWaterDirectMapDX11&)=delete;
    ~NativeWaterDirectMapDX11() { Release(); }

    void Release()
    {
        if(target) target->Release();
        if(view.depth) view.depth->Release();
        if(view.constants) view.constants->Release();
        if(view.sampler) view.sampler->Release();
        target=nullptr;view={};size=0;
    }
    HRESULT Ensure(ID3D11Device* device,unsigned resolution)
    {
        if(size==resolution && target) return S_OK;
        Release();
        D3D11_TEXTURE2D_DESC td={};
        td.Width=td.Height=resolution;td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
        td.Format=DXGI_FORMAT_R24G8_TYPELESS;
        td.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
        ID3D11Texture2D* texture=nullptr;
        HRESULT hr=device->CreateTexture2D(&td,nullptr,&texture);
        if(FAILED(hr)) return hr;
        D3D11_DEPTH_STENCIL_VIEW_DESC dd={};
        dd.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;dd.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        hr=device->CreateDepthStencilView(texture,&dd,&target);
        D3D11_SHADER_RESOURCE_VIEW_DESC sd={};
        sd.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;sd.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MipLevels=1;
        if(SUCCEEDED(hr)) hr=device->CreateShaderResourceView(texture,&sd,&view.depth);
        texture->Release();
        D3D11_BUFFER_DESC bd={};
        bd.ByteWidth=20*sizeof(float);bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(SUCCEEDED(hr)) hr=device->CreateBuffer(&bd,nullptr,&view.constants);
        D3D11_SAMPLER_DESC sampler={};
        sampler.Filter=D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.ComparisonFunc=D3D11_COMPARISON_LESS_EQUAL;
        sampler.MaxAnisotropy=1;
        if(SUCCEEDED(hr)) hr=device->CreateSamplerState(&sampler,&view.sampler);
        if(FAILED(hr)) { Release();return hr; }
        size=resolution;
        return S_OK;
    }
};
