#pragma once
#include <windows.h>

class NativeDeviceDX11;

// Owns only the SoC main-menu two-target/composite resources. Device is borrowed.
class NativeMenuRenderDX11
{
    struct Impl;
    Impl* implementation;
    NativeMenuRenderDX11(const NativeMenuRenderDX11&);
    NativeMenuRenderDX11& operator=(const NativeMenuRenderDX11&);
public:
    NativeMenuRenderDX11();
    ~NativeMenuRenderDX11();
    HRESULT Initialize(NativeDeviceDX11& device);
    void ResetBegin();
    HRESULT ResetEnd();
    void Destroy();
    HRESULT MenuRender();
};
